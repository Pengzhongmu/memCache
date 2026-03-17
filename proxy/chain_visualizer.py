#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

from typing import List, Dict, Set
import argparse
import json

import matplotlib.pyplot as plt
import matplotlib.patches as mpatches


def load_results(jsonl_path: str) -> List[dict]:
    print(f"Loading results from: {jsonl_path}")
    results = []
    with open(jsonl_path, "r", encoding="utf-8") as f:
        for line in f:
            if line.strip():
                results.append(json.loads(line.strip()))
    print(f"Loaded {len(results)} records")
    return results


def build_reuse_chains(results: List[dict], min_reuse_tokens: int = 0) -> List[List[dict]]:
    if min_reuse_tokens > 0:
        print(f"Building chains with min reuse token threshold: {min_reuse_tokens}")
    
    id_to_result = {r["id"]: r for r in results}
    
    reused_by: Dict[int, List[int]] = {}
    for r in results:
        reused_from = r.get("reused_from", "N/A")
        reused_token_count = r.get("reused_token_count", 0)
        
        if reused_from != "N/A" and reused_from.startswith("#"):
            if min_reuse_tokens > 0 and reused_token_count < min_reuse_tokens:
                continue
            source_id = int(reused_from[1:])
            if source_id not in reused_by:
                reused_by[source_id] = []
            reused_by[source_id].append(r["id"])
    
    chains = []
    visited: Set[int] = set()
    
    for r in results:
        if r["id"] in visited:
            continue
        
        reused_from = r.get("reused_from", "N/A")
        reused_token_count = r.get("reused_token_count", 0)
        is_chain_start = (reused_from == "N/A" or 
                         (min_reuse_tokens > 0 and reused_token_count < min_reuse_tokens))
        
        if is_chain_start:
            chain = [r]
            visited.add(r["id"])
            
            current_id = r["id"]
            while current_id in reused_by:
                next_ids = reused_by[current_id]
                if len(next_ids) == 1:
                    next_id = next_ids[0]
                    if next_id in id_to_result:
                        chain.append(id_to_result[next_id])
                        visited.add(next_id)
                        current_id = next_id
                    else:
                        break
                else:
                    for next_id in next_ids:
                        if next_id not in visited and next_id in id_to_result:
                            sub_chain = build_subchain(next_id, id_to_result, reused_by, visited)
                            chains.append(sub_chain)
                    break
            
            chains.append(chain)
    
    return chains


def build_subchain(start_id: int, id_to_result: Dict[int, dict], 
                   reused_by: Dict[int, List[int]], visited: Set[int]) -> List[dict]:
    chain = [id_to_result[start_id]]
    visited.add(start_id)
    
    current_id = start_id
    while current_id in reused_by:
        next_ids = reused_by[current_id]
        if len(next_ids) == 1:
            next_id = next_ids[0]
            if next_id in id_to_result and next_id not in visited:
                chain.append(id_to_result[next_id])
                visited.add(next_id)
                current_id = next_id
            else:
                break
        else:
            for next_id in next_ids:
                if next_id not in visited and next_id in id_to_result:
                    sub_chain = build_subchain(next_id, id_to_result, reused_by, visited)
                    return chain + sub_chain
            break
    
    return chain


def print_chains(chains: List[List[dict]]):
    print("\n" + "=" * 100)
    print("复用链分析结果")
    print("=" * 100)
    
    for i, chain in enumerate(chains, 1):
        print(f"\n【链 {i}】共 {len(chain)} 个节点")
        print("-" * 100)
        print(f"{'节点':<8} {'时间':<32} {'经过时间(s)':<14} {'Token数':<10} {'复用来源':<12} {'复用率(%)':<10} {'复用Token数':<12}")
        print("-" * 100)
        
        for node in chain:
            print(f"#{node['id']:<7} {node['timestamp']:<32} {node['elapsed_seconds']:<14.2f} "
                  f"{node['token_count']:<10} {node['reused_from']:<12} {node['reuse_rate']:<10} "
                  f"{node['reused_token_count']:<12}")
        
        total_tokens = sum(n['token_count'] for n in chain)
        total_reused = sum(n['reused_token_count'] for n in chain)
        avg_reuse_rate = total_reused / total_tokens * 100 if total_tokens > 0 else 0
        
        print("-" * 100)
        print(f"链统计: 总Token数={total_tokens}, 总复用Token数={total_reused}, 平均复用率={avg_reuse_rate:.2f}%")
    
    print("\n" + "=" * 100)


