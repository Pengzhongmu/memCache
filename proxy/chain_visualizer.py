#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0

from typing import List, Dict, Set, Tuple
import argparse
import json

import matplotlib.pyplot as plt
import matplotlib

matplotlib.rcParams['font.sans-serif'] = ['SimHei', 'Microsoft YaHei', 'Arial Unicode MS', 'DejaVu Sans']
matplotlib.rcParams['axes.unicode_minus'] = False


def load_results(jsonl_path: str) -> List[dict]:
    print(f"Loading results from: {jsonl_path}")
    results = []
    with open(jsonl_path, "r", encoding="utf-8") as f:
        for line in f:
            if line.strip():
                results.append(json.loads(line.strip()))
    print(f"Loaded {len(results)} records")
    return results


def is_chain_start(r: dict, min_reuse_tokens: int) -> bool:
    reused_from = r.get("reused_from", "N/A")
    reused_token_count = r.get("reused_token_count", 0)
    
    if min_reuse_tokens > 0:
        return reused_token_count < min_reuse_tokens
    else:
        return reused_from == "N/A" or reused_token_count == 0


def is_valid_reuse(r: dict, min_reuse_tokens: int) -> bool:
    reused_from = r.get("reused_from", "N/A")
    reused_token_count = r.get("reused_token_count", 0)
    
    if reused_from == "N/A" or not reused_from.startswith("#"):
        return False
    
    if min_reuse_tokens > 0 and reused_token_count < min_reuse_tokens:
        return False
    
    return True


def build_reuse_chains(results: List[dict], min_reuse_tokens: int = 0) -> List[List[dict]]:
    if min_reuse_tokens > 0:
        print(f"Building chains with min reuse token threshold: {min_reuse_tokens}")
    
    id_to_result = {r["id"]: r for r in results}
    
    reused_by: Dict[int, List[int]] = {}
    for r in results:
        if is_valid_reuse(r, min_reuse_tokens):
            source_id = int(r["reused_from"][1:])
            if source_id not in reused_by:
                reused_by[source_id] = []
            reused_by[source_id].append(r["id"])
    
    chain_starts = [r for r in results if is_chain_start(r, min_reuse_tokens)]
    print(f"Found {len(chain_starts)} chain start nodes")
    
    chains = []
    
    for start_node in chain_starts:
        node_chains = build_all_chains_from_start(start_node["id"], id_to_result, reused_by)
        chains.extend(node_chains)
    
    print(f"Built {len(chains)} chains")
    return chains


def build_all_chains_from_start(start_id: int, id_to_result: Dict[int, dict], 
                                 reused_by: Dict[int, List[int]]) -> List[List[dict]]:
    all_chains = []
    
    def dfs(current_id: int, current_chain: List[int]):
        current_chain.append(current_id)
        
        if current_id not in reused_by or not reused_by[current_id]:
            chain_nodes = []
            for i, nid in enumerate(current_chain):
                node = id_to_result[nid].copy()
                if i > 0:
                    prev_id = current_chain[i-1]
                    prev_node = id_to_result[prev_id]
                    node['reuse_interval'] = node['elapsed_seconds'] - prev_node['elapsed_seconds']
                else:
                    node['reuse_interval'] = 0.0
                chain_nodes.append(node)
            all_chains.append(chain_nodes)
            return
        
        for child_id in reused_by[current_id]:
            dfs(child_id, current_chain.copy())
    
    dfs(start_id, [])
    return all_chains


def build_chain_tree(results: List[dict], min_reuse_tokens: int = 0) -> List[dict]:
    if min_reuse_tokens > 0:
        print(f"Building chain trees with min reuse token threshold: {min_reuse_tokens}")
    
    id_to_result = {r["id"]: r for r in results}
    
    reused_by: Dict[int, List[int]] = {}
    for r in results:
        if is_valid_reuse(r, min_reuse_tokens):
            source_id = int(r["reused_from"][1:])
            if source_id not in reused_by:
                reused_by[source_id] = []
            reused_by[source_id].append(r["id"])
    
    chain_starts = [r for r in results if is_chain_start(r, min_reuse_tokens)]
    print(f"Found {len(chain_starts)} chain start nodes")
    
    trees = []
    for start_node in chain_starts:
        tree = build_tree_node(start_node["id"], id_to_result, reused_by)
        trees.append(tree)
    
    print(f"Built {len(trees)} chain trees")
    return trees


