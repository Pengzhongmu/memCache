from __future__ import annotations

import argparse
import math
import re
from dataclasses import dataclass, field
from pathlib import Path
from typing import Dict, List, Optional

import pandas as pd


@dataclass
class NodeState:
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

    # 按用户描述使用固定列顺序，避免中文列名编码问题影响读取。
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

    # 按时间排序；同一时间按请求编号稳定排序。
    records.sort(key=lambda x: (x["timestamp"], x["node_id"]))
    return records


def propagate_eviction(nodes: Dict[int, NodeState], victim: NodeState) -> None:
    """
    当节点被淘汰时，递归地更新所有依赖它的子节点的 actual_reuse_tokens。
    这确保未来的节点无法复用已失效的缓存数据。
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


def pick_oldest_leaf(nodes: Dict[int, NodeState]) -> Optional[NodeState]:
    def is_dynamic_leaf(node: NodeState) -> bool:
        if node.stored_new_tokens <= 0:
            return False
        # 没有子节点且自身仍占容量 -> 直接是候选叶子。
        if not node.children:
            return True
        # 有子节点时，只有当所有子节点都已不占容量，才算当前叶子。
        for child_id in node.children:
            child = nodes.get(child_id)
            if child is not None and child.stored_new_tokens > 0:
                return False
        return True

    leaf_candidates = [n for n in nodes.values() if is_dynamic_leaf(n)]
    if not leaf_candidates:
        return None
    # LRU：last_access 最早优先淘汰
    leaf_candidates.sort(key=lambda n: (n.last_access, n.timestamp, n.node_id))
    return leaf_candidates[0]


def find_available_ancestor(nodes: Dict[int, NodeState], source_id: Optional[int]) -> tuple[Optional[NodeState], int]:
    """
    查找可用的祖先节点用于传递性复用。
    返回 (可用祖先节点, 传递性复用的最大token数)。
    
    例如：
    节点 #1: 存储 100 tokens
       └── 节点 #2: 从 #1 复用 50 tokens (已淘汰)
             └── 节点 #3: 想从 #2 复用 60 tokens
    
    节点 #3 追溯到节点 #1，但最大只能复用 50 tokens（节点 #2 从 #1 复用的数量）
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


def simulate(trace_records: List[dict], capacity_tokens: int) -> dict:
    if capacity_tokens < 0:
        raise ValueError("capacity_tokens 必须是非负整数。")

    nodes: Dict[int, NodeState] = {}
    used_capacity = 0
    total_tokens_all = 0
    total_actual_reuse = 0
    evicted_tokens_total = 0
    missing_source_requests = 0
    missing_source_tokens = 0

    for req in trace_records:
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
            victim = pick_oldest_leaf(nodes)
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
        "peak_used_capacity": None,  # 可按需扩展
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
        "--excel",
        type=str,
        default="rawData.xlsx",
        help="trace excel 文件路径（默认：rawData.xlsx）",
    )
    args = parser.parse_args()

    excel_path = Path(args.excel)
    if not excel_path.exists():
        raise FileNotFoundError(f"未找到文件: {excel_path}")
    if args.capacity_gb < 0:
        raise ValueError("--capacity-gb 必须是非负数。")
    if args.kv_bytes_per_token <= 0:
        raise ValueError("--kv-bytes-per-token 必须是正整数。")

    trace = load_trace(excel_path)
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