def save_chains_to_file(chains: List[List[dict]], output_path: str):
    print(f"\nSaving chains to: {output_path}")
    with open(output_path, "w", encoding="utf-8") as f:
        f.write("=" * 100 + "\n")
        f.write("复用链分析结果\n")
        f.write("=" * 100 + "\n")
        
        for i, chain in enumerate(chains, 1):
            f.write(f"\n【链 {i}】共 {len(chain)} 个节点\n")
            f.write("-" * 100 + "\n")
            f.write(f"{'节点':<8} {'时间':<32} {'经过时间(s)':<14} {'Token数':<10} {'复用来源':<12} {'复用率(%)':<10} {'复用Token数':<12}\n")
            f.write("-" * 100 + "\n")
            
            for node in chain:
                f.write(f"#{node['id']:<7} {node['timestamp']:<32} {node['elapsed_seconds']:<14.2f} "
                       f"{node['token_count']:<10} {node['reused_from']:<12} {node['reuse_rate']:<10} "
                       f"{node['reused_token_count']:<12}\n")
            
            total_tokens = sum(n['token_count'] for n in chain)
            total_reused = sum(n['reused_token_count'] for n in chain)
            avg_reuse_rate = total_reused / total_tokens * 100 if total_tokens > 0 else 0
            
            f.write("-" * 100 + "\n")
            f.write(f"链统计: 总Token数={total_tokens}, 总复用Token数={total_reused}, 平均复用率={avg_reuse_rate:.2f}%\n")
        
        f.write("\n" + "=" * 100 + "\n")
    print(f"Saved to {output_path}")


def plot_chains(chains: List[List[dict]], output_path: str):
    print(f"\nGenerating visualization: {output_path}")
    
    fig, axes = plt.subplots(1, 2, figsize=(16, max(8, len(chains) * 2)))
    
    ax1 = axes[0]
    ax1.set_title("复用链结构图", fontsize=14, fontweight="bold")
    ax1.axis("off")
    
    y_offset = 0
    max_x = 0
    
    colors = plt.cm.Set3(range(len(chains)))
    
    for chain_idx, chain in enumerate(chains):
        x_positions = []
        y_positions = []
        
        for node_idx, node in enumerate(chain):
            x = node_idx * 2
            y = -y_offset - node_idx * 1.5
            x_positions.append(x)
            y_positions.append(y)
            
            reuse_rate = float(node['reuse_rate'].replace('%', ''))
            box_color = colors[chain_idx]
            
            bbox = dict(boxstyle="round,pad=0.3", facecolor=box_color, alpha=0.7)
            label = f"#{node['id']}\n{node['token_count']} tokens\n{node['reuse_rate']}"
            ax1.text(x, y, label, ha="center", va="center", fontsize=9, bbox=bbox)
            
            if node_idx > 0:
                ax1.annotate("", xy=(x - 1, y + 0.5), xytext=(x - 1, y + 1.0),
                           arrowprops=dict(arrowstyle="->", color="gray", lw=1.5))
        
        if chain:
            ax1.text(-1, -y_offset, f"链 {chain_idx + 1}", ha="right", va="center", 
                    fontsize=11, fontweight="bold", color=colors[chain_idx])
        
        y_offset += len(chain) * 1.5 + 2
        if x_positions:
            max_x = max(max_x, max(x_positions))
    
    ax1.set_xlim(-3, max_x + 2)
    ax1.set_ylim(-y_offset + 1, 1)
    
    ax2 = axes[1]
    ax2.set_title("复用链统计", fontsize=14, fontweight="bold")
    
    chain_lengths = [len(chain) for chain in chains]
    chain_tokens = [sum(n['token_count'] for n in chain) for chain in chains]
    chain_reuse_rates = []
    for chain in chains:
        total_tokens = sum(n['token_count'] for n in chain)
        total_reused = sum(n['reused_token_count'] for n in chain)
        rate = total_reused / total_tokens * 100 if total_tokens > 0 else 0
        chain_reuse_rates.append(rate)
    
    x = range(1, len(chains) + 1)
    width = 0.25
    
    bars1 = ax2.bar([i - width for i in x], chain_lengths, width, label='节点数', color='#2E86AB')
    bars2 = ax2.bar(x, [t/10 for t in chain_tokens], width, label='Token数/10', color='#A23B72')
    bars3 = ax2.bar([i + width for i in x], chain_reuse_rates, width, label='平均复用率(%)', color='#F18F01')
    
    ax2.set_xlabel('链编号', fontsize=12)
    ax2.set_ylabel('数值', fontsize=12)
    ax2.set_xticks(x)
    ax2.set_xticklabels([f'链 {i}' for i in x])
    ax2.legend(loc='upper right')
    ax2.grid(True, alpha=0.3, linestyle="--")
    
    for bars in [bars1, bars2, bars3]:
        for bar in bars:
            height = bar.get_height()
            ax2.annotate(f'{height:.1f}',
                        xy=(bar.get_x() + bar.get_width() / 2, height),
                        xytext=(0, 3),
                        textcoords="offset points",
                        ha='center', va='bottom', fontsize=8)
    
    plt.tight_layout()
    plt.savefig(output_path, dpi=150, bbox_inches="tight")
    print(f"Saved visualization to {output_path}")