def build_tree_node(node_id: int, id_to_result: Dict[int, dict], 
                    reused_by: Dict[int, List[int]], parent_id: int = None) -> dict:
    node_data = id_to_result[node_id].copy()
    
    if parent_id:
        parent_data = id_to_result[parent_id]
        node_data['reuse_interval'] = node_data['elapsed_seconds'] - parent_data['elapsed_seconds']
    else:
        node_data['reuse_interval'] = 0.0
    
    children = []
    if node_id in reused_by:
        for child_id in reused_by[node_id]:
            child_tree = build_tree_node(child_id, id_to_result, reused_by, node_id)
            children.append(child_tree)
    
    return {
        "data": node_data,
        "children": children
    }


def print_chains(chains: List[List[dict]], max_display: int = 10):
    print("\n" + "=" * 140)
    print("复用链分析结果")
    print("=" * 140)
    
    display_chains = chains[:max_display]
    if len(chains) > max_display:
        print(f"\n显示前 {max_display} 条链（共 {len(chains)} 条）")
    
    for i, chain in enumerate(display_chains, 1):
        print(f"\n【链 {i}】共 {len(chain)} 个节点")
        print("-" * 140)
        print(f"{'节点':<8} {'时间':<32} {'经过时间(s)':<14} {'复用间隔(s)':<14} {'Token数':<10} {'复用来源':<12} {'复用率(%)':<10} {'复用Token数':<12}")
        print("-" * 140)
        
        for node in chain:
            print(f"#{node['id']:<7} {node['timestamp']:<32} {node['elapsed_seconds']:<14.2f} "
                  f"{node['reuse_interval']:<14.2f} {node['token_count']:<10} {node['reused_from']:<12} {node['reuse_rate']:<10} "
                  f"{node['reused_token_count']:<12}")
        
        total_tokens = sum(n['token_count'] for n in chain)
        total_reused = sum(n['reused_token_count'] for n in chain)
        avg_reuse_rate = total_reused / total_tokens * 100 if total_tokens > 0 else 0
        
        print("-" * 140)
        print(f"链统计: 总Token数={total_tokens}, 总复用Token数={total_reused}, 平均复用率={avg_reuse_rate:.2f}%")
    
    print("\n" + "=" * 140)


def print_chain_trees(trees: List[dict], max_display: int = 10):
    print("\n" + "=" * 120)
    print("复用链树形结构")
    print("=" * 120)
    
    display_trees = trees[:max_display]
    if len(trees) > max_display:
        print(f"\n显示前 {max_display} 棵树（共 {len(trees)} 棵）")
    
    for i, tree in enumerate(display_trees, 1):
        print(f"\n【树 {i}】")
        print("-" * 120)
        print_tree_node(tree, prefix="", is_last=True)
    
    print("\n" + "=" * 120)


def print_tree_node(node: dict, prefix: str, is_last: bool):
    data = node["data"]
    children = node["children"]
    
    connector = "└── " if is_last else "├── "
    
    print(f"{prefix}{connector}#{data['id']} | 时间:{data['timestamp']} | 经过时间:{data['elapsed_seconds']:.2f}s | 复用间隔:{data['reuse_interval']:.2f}s | Token数:{data['token_count']} | 复用率:{data['reuse_rate']} | 复用Token数:{data['reused_token_count']} | 复用来源:{data['reused_from']}")
    
    new_prefix = prefix + ("    " if is_last else "│   ")
    
    for idx, child in enumerate(children):
        is_last_child = (idx == len(children) - 1)
        print_tree_node(child, new_prefix, is_last_child)


