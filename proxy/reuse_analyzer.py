#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

from typing import List, Tuple, Optional
import argparse
import json
from datetime import datetime

from tqdm import tqdm
from transformers import AutoTokenizer


DEFAULT_TOKENIZER = "meta-llama/Llama-3.1-8B"
DEFAULT_BLOCK_SIZE = 128


class TokenReuseAnalyzer:
    def __init__(self, tokenizer_name: str = DEFAULT_TOKENIZER, block_size: int = 0):
        print(f"Loading tokenizer: {tokenizer_name}")
        self.tokenizer = AutoTokenizer.from_pretrained(tokenizer_name)
        self.request_history: List[Tuple[int, List[int], str]] = []
        self.start_time: Optional[datetime] = None
        self.block_size = block_size
        if block_size > 0:
            print(f"Block mode enabled: block size = {block_size} tokens")
    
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
    
    def find_longest_prefix_match(self, tokens: List[int]) -> Tuple[int, int, int]:
        if not self.request_history:
            return -1, 0, 0
        
        best_match_id = -1
        best_match_len = 0
        
        for req_id, req_tokens, _ in self.request_history:
            common_len = 0
            for i in range(min(len(tokens), len(req_tokens))):
                if tokens[i] == req_tokens[i]:
                    common_len += 1
                else:
                    break
            
            if common_len > best_match_len:
                best_match_len = common_len
                best_match_id = req_id
        
        reuse_rate = best_match_len / len(tokens) if len(tokens) > 0 else 0.0
        
        return best_match_id, best_match_len, reuse_rate
    
    def find_longest_block_prefix_match(self, tokens: List[int]) -> Tuple[int, int, int]:
        if not self.request_history:
            return -1, 0, 0
        
        best_match_id = -1
        best_match_blocks = 0
        
        for req_id, req_tokens, _ in self.request_history:
            matched_blocks = 0
            min_len = min(len(tokens), len(req_tokens))
            max_blocks = min_len // self.block_size
            
            for block_idx in range(max_blocks):
                start = block_idx * self.block_size
                end = start + self.block_size
                block_match = True
                for i in range(start, end):
                    if tokens[i] != req_tokens[i]:
                        block_match = False
                        break
                
                if block_match:
                    matched_blocks += 1
                else:
                    break
            
            if matched_blocks > best_match_blocks:
                best_match_blocks = matched_blocks
                best_match_id = req_id
        
        best_match_len = best_match_blocks * self.block_size
        reuse_rate = best_match_len / len(tokens) if len(tokens) > 0 else 0.0
        
        return best_match_id, best_match_len, reuse_rate
    
    def add_request(self, request_id: int, tokens: List[int], timestamp: str):
        self.request_history.append((request_id, tokens, timestamp))
    
    def analyze_jsonl(self, jsonl_path: str, system_only: bool = False) -> List[dict]:
        print(f"Reading and analyzing: {jsonl_path}")
        if system_only:
            print("Only analyzing requests starting with '[system]:' (excluding '[user]:' requests)")
        results = []
        skipped_count = 0
        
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
                
                if self.start_time is None:
                    self.start_time = self.parse_timestamp(timestamp)
                
                elapsed_seconds = self.calculate_elapsed_seconds(timestamp)
                
                tokens = self.tokenize(input_text)
                token_count = len(tokens)
                
                if self.block_size > 0:
                    match_id, match_len, reuse_rate = self.find_longest_block_prefix_match(tokens)
                else:
                    match_id, match_len, reuse_rate = self.find_longest_prefix_match(tokens)
                
                result = {
                    "id": len(results) + 1,
                    "timestamp": timestamp,
                    "elapsed_seconds": round(elapsed_seconds, 2),
                    "token_count": token_count,
                    "reused_from": f"#{match_id + 1}" if match_id >= 0 else "N/A",
                    "reuse_rate": f"{reuse_rate * 100:.2f}%",
                    "reused_token_count": match_len
                }
                results.append(result)
                
                self.add_request(len(results) - 1, tokens, timestamp)
                
            except json.JSONDecodeError as e:
                print(f"Warning: Failed to parse line {idx}: {e}")
                results.append({
                    "id": len(results) + 1,
                    "timestamp": "ERROR",
                    "elapsed_seconds": 0.0,
                    "token_count": 0,
                    "reused_from": "ERROR",
                    "reuse_rate": "0.00%",
                    "reused_token_count": 0
                })
        
        if skipped_count > 0:
            print(f"Skipped {skipped_count} '[user]:' requests, analyzed '[system]:' requests only")
        
        return results
    
    def print_results(self, results: List[dict]):
        print("\n" + "=" * 120)
        header = f"{'编号':<6} {'时间':<32} {'经过时间(s)':<14} {'Token数':<10} {'复用来源':<12} {'复用率(%)':<10} {'复用Token数':<12}"
        print(header)
        print("=" * 120)
        
        for result in results:
            row = f"#{result['id']:<5} {result['timestamp']:<32} {result['elapsed_seconds']:<14.2f} " \
                  f"{result['token_count']:<10} {result['reused_from']:<12} {result['reuse_rate']:<10} " \
                  f"{result['reused_token_count']:<12}"
            print(row)
        
        print("=" * 120)
    
    def save_results_to_json(self, results: List[dict], output_path: str):
        print(f"\nSaving results to: {output_path}")
        with open(output_path, "w", encoding="utf-8") as f:
            for result in results:
                f.write(json.dumps(result, ensure_ascii=False) + "\n")
        print(f"Saved {len(results)} results")


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Analyze token reuse rate in JSONL trace files",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  %(prog)s -i trace.jsonl
  %(prog)s -i trace.jsonl -o results.jsonl
  %(prog)s -i trace.jsonl --tokenizer meta-llama/Llama-3.1-8B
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
        "--block-mode",
        action="store_true",
        help=f"Enable block-based reuse analysis (block size: {DEFAULT_BLOCK_SIZE} tokens). "
             f"Each block must be fully matched for reuse."
    )
    
    parser.add_argument(
        "--block-size",
        type=int,
        default=DEFAULT_BLOCK_SIZE,
        help=f"Block size in tokens for block mode (default: {DEFAULT_BLOCK_SIZE})"
    )
    
    return parser.parse_args()


