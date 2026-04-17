"""
KVCache 容量模拟器

本模块模拟在给定 KVCache 容量限制下，请求轨迹的实际前缀复用率。

核心概念：
1. 前缀复用：当一个请求的输入与之前某个请求的输入有共同前缀时，
   可以复用该前缀的 KVCache，避免重复计算。

2. 缓存淘汰：当缓存容量不足时，需要淘汰一些节点的缓存数据。
   本实现采用 LRU（最近最少使用）策略，优先淘汰最久未访问的叶子节点。

3. 传递性复用：当中间节点被淘汰后，新请求可以追溯到上层可用节点进行复用，
   但复用量受限于链路上各节点的最小复用 token 数。

数据结构：
- 节点状态（NodeState）：记录每个请求的缓存状态
- 复用链：形成树形结构，记录节点之间的复用关系

工作流程：
1. 从 Excel 文件加载请求轨迹数据
2. 按时间顺序处理每个请求
3. 计算每个请求的实际复用量和存储量
4. 当容量不足时触发淘汰
5. 统计最终的复用率等指标
"""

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
    """
    节点状态类，记录每个请求在缓存中的状态信息。
    
    属性说明：
    - node_id: 节点唯一标识符（请求编号）
    - timestamp: 请求的时间戳
    - total_tokens: 请求的总 token 数
    - source_id: 复用来源节点 ID（None 表示无复用来源）
    - planned_reuse_tokens: 计划复用的 token 数（来自轨迹数据）
    - actual_reuse_tokens: 实际复用的 token 数（考虑缓存淘汰后）
    - stored_new_tokens: 该节点新存储的 token 数（需要占用缓存空间）
    - children: 子节点 ID 列表（哪些节点从这个节点复用）
    - last_access: 最后访问时间（用于 LRU 淘汰）
    - is_evicted: 是否已被淘汰
    
    关键概念：
    - actual_reuse_tokens: 从祖先节点复用的 token 数，这些 token 存储在祖先节点中
    - stored_new_tokens: 本节点新存储的 token 数，占用缓存空间
    - available_tokens: 本节点可被其他节点复用的 token 总数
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
        """
        计算本节点可被其他节点复用的 token 总数。
        
        计算方式：actual_reuse_tokens + stored_new_tokens
        
        解释：
        - actual_reuse_tokens: 从祖先复用的部分，存储在祖先节点中
        - stored_new_tokens: 本节点新存储的部分，存储在本节点中
        - 两者相加就是本节点"拥有"的全部 token，可供后代节点复用
        
        特殊情况：
        - 如果节点已被淘汰（is_evicted=True），返回 0
        """
        if self.is_evicted:
            return 0
        return self.actual_reuse_tokens + self.stored_new_tokens


def parse_request_id(value: object) -> Optional[int]:
    """
    从各种格式的值中解析请求 ID。
    
    支持的格式：
    - 整数
    - 浮点数
    - 字符串（如 "#1", "节点1", "1" 等）
    - None 或 NaN（返回 None）
    
    参数：
        value: 原始值
    
    返回：
        解析出的整数 ID，或 None
    """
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
    """
    将各种格式的值转换为整数。
    
    处理逻辑：
    - None → 0
    - NaN → 0
    - 其他 → 四舍五入后转整数
    
    参数：
        value: 原始值
    
    返回：
        转换后的整数
    """
    if value is None:
        return 0
    if isinstance(value, float) and math.isnan(value):
        return 0
    return int(round(float(value)))


def load_trace(excel_path: Path) -> List[dict]:
    """
    从 Excel 文件加载请求轨迹数据。
    
    Excel 文件格式要求（按列顺序）：
    - 第 0 列：节点 ID（如 "#1", "节点1" 等）
    - 第 1 列：经过时间（秒）
    - 第 2 列：Token 数
    - 第 3 列：复用来源（如 "#1" 或 "N/A"）
    - 第 4 列：复用率（未使用）
    - 第 5 列：复用 Token 数
    
    参数：
        excel_path: Excel 文件路径
    
    返回：
        请求记录列表，每条记录包含：
        - node_id: 节点 ID
        - timestamp: 时间戳
        - tokens: token 数
        - source_id: 复用来源 ID
        - planned_reuse_tokens: 计划复用的 token 数
    """
    df = pd.read_excel(excel_path)
    if df.shape[1] < 6:
        raise ValueError("rawData.xlsx 至少需要 6 列：节点、经过时间、Token数、复用来源、复用率、复用Token数。")

    # 使用固定列索引，避免中文列名编码问题
    col_node = df.columns[0]        # 节点 ID
    col_time = df.columns[1]        # 经过时间
    col_tokens = df.columns[2]      # Token 数
    col_source = df.columns[3]      # 复用来源
    col_reuse_tokens = df.columns[5]  # 复用 Token 数

    records: List[dict] = []
    for _, row in df.iterrows():
        # 解析节点 ID
        node_id = parse_request_id(row[col_node])
        if node_id is None:
            continue

        # 解析其他字段
        t = float(row[col_time])
        token_num = to_int(row[col_tokens])
        source_id = parse_request_id(row[col_source])
        planned_reuse = to_int(row[col_reuse_tokens])
        
        # 确保 planned_reuse 不超过 token_num 且非负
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

    # 按时间排序；同一时间按节点 ID 排序，保证处理顺序稳定
    records.sort(key=lambda x: (x["timestamp"], x["node_id"]))
    return records


def load_trace_jsonl(jsonl_path: Path) -> List[dict]:
    """
    从 JSONL 文件加载请求轨迹数据。
    
    JSONL 格式每行一条 JSON 记录，支持以下字段：
    - id: 节点 ID（整数）
    - elapsed_seconds: 经过时间（秒）
    - token_count: Token 数
    - reused_from: 复用来源（如 "#1" 或 "N/A"）
    - reused_token_count: 复用 Token 数
    
    参数：
        jsonl_path: JSONL 文件路径
    
    返回：
        请求记录列表（格式与 load_trace 一致）
    """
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


def propagate_eviction(nodes: Dict[int, NodeState], victim: NodeState) -> None:
    """
    传播淘汰影响：当节点被淘汰时，递归更新所有后代节点的复用能力。
    
    为什么需要这个函数？
    当一个节点被淘汰后，它的后代节点可能仍然记录着从这个节点复用的 token 数
    （actual_reuse_tokens）。但实际上这些 token 已经不可用了。
    这个函数会递归地减少后代节点的 actual_reuse_tokens，确保：
    1. 后代节点的 available_tokens 正确反映实际可复用量
    2. 未来节点无法复用已失效的缓存数据
    
    示例：
    节点 #1: 存储 100 tokens
       └── 节点 #2: 从 #1 复用 50 tokens，存储 30 tokens
             └── 节点 #3: 从 #2 复用 60 tokens
    
    当节点 #1 被淘汰时：
    - 节点 #2 的 actual_reuse_tokens 从 50 变为 0
    - 节点 #2 的 available_tokens 从 80 变为 30
    - 节点 #3 的 actual_reuse_tokens 从 60 变为 30（受限于 #2 的新可用量）
    
    参数：
        nodes: 所有节点的字典
        victim: 被淘汰的节点
    """
    
    def update_descendants(node: NodeState, parent_available_decrease: int):
        """
        递归更新后代节点的 actual_reuse_tokens。
        
        参数：
            node: 当前要更新的节点
            parent_available_decrease: 父节点可用量的减少值
        """
        # 如果减少量为 0 或负数，无需更新
        if parent_available_decrease <= 0:
            return
        
        # 计算新的 actual_reuse_tokens
        old_actual_reuse = node.actual_reuse_tokens
        new_actual_reuse = max(0, node.actual_reuse_tokens - parent_available_decrease)
        reuse_decrease = old_actual_reuse - new_actual_reuse
        
        # 更新节点的 actual_reuse_tokens
        if reuse_decrease > 0:
            node.actual_reuse_tokens = new_actual_reuse
        
        # 计算本节点可用量的减少值，用于传递给后代
        old_available = old_actual_reuse + node.stored_new_tokens
        new_available = new_actual_reuse + node.stored_new_tokens
        available_decrease = old_available - new_available
        
        # 递归更新所有后代节点
        for child_id in node.children:
            child = nodes.get(child_id)
            if child is not None:
                update_descendants(child, available_decrease)
    
    # 从被淘汰节点的直接子节点开始传播
    # 传递的减少量是被淘汰节点的 stored_new_tokens
    # （因为 actual_reuse_tokens 存储在祖先节点中，不在本节点中）
    for child_id in victim.children:
        child = nodes.get(child_id)
        if child is not None:
            update_descendants(child, victim.stored_new_tokens)


def pick_oldest_leaf(nodes: Dict[int, NodeState]) -> Optional[NodeState]:
    """
    选择最老的叶子节点进行淘汰。
    
    淘汰策略：LRU（最近最少使用）
    - 优先淘汰 last_access 最早的节点
    - 相同时间按 timestamp 排序
    - 相同时间戳按 node_id 排序
    
    叶子节点定义（动态）：
    - 节点有存储容量（stored_new_tokens > 0）
    - 且满足以下条件之一：
      a) 没有子节点
      b) 所有子节点都没有存储容量（stored_new_tokens <= 0）
    
    为什么只淘汰叶子节点？
    - 保证缓存一致性：淘汰中间节点会导致子节点失去复用来源
    - 子节点没有存储容量意味着它们已经不依赖父节点的缓存
    
    参数：
        nodes: 所有节点的字典
    
    返回：
        被选中的叶子节点，或 None（如果没有可淘汰的节点）
    """
    def is_dynamic_leaf(node: NodeState) -> bool:
        """
        判断节点是否为动态叶子节点。
        
        动态叶子节点定义：
        1. 有存储容量（stored_new_tokens > 0）
        2. 没有子节点，或所有子节点都没有存储容量
        """
        # 没有存储容量，不是候选
        if node.stored_new_tokens <= 0:
            return False
        
        # 没有子节点且自身有存储容量 -> 是叶子
        if not node.children:
            return True
        
        # 有子节点时，只有当所有子节点都没有存储容量，才算叶子
        for child_id in node.children:
            child = nodes.get(child_id)
            if child is not None and child.stored_new_tokens > 0:
                return False
        return True

    # 筛选所有叶子节点
    leaf_candidates = [n for n in nodes.values() if is_dynamic_leaf(n)]
    if not leaf_candidates:
        return None
    
    # LRU 排序：last_access 最早优先淘汰
    leaf_candidates.sort(key=lambda n: (n.last_access, n.timestamp, n.node_id))
    return leaf_candidates[0]


def find_available_ancestor(nodes: Dict[int, NodeState], source_id: Optional[int]) -> tuple[Optional[NodeState], int]:
    """
    查找可用的祖先节点用于传递性复用。
    
    传递性复用说明：
    当直接复用源被淘汰后，可以追溯到更上层的可用节点进行复用。
    但复用量受限于链路上各节点的最小复用 token 数。
    
    示例 1（单层淘汰）：
    节点 #1: 存储 100 tokens (未淘汰)
       └── 节点 #2: 从 #1 复用 50 tokens (已淘汰)
             └── 节点 #3: 想从 #2 复用 60 tokens
    
    结果：节点 #3 追溯到节点 #1，但最大只能复用 50 tokens
    （受限于节点 #2 从节点 #1 复用的数量）
    
    示例 2（多层淘汰）：
    节点 #1: 存储 100 tokens (未淘汰)
       └── 节点 #2: 从 #1 复用 80 tokens (已淘汰)
             └── 节点 #3: 从 #2 复用 60 tokens (已淘汰)
                   └── 节点 #4: 想从 #3 复用 70 tokens
    
    结果：节点 #4 追溯到节点 #1，最大只能复用 min(80, 60) = 60 tokens
    （受限于链路上的最小复用数）
    
    示例 3（全部淘汰）：
    节点 #1: 存储 100 tokens (已淘汰)
       └── 节点 #2: 从 #1 复用 50 tokens (已淘汰)
             └── 节点 #3: 想从 #2 复用 60 tokens
    
    结果：节点 #3 无法复用任何 tokens，返回 (None, 0)
    
    参数：
        nodes: 所有节点的字典
        source_id: 初始复用来源 ID
    
    返回：
        (可用祖先节点, 最大可复用 token 数)
        如果没有可用祖先，返回 (None, 0)
    """
    if source_id is None:
        return None, 0
    
    # 记录链路上各节点的复用 token 数（作为传递限制）
    chain_reuse_limits = []
    current_id = source_id
    
    while current_id is not None:
        node = nodes.get(current_id)
        if node is None:
            # 节点不存在，无法复用
            return None, 0
        
        if not node.is_evicted:
            # 找到可用节点，返回该节点和链路上的最小复用限制
            # 如果 chain_reuse_limits 为空，说明直接复用源可用，返回其全部可用量
            return node, min(chain_reuse_limits) if chain_reuse_limits else node.available_tokens
        
        # 节点已淘汰，记录其复用 token 数作为传递限制
        chain_reuse_limits.append(node.actual_reuse_tokens)
        # 继续向上追溯
        current_id = node.source_id
    
    # 所有祖先都被淘汰，无法复用
    return None, 0


def simulate(trace_records: List[dict], capacity_tokens: int) -> dict:
    """
    模拟在给定缓存容量下的请求处理过程，计算实际复用率。
    
    核心算法流程：
    1. 按时间顺序处理每个请求
    2. 对于每个请求：
       a. 查找可用的复用来源（支持传递性复用）
       b. 计算实际复用量和需要存储的 token 数
       c. 创建节点并更新缓存状态
       d. 如果容量超限，执行淘汰
    3. 统计最终结果
    
    参数：
        trace_records: 请求轨迹记录列表
        capacity_tokens: 缓存容量（token 数）
    
    返回：
        包含各种统计指标的字典
    """
    if capacity_tokens < 0:
        raise ValueError("capacity_tokens 必须是非负整数。")

    # ========== 状态变量 ==========
    nodes: Dict[int, NodeState] = {}  # 所有节点的字典
    used_capacity = 0                  # 当前已用缓存容量
    total_tokens_all = 0               # 所有请求的总 token 数
    total_actual_reuse = 0             # 累计实际复用的 token 数
    evicted_tokens_total = 0           # 累计淘汰的 token 数
    missing_source_requests = 0        # 复用来源缺失的请求数
    missing_source_tokens = 0          # 复用来源缺失的请求对应的 token 数

    # ========== 处理每个请求 ==========
    for req in trace_records:
        node_id = req["node_id"]
        timestamp = req["timestamp"]
        total_tokens = req["tokens"]
        source_id = req["source_id"]
        planned_reuse = req["planned_reuse_tokens"]

        # ----- 步骤 1: 查找可用的复用来源 -----
        # 支持传递性复用：如果直接来源被淘汰，追溯到上层可用节点
        source, max_reuse_tokens = find_available_ancestor(nodes, source_id)
        
        # 统计复用来源缺失的情况
        if source_id is not None and source is None:
            missing_source_requests += 1
            missing_source_tokens += total_tokens
        
        # ----- 步骤 2: 计算实际复用量 -----
        # 实际可复用量 = min(源节点可用量, 传递性限制)
        source_available = min(source.available_tokens, max_reuse_tokens) if source is not None else 0
        # 实际复用量 = min(计划复用量, 实际可复用量)
        actual_reuse = min(planned_reuse, source_available)
        # 需要新存储的 token 数
        new_tokens = total_tokens - actual_reuse
        if new_tokens < 0:
            new_tokens = 0

        # ----- 步骤 3: 创建节点 -----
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

        # ----- 步骤 4: 更新复用来源节点的状态 -----
        if source is not None:
            # 将当前节点添加为源节点的子节点
            source.children.append(node_id)
            # 更新源节点的最后访问时间（用于 LRU 淘汰）
            source.last_access = timestamp

        # ----- 步骤 5: 更新统计信息 -----
        used_capacity += new_tokens
        total_tokens_all += total_tokens
        total_actual_reuse += actual_reuse

        # ----- 步骤 6: 缓存淘汰（如果需要）-----
        while used_capacity > capacity_tokens:
            # 选择最老的叶子节点进行淘汰
            victim = pick_oldest_leaf(nodes)
            if victim is None:
                break
            
            # 传播淘汰影响到后代节点
            propagate_eviction(nodes, victim)
            
            # 执行淘汰
            freed = victim.stored_new_tokens
            victim.stored_new_tokens = 0
            victim.is_evicted = True
            used_capacity -= freed
            evicted_tokens_total += freed

    # ========== 计算最终统计指标 ==========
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
    """
    主函数：解析命令行参数，执行模拟，输出结果。
    
    命令行参数：
    --capacity-gb: KVCache 容量（GB），必需
    --kv-bytes-per-token: 每个 token 对应的 KVCache 大小（字节），默认 507904
    --excel: Excel 文件路径，默认 rawData.xlsx
    """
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
        help="trace 文件路径，支持 xlsx/jsonl 格式（默认：rawData.xlsx）",
    )
    args = parser.parse_args()

    # ========== 参数验证 ==========
    input_path = Path(args.excel)
    if not input_path.exists():
        raise FileNotFoundError(f"未找到文件: {input_path}")
    if args.capacity_gb < 0:
        raise ValueError("--capacity-gb 必须是非负数。")
    if args.kv_bytes_per_token <= 0:
        raise ValueError("--kv-bytes-per-token 必须是正整数。")

    # ========== 执行模拟 ==========
    # 加载轨迹数据
    if input_path.suffix.lower() in (".xlsx", ".xls"):
        trace = load_trace(input_path)
    else:
        trace = load_trace_jsonl(input_path)
    # 转换容量单位：GB → 字节 → token 数
    capacity_bytes = int(args.capacity_gb * (1024**3))
    capacity_tokens = capacity_bytes // args.kv_bytes_per_token
    # 运行模拟
    result = simulate(trace, capacity_tokens)

    # ========== 输出结果 ==========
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