def save_chains_to_file(chains: List[List[dict]], output_path: str):
    print(f"\nSaving chains to: {output_path}")
    with open(output_path, "w", encoding="utf-8") as f:
        f.write("=" * 120 + "\n")
        f.write("复用链分析结果\n")
        f.write(f"共 {len(chains)} 条链\n")
        f.write("=" * 120 + "\n")
        
        for i, chain in enumerate(chains, 1):
            f.write(f"\n【链 {i}】共 {len(chain)} 个节点\n")
            f.write("-" * 120 + "\n")
            f.write(f"{'节点':<8} {'时间':<32} {'经过时间(s)':<14} {'Token数':<10} {'复用来源':<12} {'复用率(%)':<10} {'复用Token数':<12}\n")
            f.write("-" * 120 + "\n")
            
            for node in chain:
                f.write(f"#{node['id']:<7} {node['timestamp']:<32} {node['elapsed_seconds']:<14.2f} "
                       f"{node['token_count']:<10} {node['reused_from']:<12} {node['reuse_rate']:<10} "
                       f"{node['reused_token_count']:<12}\n")
            
            total_tokens = sum(n['token_count'] for n in chain)
            total_reused = sum(n['reused_token_count'] for n in chain)
            avg_reuse_rate = total_reused / total_tokens * 100 if total_tokens > 0 else 0
            
            f.write("-" * 120 + "\n")
            f.write(f"链统计: 总Token数={total_tokens}, 总复用Token数={total_reused}, 平均复用率={avg_reuse_rate:.2f}%\n")
        
        f.write("\n" + "=" * 120 + "\n")
    print(f"Saved {len(chains)} chains to {output_path}")


def save_chain_trees_to_file(trees: List[dict], output_path: str):
    print(f"\nSaving chain trees to: {output_path}")
    with open(output_path, "w", encoding="utf-8") as f:
        f.write("=" * 120 + "\n")
        f.write("复用链树形结构\n")
        f.write(f"共 {len(trees)} 棵树\n")
        f.write("=" * 120 + "\n")
        
        all_subchains = []
        
        for i, tree in enumerate(trees, 1):
            f.write(f"\n【树 {i}】\n")
            f.write("-" * 120 + "\n")
            save_tree_node(f, tree, prefix="", is_last=True, subchains=all_subchains)
        
        f.write("\n" + "=" * 120 + "\n")
        
        if all_subchains:
            f.write("\n【所有子链总结】\n")
            f.write("-" * 140 + "\n")
            f.write(f"{'序号':<6} {'头节点':<10} {'尾节点':<10} {'经过时间(s)':<14} {'平均复用时间(s)':<14} {'复用Token最大':<14} {'复用Token最小':<14} {'复用Token平均':<14}\n")
            f.write("-" * 140 + "\n")
            
            for idx, chain_info in enumerate(all_subchains, 1):
                f.write(f"{idx:<6} #{chain_info['head_id']:<9} #{chain_info['tail_id']:<9} "
                       f"{chain_info['total_elapsed']:<14.2f} {chain_info['avg_reuse_interval']:<14.2f} "
                       f"{chain_info['max_reused']:<14} {chain_info['min_reused']:<14} {chain_info['avg_reused']:<14.2f}\n")
            
            f.write("-" * 140 + "\n")
            f.write(f"共 {len(all_subchains)} 条子链\n")
        
        f.write("\n" + "=" * 120 + "\n")
    print(f"Saved {len(trees)} trees to {output_path}")