def main():
    args = parse_arguments()
    
    block_size = args.block_size if args.block_mode else 0
    
    print("Configuration:")
    print(f"  Input: {args.input}")
    print(f"  Output: {args.output}")
    print(f"  Tokenizer: {args.tokenizer}")
    print(f"  System only: {args.system_only}")
    print(f"  Block mode: {args.block_mode}")
    if args.block_mode:
        print(f"  Block size: {args.block_size}")
    print()
    
    analyzer = TokenReuseAnalyzer(tokenizer_name=args.tokenizer, block_size=block_size)
    results = analyzer.analyze_jsonl(args.input, system_only=args.system_only)
    
    analyzer.print_results(results)
    
    if args.output:
        analyzer.save_results_to_json(results, args.output)
    
    total_tokens = sum(r['token_count'] for r in results)
    total_reused = sum(r['reused_token_count'] for r in results)
    overall_reuse_rate = total_reused / total_tokens if total_tokens > 0 else 0.0
    
    request_reuse_rates = []
    for r in results:
        if r['token_count'] > 0:
            request_reuse_rates.append(r['reused_token_count'] / r['token_count'])
    avg_request_reuse_rate = sum(request_reuse_rates) / len(request_reuse_rates) if request_reuse_rates else 0.0
    
    print(f"\nOverall Statistics:")
    print(f"  Total requests: {len(results)}")
    print(f"  Total tokens: {total_tokens}")
    print(f"  Total reused tokens: {total_reused}")
    print(f"  Overall reuse rate: {overall_reuse_rate * 100:.2f}%")
    print(f"  Average request reuse rate: {avg_request_reuse_rate * 100:.2f}%")


if __name__ == "__main__":
    main()
