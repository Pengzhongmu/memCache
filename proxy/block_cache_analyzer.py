#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

from typing import List, Dict, Optional, Tuple, Set
import argparse
import json
from collections import OrderedDict
from datetime import datetime

from tqdm import tqdm
from transformers import AutoTokenizer


DEFAULT_TOKENIZER = "meta-llama/Llama-3.1-8B"
DEFAULT_BLOCK_SIZE = 128
DEFAULT_KV_BYTES_PER_TOKEN = 507904


class BlockKVCacheAnalyzer:
    def __init__(
        self,
        tokenizer_name: str = DEFAULT_TOKENIZER,
        block_size: int = DEFAULT_BLOCK_SIZE,
        capacity_tokens: int = 0,
        output_mode: int = 0,
        max_output_token: int = 0,
        concurrency: int = 1,
    ):
        print(f"Loading tokenizer: {tokenizer_name}")
        self.tokenizer = AutoTokenizer.from_pretrained(tokenizer_name)
        self.block_size = block_size
        self.capacity_tokens = capacity_tokens
        self.output_mode = output_mode
        self.max_output_token = max_output_token
        self.concurrency = concurrency
        self.start_time: Optional[datetime] = None
        
        self.lru_cache: OrderedDict[str, Tuple[int, int]] = OrderedDict()
        self.non_reusable_blocks: OrderedDict[str, Tuple[int, int]] = OrderedDict()
        self.used_blocks = 0
        self.request_counter = 0
        
        self.active_requests: Dict[int, Set[str]] = {}
        self.block_owners: Dict[str, Set[int]] = {}
        
        print(f"Block size: {block_size} tokens")
        print(f"Capacity: {capacity_tokens} tokens ({capacity_tokens // block_size} blocks max)")
        print(f"Output mode: {output_mode}")
        if output_mode > 0:
            print(f"Max output tokens: {max_output_token}")
        print(f"Concurrency: {concurrency}")
    
    def tokenize(self, text: str) -> List[int]:
        return self.tokenizer.encode(text)
    
    def parse_timestamp(self, timestamp_str: str) -> Optional[datetime]:
        try:
            return datetime.fromisoformat(timestamp_str)
        except (ValueError, TypeError):
            pass
        
        try:
            ts = int(timestamp_str)
            if ts > 10**12:
                ts = ts / 1000
            return datetime.fromtimestamp(ts)
        except (ValueError, TypeError):
            return None
    
    def calculate_elapsed_seconds(self, timestamp_str: str) -> float:
        if self.start_time is None:
            return 0.0
        current_time = self.parse_timestamp(timestamp_str)
        if current_time is None:
            return 0.0
        delta = current_time - self.start_time
        return delta.total_seconds()
    
    def compute_block_hashes(self, tokens: List[int]) -> List[str]:
        hashes = []
        num_blocks = len(tokens) // self.block_size
        
        for block_idx in range(num_blocks):
            start = 0
            end = (block_idx + 1) * self.block_size
            cumulative_tokens = tokens[start:end]
            block_hash = str(hash(tuple(cumulative_tokens)))
            hashes.append(block_hash)
        
        return hashes
    
    def is_block_available_for_reuse(self, block_hash: str, request_id: int) -> bool:
        if block_hash not in self.lru_cache:
            return False
        owners = self.block_owners.get(block_hash, set())
        other_owners = owners - {request_id}
        return len(other_owners) == 0
    
    def find_reusable_blocks_with_concurrency(
        self, block_hashes: List[str], request_id: int
    ) -> Tuple[int, int]:
        reused_blocks = 0
        
        for i, block_hash in enumerate(block_hashes):
            if self.is_block_available_for_reuse(block_hash, request_id):
                reused_blocks += 1
                if block_hash in self.lru_cache:
                    self.lru_cache.move_to_end(block_hash)
            else:
                break
        
        return reused_blocks, reused_blocks * self.block_size
    
    def evict_blocks(self, blocks_needed: int):
        while self.used_blocks + blocks_needed > self.capacity_tokens // self.block_size:
            if self.lru_cache:
                oldest_hash, _ = self.lru_cache.popitem(last=False)
                self.used_blocks -= 1
                if oldest_hash in self.block_owners:
                    for req_id in list(self.block_owners[oldest_hash]):
                        if req_id in self.active_requests:
                            self.active_requests[req_id].discard(oldest_hash)
                    del self.block_owners[oldest_hash]
            elif self.non_reusable_blocks:
                oldest_hash, _ = self.non_reusable_blocks.popitem(last=False)
                self.used_blocks -= 1
            else:
                break
    
    def evict_for_new_request(self, blocks_needed: int):
        while self.used_blocks + blocks_needed > self.capacity_tokens // self.block_size:
            if self.lru_cache:
                oldest_hash, _ = self.lru_cache.popitem(last=False)
                self.used_blocks -= 1
                if oldest_hash in self.block_owners:
                    for req_id in list(self.block_owners[oldest_hash]):
                        if req_id in self.active_requests:
                            self.active_requests[req_id].discard(oldest_hash)
                    del self.block_owners[oldest_hash]
            elif self.non_reusable_blocks:
                oldest_hash, _ = self.non_reusable_blocks.popitem(last=False)
                self.used_blocks -= 1
            else:
                break
    
    def evict_from_reusable(self, blocks_needed: int):
        evicted = 0
        while evicted < blocks_needed and self.lru_cache:
            oldest_hash, _ = self.lru_cache.popitem(last=False)
            self.used_blocks -= 1
            evicted += 1
            if oldest_hash in self.block_owners:
                for req_id in list(self.block_owners[oldest_hash]):
                    if req_id in self.active_requests:
                        self.active_requests[req_id].discard(oldest_hash)
                del self.block_owners[oldest_hash]
        return evicted
    
    def store_blocks_with_concurrency(
        self, block_hashes: List[str], start_idx: int, request_id: int
    ) -> Set[str]:
        owned_blocks: Set[str] = set()
        
        for i in range(start_idx, len(block_hashes)):
            block_hash = block_hashes[i]
            if block_hash not in self.lru_cache:
                self.evict_blocks(1)
                self.lru_cache[block_hash] = (i, self.block_size)
                self.used_blocks += 1
                owned_blocks.add(block_hash)
            else:
                self.lru_cache.move_to_end(block_hash)
                owned_blocks.add(block_hash)
            
            if block_hash not in self.block_owners:
                self.block_owners[block_hash] = set()
            self.block_owners[block_hash].add(request_id)
        
        return owned_blocks
    
    def store_non_reusable_blocks(self, num_blocks: int) -> Set[str]:
        owned_blocks: Set[str] = set()
        for i in range(num_blocks):
            self.evict_blocks(1)
            block_hash = f"non_reusable_{self.request_counter}_{i}"
            self.non_reusable_blocks[block_hash] = (i, self.block_size)
            self.used_blocks += 1
            owned_blocks.add(block_hash)
        return owned_blocks
    
    def store_output_blocks_with_ownership(
        self, output_tokens: List[int], request_id: int
    ) -> Set[str]:
        output_hashes = self.compute_block_hashes(output_tokens)
        num_blocks = len(output_hashes)
        
        self.evict_from_reusable(num_blocks)
        
        owned_blocks: Set[str] = set()
        for i, block_hash in enumerate(output_hashes):
            if block_hash not in self.lru_cache:
                self.evict_blocks(1)
                self.lru_cache[block_hash] = (i, self.block_size)
                self.used_blocks += 1
            else:
                self.lru_cache.move_to_end(block_hash)
            
            owned_blocks.add(block_hash)
            if block_hash not in self.block_owners:
                self.block_owners[block_hash] = set()
            self.block_owners[block_hash].add(request_id)
        
        return owned_blocks
    
    def store_output_blocks_direct_with_ownership(
        self, output_tokens: List[int], request_id: int
    ) -> Set[str]:
        output_hashes = self.compute_block_hashes(output_tokens)
        
        owned_blocks: Set[str] = set()
        for i, block_hash in enumerate(output_hashes):
            if block_hash not in self.lru_cache:
                self.evict_blocks(1)
                self.lru_cache[block_hash] = (i, self.block_size)
                self.used_blocks += 1
            else:
                self.lru_cache.move_to_end(block_hash)
            
            owned_blocks.add(block_hash)
            if block_hash not in self.block_owners:
                self.block_owners[block_hash] = set()
            self.block_owners[block_hash].add(request_id)
        
        return owned_blocks
    
    def release_request_blocks(self, request_id: int):
        if request_id not in self.active_requests:
            return
        
        for block_hash in self.active_requests[request_id]:
            if block_hash in self.block_owners:
                self.block_owners[block_hash].discard(request_id)
        
        del self.active_requests[request_id]
    
    def analyze_jsonl(self, jsonl_path: str, system_only: bool = False) -> List[dict]:
        print(f"Reading and analyzing: {jsonl_path}")
        if system_only:
            print("Only analyzing requests starting with '[system]:' (excluding '[user]:' requests)")
        
        results = []
        skipped_count = 0
        total_evicted = 0
        request_queue: List[int] = []
        
        with open(jsonl_path, "r", encoding="utf-8") as f:
            lines = f.readlines()
        
        for idx, line in enumerate(tqdm(lines, desc="Analyzing")):
            try:
                data = json.loads(line.strip())
                timestamp = data.get("timestamp", "")
                input_text = data.get("input", "")
                
                if system_only and input_text.startswith("[user]:"):
                    skipped_count += 1
                    continue
                
                self.request_counter += 1
                current_request_id = self.request_counter
                
                if self.start_time is None:
                    self.start_time = self.parse_timestamp(timestamp)
                
                elapsed_seconds = self.calculate_elapsed_seconds(timestamp)
                
                tokens = self.tokenize(input_text)
                token_count = len(tokens)
                
                block_hashes = self.compute_block_hashes(tokens)
                total_blocks = len(block_hashes)
                
                output_blocks = 0
                if self.output_mode == 0:
                    output_text = data.get("output", "")
                    if output_text:
                        output_tokens = self.tokenize(output_text)
                        output_blocks = len(output_tokens) // self.block_size
                elif self.output_mode == 1:
                    output_text = data.get("output", "")
                    if output_text:
                        output_tokens = self.tokenize(output_text)
                        output_blocks = len(output_tokens) // self.block_size
                elif self.output_mode == 2:
                    output_blocks = self.max_output_token // self.block_size
                
                total_needed_blocks = total_blocks + output_blocks
                
                while len(self.active_requests) >= self.concurrency:
                    oldest_request_id = request_queue.pop(0)
                    self.release_request_blocks(oldest_request_id)
                
                blocks_before = self.used_blocks
                available_capacity = self.capacity_tokens // self.block_size - self.used_blocks
                
                while available_capacity < total_needed_blocks:
                    if len(self.active_requests) > 0:
                        oldest_request_id = request_queue.pop(0)
                        self.release_request_blocks(oldest_request_id)
                        available_capacity = self.capacity_tokens // self.block_size - self.used_blocks
                    else:
                        break
                
                reused_blocks, reused_tokens = self.find_reusable_blocks_with_concurrency(
                    block_hashes, current_request_id
                )
                new_blocks = total_blocks - reused_blocks
                
                self.active_requests[current_request_id] = set()
                request_queue.append(current_request_id)
                
                owned_input_blocks = self.store_blocks_with_concurrency(
                    block_hashes, reused_blocks, current_request_id
                )
                self.active_requests[current_request_id].update(owned_input_blocks)
                
                evicted = blocks_before + new_blocks - self.used_blocks
                if evicted < 0:
                    evicted = 0
                
                output_evicted = 0
                
                if self.output_mode == 0:
                    output_text = data.get("output", "")
                    if output_text:
                        output_tokens = self.tokenize(output_text)
                        output_blocks = len(output_tokens) // self.block_size
                        blocks_before_output = self.used_blocks
                        owned_output_blocks = self.store_output_blocks_direct_with_ownership(
                            output_tokens, current_request_id
                        )
                        self.active_requests[current_request_id].update(owned_output_blocks)
                        output_evicted = blocks_before_output + output_blocks - self.used_blocks
                        if output_evicted < 0:
                            output_evicted = 0
                elif self.output_mode == 1:
                    output_text = data.get("output", "")
                    if output_text:
                        output_tokens = self.tokenize(output_text)
                        output_blocks = len(output_tokens) // self.block_size
                        blocks_before_output = self.used_blocks
                        owned_output_blocks = self.store_output_blocks_with_ownership(
                            output_tokens, current_request_id
                        )
                        self.active_requests[current_request_id].update(owned_output_blocks)
                        output_evicted = blocks_before_output - self.used_blocks + output_blocks
                        if output_evicted < 0:
                            output_evicted = 0
                elif self.output_mode == 2:
                    output_blocks = self.max_output_token // self.block_size
                    blocks_before_output = self.used_blocks
                    owned_output_blocks = self.store_non_reusable_blocks(output_blocks)
                    self.active_requests[current_request_id].update(owned_output_blocks)
                    output_evicted = blocks_before_output - self.used_blocks + output_blocks
                    if output_evicted < 0:
                        output_evicted = 0
                
                total_evicted += evicted + output_evicted
                
                reuse_rate = reused_tokens / token_count if token_count > 0 else 0.0
                
                result = {
                    "id": len(results) + 1,
                    "timestamp": timestamp,
                    "elapsed_seconds": round(elapsed_seconds, 2),
                    "token_count": token_count,
                    "total_blocks": total_blocks,
                    "reused_blocks": reused_blocks,
                    "new_blocks": new_blocks,
                    "reused_tokens": reused_tokens,
                    "reuse_rate": f"{reuse_rate * 100:.2f}%",
                    "evicted_blocks": evicted,
                    "output_blocks": output_blocks,
                    "output_evicted_blocks": output_evicted,
                    "active_requests": len(self.active_requests),
                }
                results.append(result)
                
            except json.JSONDecodeError as e:
                print(f"Warning: Failed to parse line {idx}: {e}")
                results.append({
                    "id": len(results) + 1,
                    "timestamp": "ERROR",
                    "elapsed_seconds": 0.0,
                    "token_count": 0,
                    "total_blocks": 0,
                    "reused_blocks": 0,
                    "new_blocks": 0,
                    "reused_tokens": 0,
                    "reuse_rate": "0.00%",
                    "evicted_blocks": 0,
                    "output_blocks": 0,
                    "output_evicted_blocks": 0,
                    "active_requests": len(self.active_requests),
                })
        
        if skipped_count > 0:
            print(f"Skipped {skipped_count} '[user]:' requests, analyzed '[system]:' requests only")
        
        print(f"\nTotal blocks evicted during analysis: {total_evicted}")
        
        return results
    
    def print_results(self, results: List[dict]):
        print("\n" + "=" * 175)
        header = f"{'编号':<6} {'时间':<20} {'经过时间(s)':<12} {'Token数':<10} {'总Block':<10} " \
                 f"{'复用Block':<10} {'复用Token':<10} {'复用率':<10} {'淘汰Block':<10} " \
                 f"{'输出Block':<10} {'输出淘汰':<10} {'并发数':<8}"
        print(header)
        print("=" * 175)
        
        for result in results:
            row = f"#{result['id']:<5} {str(result['timestamp']):<20} {result['elapsed_seconds']:<12.2f} " \
                  f"{result['token_count']:<10} {result['total_blocks']:<10} " \
                  f"{result['reused_blocks']:<10} {result['reused_tokens']:<10} " \
                  f"{result['reuse_rate']:<10} {result['evicted_blocks']:<10} " \
                  f"{result['output_blocks']:<10} {result['output_evicted_blocks']:<10} " \
                  f"{result['active_requests']:<8}"
            print(row)
        
        print("=" * 175)
    
    def save_results_to_json(self, results: List[dict], output_path: str):
        print(f"\nSaving results to: {output_path}")
        with open(output_path, "w", encoding="utf-8") as f:
            for result in results:
                f.write(json.dumps(result, ensure_ascii=False) + "\n")
        print(f"Saved {len(results)} results")


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Analyze block-based KVCache reuse with capacity constraint",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  %(prog)s -i trace.jsonl --capacity-gb 10
  %(prog)s -i trace.jsonl --capacity-gb 10 --block-size 64
  %(prog)s -i trace.jsonl --capacity-gb 10 -o results.jsonl
  %(prog)s -i trace.jsonl --capacity-gb 10 --concurrency 4
        """
    )
    
    parser.add_argument(
        "-i",
        "--input",
        type=str,
        required=True,
        help="Path to input JSONL file"
    )
    
    parser.add_argument(
        "-o",
        "--output",
        type=str,
        default=None,
        help="Path to output JSONL file (optional)"
    )
    
    parser.add_argument(
        "--tokenizer",
        type=str,
        default=DEFAULT_TOKENIZER,
        help=f"HuggingFace tokenizer model name (default: {DEFAULT_TOKENIZER})"
    )
    
    parser.add_argument(
        "--system-only",
        action="store_true",
        help="Only analyze requests where input starts with '[system]:' (exclude '[user]:' requests)"
    )
    
    parser.add_argument(
        "--capacity-gb",
        type=float,
        required=True,
        help="KVCache capacity in GB"
    )
    
    parser.add_argument(
        "--kv-bytes-per-token",
        type=int,
        default=DEFAULT_KV_BYTES_PER_TOKEN,
        help=f"KVCache bytes per token (default: {DEFAULT_KV_BYTES_PER_TOKEN})"
    )
    
    parser.add_argument(
        "--block-size",
        type=int,
        default=DEFAULT_BLOCK_SIZE,
        help=f"Block size in tokens (default: {DEFAULT_BLOCK_SIZE})"
    )
    
    parser.add_argument(
        "--output-mode",
        type=int,
        choices=[0, 1, 2],
        default=0,
        help="Output handling mode: 0=direct store, 1=evict then store, 2=non-reusable placeholder"
    )
    
    parser.add_argument(
        "--max-output-token",
        type=int,
        default=0,
        help="Max output tokens for output-mode=2 (default: 0)"
    )
    
    parser.add_argument(
        "--concurrency",
        type=int,
        default=1,
        help="Number of concurrent requests (default: 1)"
    )
    
    return parser.parse_args()


def main():
    args = parse_arguments()
    
    capacity_bytes = int(args.capacity_gb * (1024**3))
    capacity_tokens = capacity_bytes // args.kv_bytes_per_token
    
    print("Configuration:")
    print(f"  Input: {args.input}")
    print(f"  Output: {args.output}")
    print(f"  Tokenizer: {args.tokenizer}")
    print(f"  System only: {args.system_only}")
    print(f"  Capacity: {args.capacity_gb} GB")
    print(f"  KV bytes per token: {args.kv_bytes_per_token}")
    print(f"  Capacity (tokens): {capacity_tokens}")
    print(f"  Block size: {args.block_size} tokens")
    print(f"  Output mode: {args.output_mode}")
    if args.output_mode > 0:
        print(f"  Max output tokens: {args.max_output_token}")
    print(f"  Concurrency: {args.concurrency}")
    print()
    
    analyzer = BlockKVCacheAnalyzer(
        tokenizer_name=args.tokenizer,
        block_size=args.block_size,
        capacity_tokens=capacity_tokens,
        output_mode=args.output_mode,
        max_output_token=args.max_output_token,
        concurrency=args.concurrency,
    )
    results = analyzer.analyze_jsonl(args.input, system_only=args.system_only)
    
    analyzer.print_results(results)
    
    if args.output:
        analyzer.save_results_to_json(results, args.output)
    
    total_tokens = sum(r['token_count'] for r in results)
    total_reused = sum(r['reused_tokens'] for r in results)
    overall_reuse_rate = total_reused / total_tokens if total_tokens > 0 else 0.0
    
    total_blocks = sum(r['total_blocks'] for r in results)
    total_reused_blocks = sum(r['reused_blocks'] for r in results)
    total_new_blocks = sum(r['new_blocks'] for r in results)
    total_evicted_blocks = sum(r['evicted_blocks'] for r in results)
    total_output_blocks = sum(r['output_blocks'] for r in results)
    total_output_evicted = sum(r['output_evicted_blocks'] for r in results)
    
    request_reuse_rates = []
    for r in results:
        if r['token_count'] > 0:
            request_reuse_rates.append(r['reused_tokens'] / r['token_count'])
    avg_request_reuse_rate = sum(request_reuse_rates) / len(request_reuse_rates) if request_reuse_rates else 0.0
    
    print(f"\nOverall Statistics:")
    print(f"  Total requests: {len(results)}")
    print(f"  Total tokens: {total_tokens}")
    print(f"  Total reused tokens: {total_reused}")
    print(f"  Overall reuse rate: {overall_reuse_rate * 100:.2f}%")
    print(f"  Average request reuse rate: {avg_request_reuse_rate * 100:.2f}%")
    print(f"  Total blocks: {total_blocks}")
    print(f"  Total reused blocks: {total_reused_blocks}")
    print(f"  Total new blocks: {total_new_blocks}")
    print(f"  Total evicted blocks: {total_evicted_blocks}")
    print(f"  Total output blocks: {total_output_blocks}")
    print(f"  Total output evicted blocks: {total_output_evicted}")
    print(f"  Final cached blocks: {analyzer.used_blocks}")
    print(f"    - Reusable blocks: {len(analyzer.lru_cache)}")
    print(f"    - Non-reusable blocks: {len(analyzer.non_reusable_blocks)}")
    print(f"  Active requests remaining: {len(analyzer.active_requests)}")


if __name__ == "__main__":
    main()