def save_tree_node(f, node: dict, prefix: str, is_last: bool, path: List[dict] = None, subchains: List[dict] = None):
    data = node["data"]
    children = node["children"]
    
    if path is None:
        path = []
    if subchains is None:
        subchains = []
    
    current_path = path + [data]
    
    connector = "└── " if is_last else "├── "
    
    f.write(f"{prefix}{connector}#{data['id']} | 时间:{data['timestamp']} | 经过时间:{data['elapsed_seconds']:.2f}s | 复用间隔:{data['reuse_interval']:.2f}s | Token数:{data['token_count']} | 复用率:{data['reuse_rate']} | 复用Token数:{data['reused_token_count']} | 复用来源:{data['reused_from']}\n")
    
    new_prefix = prefix + ("    " if is_last else "│   ")
    
    if not children:
        start_time = current_path[0]['elapsed_seconds']
        end_time = current_path[-1]['elapsed_seconds']
        total_elapsed = end_time - start_time
        
        reused_tokens_from_second = [n['reused_token_count'] for n in current_path[1:]]
        if reused_tokens_from_second:
            max_reused = max(reused_tokens_from_second)
            min_reused = min(reused_tokens_from_second)
            avg_reused = sum(reused_tokens_from_second) / len(reused_tokens_from_second)
        else:
            max_reused = 0
            min_reused = 0
            avg_reused = 0.0
        
        reuse_intervals = [n['reuse_interval'] for n in current_path[1:]]
        if reuse_intervals:
            avg_reuse_interval = sum(reuse_intervals) / len(reuse_intervals)
        else:
            avg_reuse_interval = 0.0
        
        f.write(f"{new_prefix}┌─ [子链统计] 总经过时间:{total_elapsed:.2f}s | 平均复用时间:{avg_reuse_interval:.2f}s | 复用Token数 最大:{max_reused} 最小:{min_reused} 平均:{avg_reused:.2f}\n")
        
        if len(current_path) > 1:
            subchains.append({
                'head_id': current_path[0]['id'],
                'tail_id': current_path[-1]['id'],
                'total_elapsed': total_elapsed,
                'avg_reuse_interval': avg_reuse_interval,
                'max_reused': max_reused,
                'min_reused': min_reused,
                'avg_reused': avg_reused
            })
    
    for idx, child in enumerate(children):
        is_last_child = (idx == len(children) - 1)
        save_tree_node(f, child, new_prefix, is_last_child, current_path, subchains)


