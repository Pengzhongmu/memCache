"""
KVCache 容量模拟器（性能优化版）

本模块模拟在给定 KVCache 容量限制下，请求轨迹的实际前缀复用率。

核心概念：
1. 前缀复用：当一个请求的输入与之前某个请求的输入有共同前缀时，
   可以复用该前缀的 KVCache，避免重复计算。

2. 缓存淘汰：当缓存容量不足时，需要淘汰一些节点的缓存数据。
   本实现采用 LRU（最近最少使用）策略，优先淘汰最久未访问的叶子节点。

3. 传递性复用：当中间节点被淘汰后，新请求可以追溯到上层可用节点进行复用，
   但复用量受限于链路上各节点的最小复用 token 数。

性能优化：
- 使用 SortedDict 维护叶子节点，淘汰操作 O(log n)
- 每次淘汰时重建叶子集合，确保正确性
- 使用列表推导式优化叶子检查
"""

from __future__ import annotations

import argparse
import math
import re
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional, Tuple

import pandas as pd
from sortedcontainers import SortedDict


@dataclass
class NodeState:
    """
    节点状态类，记录每个请求在缓存中的状态信息。
    """
    node_id: int
    timestamp: float
    total_tokens: int
    source_id: Optional[int]
    planned_reuse_tokens: int
    actual_reuse_tokens: int = 0
    stored_new_tokens: int = 0
    children: List[int] = field(default_factory=list)
    last_access: float = 0.0
    is_evicted: bool = False

    @property
    def available_tokens(self) -> int:
        if self.is_evicted:
            return 0
        return self.actual_reuse_tokens + self.stored_new_tokens


def parse_request_id(value: object) -> Optional[int]:
    if value is None:
        return None
    if isinstance(value, float) and math.isnan(value):
        return None
    text = str(value).strip()
    if not text:
        return None
    match = re.search(r"\d+", text)
    if not match:
        return None
    return int(match.group())


def to_int(value: object) -> int:
    if value is None:
        return 0
    if isinstance(value, float) and math.isnan(value):
        return 0
    return int(round(float(value)))


def load_trace(excel_path: Path) -> List[dict]:
    df = pd.read_excel(excel_path)
    if df.shape[1] < 6:
        raise ValueError("rawData.xlsx 至少需要 6 列：节点、经过时间、Token数、复用来源、复用率、复用Token数。")

    col_node = df.columns[0]
    col_time = df.columns[1]
    col_tokens = df.columns[2]
    col_source = df.columns[3]
    col_reuse_tokens = df.columns[5]

    records: List[dict] = []
    for _, row in df.iterrows():
        node_id = parse_request_id(row[col_node])
        if node_id is None:
            continue

        t = float(row[col_time])
        token_num = to_int(row[col_tokens])
        source_id = parse_request_id(row[col_source])
        planned_reuse = to_int(row[col_reuse_tokens])
        planned_reuse = max(0, min(planned_reuse, token_num))

        records.append(
            {
                "node_id": node_id,
                "timestamp": t,
                "tokens": token_num,
                "source_id": source_id,
                "planned_reuse_tokens": planned_reuse,
            }
        )

    records.sort(key=lambda x: (x["timestamp"], x["node_id"]))
    return records