def plot_reuse_timeline(results: List[dict], output_path: str):
    print(f"\nGenerating timeline visualization: {output_path}")
    
    fig, ax = plt.subplots(figsize=(14, 8))
    
    ids = [r['id'] for r in results]
    elapsed_times = [r['elapsed_seconds'] for r in results]
    token_counts = [r['token_count'] for r in results]
    reuse_rates = [float(r['reuse_rate'].replace('%', '')) for r in results]
    
    ax2 = ax.twinx()
    
    line1 = ax.plot(ids, elapsed_times, 'b-o', label='经过时间', markersize=6, linewidth=2)
    line2 = ax.plot(ids, token_counts, 'g-s', label='Token数', markersize=6, linewidth=2)
    line3 = ax2.plot(ids, reuse_rates, 'r-^', label='复用率(%)', markersize=6, linewidth=2)
    
    ax.set_xlabel('请求编号', fontsize=12)
    ax.set_ylabel('时间 / Token数', fontsize=12)
    ax2.set_ylabel('复用率(%)', fontsize=12, color='red')
    
    ax.set_title('请求时间线与复用率分析', fontsize=14, fontweight="bold")
    
    lines = line1 + line2 + line3
    labels = [l.get_label() for l in lines]
    ax.legend(lines, labels, loc='upper left')
    
    ax.grid(True, alpha=0.3, linestyle="--")
    
    plt.tight_layout()
    plt.savefig(output_path, dpi=150, bbox_inches="tight")
    print(f"Saved timeline to {output_path}")


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Analyze and visualize reuse chains from reuse_analyzer results",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  %(prog)s -i results.jsonl
  %(prog)s -i results.jsonl -o chains.txt
  %(prog)s -i results.jsonl --plot chains.png
  %(prog)s -i results.jsonl --timeline timeline.png
  %(prog)s -i results.jsonl --min-reuse-tokens 10
        """
    )
    
    parser.add_argument(
        "-i",
        "--input",
        type=str,
        required=True,
        help="Path to input JSONL file (from reuse_analyzer.py)"
    )
    
    parser.add_argument(
        "-o",
        "--output",
        type=str,
        default=None,
        help="Path to output text file for chains (optional)"
    )
    
    parser.add_argument(
        "--plot",
        type=str,
        default=None,
        help="Path to output PNG file for chain visualization (optional)"
    )
    
    parser.add_argument(
        "--timeline",
        type=str,
        default=None,
        help="Path to output PNG file for timeline visualization (optional)"
    )
    
    parser.add_argument(
        "--min-reuse-tokens",
        type=int,
        default=0,
        help="Minimum reuse token count threshold (default: 0, no filter). "
             "Reuse with fewer tokens will be excluded from chain analysis."
    )
    
    return parser.parse_args()


def main():
    args = parse_arguments()
    
    print("Configuration:")
    print(f"  Input: {args.input}")
    print(f"  Output: {args.output}")
    print(f"  Plot: {args.plot}")
    print(f"  Timeline: {args.timeline}")
    print(f"  Min reuse tokens: {args.min_reuse_tokens}\n")
    
    results = load_results(args.input)
    
    if not results:
        print("No results found!")
        return
    
    chains = build_reuse_chains(results, args.min_reuse_tokens)
    
    print(f"\nFound {len(chains)} reuse chains")
    
    print_chains(chains)
    
    if args.output:
        save_chains_to_file(chains, args.output)
    
    if args.plot:
        plot_chains(chains, args.plot)
    
    if args.timeline:
        plot_reuse_timeline(results, args.timeline)
    
    total_tokens = sum(r['token_count'] for r in results)
    total_reused = sum(r['reused_token_count'] for r in results)
    overall_reuse_rate = total_reused / total_tokens * 100 if total_tokens > 0 else 0
    
    print(f"\n总体统计:")
    print(f"  总请求数: {len(results)}")
    print(f"  总链数: {len(chains)}")
    print(f"  总Token数: {total_tokens}")
    print(f"  总复用Token数: {total_reused}")
    print(f"  总体复用率: {overall_reuse_rate:.2f}%")
    
    print("\n分析完成!")


if __name__ == "__main__":
    main()