def plot_chains(chains: List[List[dict]], output_path: str, max_chains: int = 20):
    print(f"\nGenerating visualization: {output_path}")
    
    sorted_chains = sorted(chains, key=lambda x: len(x), reverse=True)
    display_chains = sorted_chains[:max_chains]
    
    if len(chains) > max_chains:
        print(f"Showing top {max_chains} longest chains (total: {len(chains)})")
    
    fig, axes = plt.subplots(1, 2, figsize=(18, 10))
    
    ax1 = axes[0]
    ax1.set_title(f"复用链结构图 (Top {len(display_chains)} longest)", fontsize=14, fontweight="bold")
    ax1.axis("off")
    
    y_offset = 0
    max_x = 0
    
    colors = plt.cm.tab20(range(len(display_chains)))
    
    for chain_idx, chain in enumerate(display_chains):
        for node_idx, node in enumerate(chain):
            x = node_idx * 2
            y = -y_offset - node_idx * 1.8
            max_x = max(max_x, x)
            
            reuse_rate = float(node['reuse_rate'].replace('%', ''))
            box_color = colors[chain_idx]
            
            bbox = dict(boxstyle="round,pad=0.4", facecolor=box_color, alpha=0.8, edgecolor="black", linewidth=1)
            label = f"#{node['id']}\n{node['token_count']} tokens\n{node['reuse_rate']}"
            ax1.text(x, y, label, ha="center", va="center", fontsize=8, bbox=bbox, fontweight="bold")
            
            if node_idx > 0:
                prev_x = (node_idx - 1) * 2
                prev_y = -y_offset - (node_idx - 1) * 1.8
                ax1.annotate("", xy=(x - 0.8, y + 0.6), xytext=(prev_x + 0.8, prev_y - 0.6),
                           arrowprops=dict(arrowstyle="->", color="black", lw=2))
        
        if chain:
            ax1.text(-2, -y_offset, f"Chain {chain_idx + 1}\n({len(chain)} nodes)", 
                    ha="right", va="center", fontsize=10, fontweight="bold", color=colors[chain_idx])
        
        y_offset += len(chain) * 1.8 + 3
    
    ax1.set_xlim(-5, max_x + 3)
    ax1.set_ylim(-y_offset + 2, 2)
    
    ax2 = axes[1]
    ax2.set_title("复用链统计", fontsize=14, fontweight="bold")
    
    chain_lengths = [len(chain) for chain in display_chains]
    chain_tokens = [sum(n['token_count'] for n in chain) for chain in display_chains]
    chain_reuse_rates = []
    for chain in display_chains:
        total_tokens = sum(n['token_count'] for n in chain)
        total_reused = sum(n['reused_token_count'] for n in chain)
        rate = total_reused / total_tokens * 100 if total_tokens > 0 else 0
        chain_reuse_rates.append(rate)
    
    x = range(1, len(display_chains) + 1)
    width = 0.25
    
    bars1 = ax2.bar([i - width for i in x], chain_lengths, width, label='Nodes', color='#2E86AB', edgecolor='black')
    bars2 = ax2.bar(x, [t/100 for t in chain_tokens], width, label='Tokens/100', color='#A23B72', edgecolor='black')
    bars3 = ax2.bar([i + width for i in x], chain_reuse_rates, width, label='Reuse Rate (%)', color='#F18F01', edgecolor='black')
    
    ax2.set_xlabel('Chain Number', fontsize=12, fontweight="bold")
    ax2.set_ylabel('Value', fontsize=12, fontweight="bold")
    ax2.set_xticks(x)
    ax2.set_xticklabels([f'{i}' for i in x], fontsize=9)
    ax2.legend(loc='upper right', fontsize=10)
    ax2.grid(True, alpha=0.3, linestyle="--")
    
    for bars in [bars1, bars2, bars3]:
        for bar in bars:
            height = bar.get_height()
            ax2.annotate(f'{height:.0f}',
                        xy=(bar.get_x() + bar.get_width() / 2, height),
                        xytext=(0, 3),
                        textcoords="offset points",
                        ha='center', va='bottom', fontsize=7, fontweight="bold")
    
    plt.tight_layout()
    plt.savefig(output_path, dpi=200, bbox_inches="tight", facecolor='white', edgecolor='none')
    plt.close()
    print(f"Saved visualization to {output_path}")


def plot_chain_trees(trees: List[dict], output_path: str, max_trees: int = 10):
    print(f"\nGenerating tree visualization: {output_path}")
    
    sorted_trees = sorted(trees, key=lambda t: count_tree_nodes(t), reverse=True)
    display_trees = sorted_trees[:max_trees]
    
    if len(trees) > max_trees:
        print(f"Showing top {max_trees} largest trees (total: {len(trees)})")
    
    fig, ax = plt.subplots(figsize=(20, max(12, len(display_trees) * 3)))
    ax.set_title("复用链树形结构图", fontsize=14, fontweight="bold")
    ax.axis("off")
    
    y_offset = 0
    
    colors = plt.cm.tab20(range(len(display_trees)))
    
    for tree_idx, tree in enumerate(display_trees):
        tree_color = colors[tree_idx]
        draw_tree_node(ax, tree, x=0, y=-y_offset, x_offset=0, tree_color=tree_color)
        
        node_count = count_tree_nodes(tree)
        ax.text(-3, -y_offset, f"Tree {tree_idx + 1}\n({node_count} nodes)", 
               ha="right", va="center", fontsize=10, fontweight="bold", color=tree_color)
        
        tree_height = get_tree_height(tree)
        y_offset += tree_height * 2.5 + 4
    
    ax.set_xlim(-5, 50)
    ax.set_ylim(-y_offset + 2, 2)
    
    plt.tight_layout()
    plt.savefig(output_path, dpi=200, bbox_inches="tight", facecolor='white', edgecolor='none')
    plt.close()
    print(f"Saved tree visualization to {output_path}")