def load_trace_jsonl_format(jsonl_path: Path) -> List[dict]:
    import json as _json

    records: List[dict] = []
    with open(jsonl_path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            data = _json.loads(line)

            node_id = data.get("id")
            if node_id is None:
                continue
            t = float(data.get("elapsed_seconds", 0))
            token_num = to_int(data.get("token_count", 0))
            source_id = parse_request_id(data.get("reused_from"))
            planned_reuse = to_int(data.get("reused_token_count", 0))
            planned_reuse = max(0, min(planned_reuse, token_num))

            records.append(
                {
                    "node_id": node_id,
                    "timestamp": t,
                    "tokens": token_num,
                    "source_id": source_id,
                    "planned_reuse_tokens": planned_reuse,
                }
            )

    records.sort(key=lambda x: (x["timestamp"], x["node_id"]))
    return records


def load_trace_jsonl_xlsx_format(jsonl_path: Path) -> List[dict]:
    import json as _json

    records: List[dict] = []
    with open(jsonl_path, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            data = _json.loads(line)

            node_id = parse_request_id(data.get("节点") or data.get("node") or data.get("id"))
            if node_id is None:
                continue
            t = float(data.get("经过时间(s)") or data.get("elapsed_seconds") or data.get("timestamp") or 0)
            token_num = to_int(data.get("Token数") or data.get("token_count") or data.get("tokens") or 0)
            source_id = parse_request_id(data.get("复用来源") or data.get("reused_from") or data.get("source"))
            planned_reuse = to_int(data.get("复用Token数") or data.get("reused_token_count") or 0)
            planned_reuse = max(0, min(planned_reuse, token_num))

            records.append(
                {
                    "node_id": node_id,
                    "timestamp": t,
                    "tokens": token_num,
                    "source_id": source_id,
                    "planned_reuse_tokens": planned_reuse,
                }
            )

    records.sort(key=lambda x: (x["timestamp"], x["node_id"]))
    return records


def propagate_eviction(nodes: Dict[int, NodeState], victim: NodeState) -> None:
    """
    传播淘汰影响：当节点被淘汰时，递归更新所有后代节点的复用能力。
    """
    
    def update_descendants(node: NodeState, parent_available_decrease: int):
        if parent_available_decrease <= 0:
            return
        
        old_actual_reuse = node.actual_reuse_tokens
        new_actual_reuse = max(0, node.actual_reuse_tokens - parent_available_decrease)
        reuse_decrease = old_actual_reuse - new_actual_reuse
        
        if reuse_decrease > 0:
            node.actual_reuse_tokens = new_actual_reuse
        
        old_available = old_actual_reuse + node.stored_new_tokens
        new_available = new_actual_reuse + node.stored_new_tokens
        available_decrease = old_available - new_available
        
        for child_id in node.children:
            child = nodes.get(child_id)
            if child is not None:
                update_descendants(child, available_decrease)
    
    for child_id in victim.children:
        child = nodes.get(child_id)
        if child is not None:
            update_descendants(child, victim.stored_new_tokens)


def find_available_ancestor(nodes: Dict[int, NodeState], source_id: Optional[int]) -> tuple[Optional[NodeState], int]:
    """
    查找可用的祖先节点用于传递性复用。
    """
    if source_id is None:
        return None, 0
    
    chain_reuse_limits = []
    current_id = source_id
    
    while current_id is not None:
        node = nodes.get(current_id)
        if node is None:
            return None, 0
        
        if not node.is_evicted:
            return node, min(chain_reuse_limits) if chain_reuse_limits else node.available_tokens
        
        chain_reuse_limits.append(node.actual_reuse_tokens)
        current_id = node.source_id
    
    return None, 0


def is_dynamic_leaf(node: NodeState, nodes: Dict[int, NodeState]) -> bool:
    """判断节点是否为动态叶子节点。"""
    if node.stored_new_tokens <= 0 or node.is_evicted:
        return False
    
    if not node.children:
        return True
    
    for child_id in node.children:
        child = nodes.get(child_id)
        if child is not None and child.stored_new_tokens > 0:
            return False
    return True


def build_leaf_sorted_dict(nodes: Dict[int, NodeState]) -> SortedDict:
    """构建叶子节点的 SortedDict。"""
    sorted_leaves = SortedDict()
    for node in nodes.values():
        if is_dynamic_leaf(node, nodes):
            key = (node.last_access, node.timestamp, node.node_id)
            sorted_leaves[key] = node.node_id
    return sorted_leaves


def simulate(trace_records: List[dict], capacity_tokens: int, verbose: bool = True) -> dict:
    """
    模拟在给定缓存容量下的请求处理过程，计算实际复用率。
    """
    if capacity_tokens < 0:
        raise ValueError("capacity_tokens 必须是非负整数。")

    nodes: Dict[int, NodeState] = {}
    used_capacity = 0
    total_tokens_all = 0
    total_actual_reuse = 0
    evicted_tokens_total = 0
    missing_source_requests = 0
    missing_source_tokens = 0
    
    total_requests = len(trace_records)
    progress_interval = max(1, total_requests // 20)

    for idx, req in enumerate(trace_records):
        if verbose and idx % progress_interval == 0:
            print(f"Progress: {idx}/{total_requests} ({100*idx//total_requests}%)", flush=True)
        
        node_id = req["node_id"]
        timestamp = req["timestamp"]
        total_tokens = req["tokens"]
        source_id = req["source_id"]
        planned_reuse = req["planned_reuse_tokens"]

        source, max_reuse_tokens = find_available_ancestor(nodes, source_id)
        
        if source_id is not None and source is None:
            missing_source_requests += 1
            missing_source_tokens += total_tokens
        
        source_available = min(source.available_tokens, max_reuse_tokens) if source is not None else 0
        actual_reuse = min(planned_reuse, source_available)
        new_tokens = total_tokens - actual_reuse
        if new_tokens < 0:
            new_tokens = 0

        node = NodeState(
            node_id=node_id,
            timestamp=timestamp,
            total_tokens=total_tokens,
            source_id=source_id,
            planned_reuse_tokens=planned_reuse,
            actual_reuse_tokens=actual_reuse,
            stored_new_tokens=new_tokens,
            last_access=timestamp,
        )
        nodes[node_id] = node

        if source is not None:
            source.children.append(node_id)
            source.last_access = timestamp

        used_capacity += new_tokens
        total_tokens_all += total_tokens
        total_actual_reuse += actual_reuse

        while used_capacity > capacity_tokens:
            sorted_leaves = build_leaf_sorted_dict(nodes)
            if not sorted_leaves:
                break
            
            key, victim_id = sorted_leaves.popitem(index=0)
            victim = nodes.get(victim_id)
            if victim is None:
                break
            
            propagate_eviction(nodes, victim)
            
            freed = victim.stored_new_tokens
            victim.stored_new_tokens = 0
            victim.is_evicted = True
            used_capacity -= freed
            evicted_tokens_total += freed

    actual_reuse_ratio = (total_actual_reuse / total_tokens_all) if total_tokens_all else 0.0
    missing_source_token_ratio = (missing_source_tokens / total_tokens_all) if total_tokens_all else 0.0
    
    return {
        "capacity_tokens": capacity_tokens,
        "total_requests": len(trace_records),
        "total_tokens": total_tokens_all,
        "total_actual_reuse_tokens": total_actual_reuse,
        "actual_reuse_ratio": actual_reuse_ratio,
        "missing_source_requests": missing_source_requests,
        "missing_source_tokens": missing_source_tokens,
        "missing_source_token_ratio": missing_source_token_ratio,
        "peak_used_capacity": None,
        "final_used_capacity": used_capacity,
        "evicted_tokens_total": evicted_tokens_total,
    }


def main() -> None:
    parser = argparse.ArgumentParser(description="在给定KVCache容量下，计算trace的实际前缀复用率。")
    parser.add_argument(
        "--capacity-gb",
        type=float,
        required=True,
        help="KVCache 容量（单位：GB）",
    )
    parser.add_argument(
        "--kv-bytes-per-token",
        type=int,
        default=507904,
        help="每个token对应的KVCache大小（单位：byte，默认507904）",
    )
    parser.add_argument(
        "--xlsx",
        type=str,
        default=None,
        help="trace 文件路径，支持 xlsx 格式或与 xlsx 相同格式的 jsonl 文件",
    )
    parser.add_argument(
        "--jsonl",
        type=str,
        default=None,
        help="trace 文件路径，读取 reuse_analyzer.py 生成的 jsonl 格式文件",
    )
    args = parser.parse_args()

    if args.xlsx is None and args.jsonl is None:
        parser.error("必须指定 --xlsx 或 --jsonl 参数")

    if args.xlsx is not None and args.jsonl is not None:
        parser.error("--xlsx 和 --jsonl 参数不能同时使用")

    if args.capacity_gb < 0:
        raise ValueError("--capacity-gb 必须是非负数。")
    if args.kv_bytes_per_token <= 0:
        raise ValueError("--kv-bytes-per-token 必须是正整数。")

    if args.xlsx:
        input_path = Path(args.xlsx)
        if not input_path.exists():
            raise FileNotFoundError(f"未找到文件: {input_path}")
        if input_path.suffix.lower() in (".xlsx", ".xls"):
            trace = load_trace(input_path)
        else:
            trace = load_trace_jsonl_xlsx_format(input_path)
    else:
        input_path = Path(args.jsonl)
        if not input_path.exists():
            raise FileNotFoundError(f"未找到文件: {input_path}")
        trace = load_trace_jsonl_format(input_path)

    capacity_bytes = int(args.capacity_gb * (1024**3))
    capacity_tokens = capacity_bytes // args.kv_bytes_per_token
    result = simulate(trace, capacity_tokens)

    print(f"输入容量(GB): {args.capacity_gb}")
    print(f"每token KVCache字节数: {args.kv_bytes_per_token}")
    print(f"折算容量(byte): {capacity_bytes}")
    print(f"折算容量(token): {result['capacity_tokens']}")
    print(f"请求数: {result['total_requests']}")
    print(f"总Token数: {result['total_tokens']}")
    print(f"实际复用Token总数: {result['total_actual_reuse_tokens']}")
    print(f"实际复用率: {result['actual_reuse_ratio']:.6f} ({result['actual_reuse_ratio'] * 100:.4f}%)")
    print(
        f"复用来源缺失/乱序请求数: {result['missing_source_requests']} "
        f"(对应Token: {result['missing_source_tokens']}, "
        f"占总Token比例: {result['missing_source_token_ratio']:.6f} "
        f"/ {result['missing_source_token_ratio'] * 100:.4f}%)"
    )
    print(f"最终已用容量(token): {result['final_used_capacity']}")
    print(f"累计淘汰token数: {result['evicted_tokens_total']}")


if __name__ == "__main__":
    main()