def draw_tree_node(ax, node: dict, x: float, y: float, x_offset: float, tree_color) -> float:
    data = node["data"]
    children = node["children"]
    
    bbox = dict(boxstyle="round,pad=0.3", facecolor=tree_color, alpha=0.8, edgecolor="black", linewidth=1)
    label = f"#{data['id']}\n{data['token_count']}t\n{data['reuse_rate']}"
    ax.text(x, y, label, ha="center", va="center", fontsize=7, bbox=bbox, fontweight="bold")
    
    if not children:
        return x
    
    child_x_start = x - (len(children) - 1) * 2
    current_x = child_x_start
    
    for child in children:
        child_x = current_x
        child_y = y - 2.5
        
        ax.annotate("", xy=(child_x, child_y + 0.8), xytext=(x, y - 0.8),
                   arrowprops=dict(arrowstyle="->", color="black", lw=1.5))
        
        draw_tree_node(ax, child, child_x, child_y, current_x, tree_color)
        current_x += 4
    
    return max(current_x, x)


def count_tree_nodes(node: dict) -> int:
    count = 1
    for child in node["children"]:
        count += count_tree_nodes(child)
    return count


def get_tree_height(node: dict) -> int:
    if not node["children"]:
        return 1
    return 1 + max(get_tree_height(child) for child in node["children"])


def plot_reuse_timeline(results: List[dict], output_path: str):
    print(f"\nGenerating timeline visualization: {output_path}")
    
    fig, ax = plt.subplots(figsize=(16, 8))
    
    ids = [r['id'] for r in results]
    elapsed_times = [r['elapsed_seconds'] for r in results]
    token_counts = [r['token_count'] for r in results]
    reuse_rates = [float(r['reuse_rate'].replace('%', '')) for r in results]
    
    ax2 = ax.twinx()
    
    line1 = ax.plot(ids, elapsed_times, 'b-', label='Elapsed Time (s)', linewidth=1.5, alpha=0.8)
    line2 = ax.plot(ids, token_counts, 'g-', label='Token Count', linewidth=1.5, alpha=0.8)
    line3 = ax2.plot(ids, reuse_rates, 'r-', label='Reuse Rate (%)', linewidth=1.5, alpha=0.8)
    
    ax.set_xlabel('Request ID', fontsize=12, fontweight="bold")
    ax.set_ylabel('Time (s) / Token Count', fontsize=12, fontweight="bold")
    ax2.set_ylabel('Reuse Rate (%)', fontsize=12, fontweight="bold", color='red')
    ax2.tick_params(axis='y', labelcolor='red')
    
    ax.set_title('Request Timeline and Reuse Rate Analysis', fontsize=14, fontweight="bold")
    
    lines = line1 + line2 + line3
    labels = [l.get_label() for l in lines]
    ax.legend(lines, labels, loc='upper left', fontsize=10)
    
    ax.grid(True, alpha=0.3, linestyle="--")
    
    plt.tight_layout()
    plt.savefig(output_path, dpi=200, bbox_inches="tight", facecolor='white', edgecolor='none')
    plt.close()
    print(f"Saved timeline to {output_path}")


def plot_reuse_distribution(results: List[dict], output_path: str):
    print(f"\nGenerating distribution visualization: {output_path}")
    
    fig, axes = plt.subplots(2, 2, figsize=(14, 10))
    
    reuse_rates = [float(r['reuse_rate'].replace('%', '')) for r in results]
    token_counts = [r['token_count'] for r in results]
    reused_counts = [r['reused_token_count'] for r in results]
    
    ax1 = axes[0, 0]
    ax1.hist(reuse_rates, bins=50, color='#2E86AB', edgecolor='black', alpha=0.7)
    ax1.set_xlabel('Reuse Rate (%)', fontsize=11, fontweight="bold")
    ax1.set_ylabel('Frequency', fontsize=11, fontweight="bold")
    ax1.set_title('Reuse Rate Distribution', fontsize=12, fontweight="bold")
    ax1.grid(True, alpha=0.3, linestyle="--")
    
    ax2 = axes[0, 1]
    ax2.hist(token_counts, bins=50, color='#A23B72', edgecolor='black', alpha=0.7)
    ax2.set_xlabel('Token Count', fontsize=11, fontweight="bold")
    ax2.set_ylabel('Frequency', fontsize=11, fontweight="bold")
    ax2.set_title('Token Count Distribution', fontsize=12, fontweight="bold")
    ax2.grid(True, alpha=0.3, linestyle="--")
    
    ax3 = axes[1, 0]
    ax3.scatter(token_counts, reuse_rates, alpha=0.5, c='#F18F01', edgecolors='black', linewidths=0.5)
    ax3.set_xlabel('Token Count', fontsize=11, fontweight="bold")
    ax3.set_ylabel('Reuse Rate (%)', fontsize=11, fontweight="bold")
    ax3.set_title('Token Count vs Reuse Rate', fontsize=12, fontweight="bold")
    ax3.grid(True, alpha=0.3, linestyle="--")
    
    ax4 = axes[1, 1]
    nonzero_reused = [r for r in reused_counts if r > 0]
    if nonzero_reused:
        ax4.hist(nonzero_reused, bins=50, color='#28A745', edgecolor='black', alpha=0.7)
    ax4.set_xlabel('Reused Token Count', fontsize=11, fontweight="bold")
    ax4.set_ylabel('Frequency', fontsize=11, fontweight="bold")
    ax4.set_title('Reused Token Count Distribution (non-zero)', fontsize=12, fontweight="bold")
    ax4.grid(True, alpha=0.3, linestyle="--")
    
    plt.tight_layout()
    plt.savefig(output_path, dpi=200, bbox_inches="tight", facecolor='white', edgecolor='none')
    plt.close()
    print(f"Saved distribution to {output_path}")


def parse_arguments() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Analyze and visualize reuse chains from reuse_analyzer results",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="""
Examples:
  %(prog)s -i results.jsonl
  %(prog)s -i results.jsonl -o chains.txt
  %(prog)s -i results.jsonl --plot chains.png
  %(prog)s -i results.jsonl --tree trees.txt
  %(prog)s -i results.jsonl --tree-plot trees.png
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
        "--tree",
        type=str,
        default=None,
        help="Path to output text file for tree structure (optional)"
    )
    
    parser.add_argument(
        "--plot",
        type=str,
        default=None,
        help="Path to output PNG file for chain visualization (optional)"
    )
    
    parser.add_argument(
        "--tree-plot",
        type=str,
        default=None,
        help="Path to output PNG file for tree visualization (optional)"
    )
    
    parser.add_argument(
        "--timeline",
        type=str,
        default=None,
        help="Path to output PNG file for timeline visualization (optional)"
    )
    
    parser.add_argument(
        "--distribution",
        type=str,
        default=None,
        help="Path to output PNG file for distribution visualization (optional)"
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
    print(f"  Tree: {args.tree}")
    print(f"  Plot: {args.plot}")
    print(f"  Tree Plot: {args.tree_plot}")
    print(f"  Timeline: {args.timeline}")
    print(f"  Distribution: {args.distribution}")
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
    
    if args.tree or args.tree_plot:
        trees = build_chain_tree(results, args.min_reuse_tokens)
        
        if args.tree:
            print_chain_trees(trees)
            save_chain_trees_to_file(trees, args.tree)
        
        if args.tree_plot:
            plot_chain_trees(trees, args.tree_plot)
    
    if args.plot:
        plot_chains(chains, args.plot)
    
    if args.timeline:
        plot_reuse_timeline(results, args.timeline)
    
    if args.distribution:
        plot_reuse_distribution(results, args.distribution)
    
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
