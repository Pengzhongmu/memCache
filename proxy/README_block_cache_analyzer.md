# Block KVCache 容量模拟分析工具

`block_cache_analyzer.py` 用于模拟在给定 KVCache 容量限制下，block 粒度的缓存复用情况。

## 核心概念

### Block 粒度缓存

KVCache 以 block 为单位存储，每个 block 包含固定数量的 token（默认 128）。

### 累积 Hash 机制

每个 block 的 hash 包含从开头到当前 block 的所有 token，确保复用的正确性：

```
请求 tokens: [t1, t2, t3, t4, t5, t6] (block_size = 2)

Block 0: tokens [t1, t2]     -> hash = hash([t1, t2])
Block 1: tokens [t3, t4]     -> hash = hash([t1, t2, t3, t4])
Block 2: tokens [t5, t6]     -> hash = hash([t1, t2, t3, t4, t5, t6])
```

这样，"今天" 和 "明天" 的第二个 block hash 不同：
- "今天" block 1: hash("今天")
- "明天" block 1: hash("明天")

从而避免了错误的复用。

### LRU 淘汰策略

当缓存容量不足时，淘汰最久未使用的 block。

## 安装依赖

```bash
pip install tqdm transformers
```

## 使用方法

```bash
# 基本用法（output-mode=0，忽略 output）
python block_cache_analyzer.py -i trace.jsonl --capacity-gb 10

# 指定 block 大小和每 token 字节数
python block_cache_analyzer.py -i trace.jsonl --capacity-gb 10 --block-size 64 --kv-bytes-per-token 507904

# 只分析 [system]: 开头的请求
python block_cache_analyzer.py -i trace.jsonl --capacity-gb 10 --system-only

# 输出结果到文件
python block_cache_analyzer.py -i trace.jsonl --capacity-gb 10 -o results.jsonl

# output-mode=1：存储 jsonl 里的 output
python block_cache_analyzer.py -i trace.jsonl --capacity-gb 10 --output-mode 1

# output-mode=2：存储不可复用的占位 block
python block_cache_analyzer.py -i trace.jsonl --capacity-gb 10 --output-mode 2 --max-output-token 1024
```

## 参数说明

| 参数 | 说明 | 默认值 | 必填 |
|------|------|--------|------|
| `-i, --input` | 输入 JSONL 文件路径 | - | 是 |
| `-o, --output` | 输出结果 JSONL 文件路径 | None | 否 |
| `--tokenizer` | HuggingFace tokenizer 模型名称 | `meta-llama/Llama-3.1-8B` | 否 |
| `--system-only` | 只分析 `[system]:` 开头的请求 | False | 否 |
| `--capacity-gb` | KVCache 容量（GB） | - | 是 |
| `--kv-bytes-per-token` | 每个 token 的 KVCache 字节数 | 507904 | 否 |
| `--block-size` | Block 大小（token 数） | 128 | 否 |
| `--output-mode` | Output 处理模式（见下方说明） | 0 | 否 |
| `--max-output-token` | 最大 output token 数（output-mode=2 时使用） | 0 | 否 |

## Output Mode 说明

| 模式 | 说明 |
|------|------|
| 0 | 忽略 output，只存储 input 的 KVCache（默认） |
| 1 | 存储 jsonl 里的 output：input 存完后，主动淘汰可复用 blocks 为 output 腾空间，然后存储 output blocks（可复用） |
| 2 | 存储不可复用的占位 blocks：input 存完后，存储 `--max-output-token` 数量的占位 blocks，这些 blocks 不能被复用，只能等待被淘汰 |

## 输出示例

### Output Mode 0（默认）

```
================================================================================================================================--------------------------------------------------------------------
编号     时间                 经过时间(s)   Token数     总Block     复用Block   新Block     复用Token   复用率     淘汰Block  
================================================================================================================================--------------------------------------------------------------------
#1      1764900079870        0.00          256         2           0           2           0           0.00%      0
#2      1764900085123        5.15          384         3           2           1           256         66.67%     0
#3      1764900090456        10.26         512         4           1           3           128         25.00%     1
================================================================================================================================--------------------------------------------------------------------

Overall Statistics:
  Total requests: 3
  Total tokens: 1152
  Total reused tokens: 384
  Overall reuse rate: 33.33%
  Average request reuse rate: 30.56%
  Total blocks: 9
  Total reused blocks: 3
  Total new blocks: 6
  Total evicted blocks: 1
  Final cached blocks: 5
    - Reusable blocks: 5
    - Non-reusable blocks: 0
```

### Output Mode 1/2

```
============================================================================================================================================================================
编号     时间                 经过时间(s)   Token数     总Block     复用Block   复用Token   复用率     淘汰Block   输出Block   输出淘汰  
============================================================================================================================================================================
#1      1764900079870        0.00          256         2           0           0           0.00%      0           4           2
#2      1764900085123        5.15          384         3           2           256         66.67%     0           4           1
#3      1764900090456        10.26         512         4           1           128         25.00%     1           4           0
============================================================================================================================================================================

Overall Statistics:
  Total requests: 3
  Total tokens: 1152
  Total reused tokens: 384
  Overall reuse rate: 33.33%
  Average request reuse rate: 30.56%
  Total blocks: 9
  Total reused blocks: 3
  Total new blocks: 6
  Total evicted blocks: 1
  Total output blocks: 12
  Total output evicted blocks: 3
  Final cached blocks: 8
    - Reusable blocks: 6
    - Non-reusable blocks: 2
```

## 输出字段说明

### Output Mode 0

| 字段 | 说明 |
|------|------|
| 编号 | 请求序号 |
| 时间 | 请求时间戳 |
| 经过时间(s) | 相对于第一个请求的经过时间 |
| Token数 | 当前请求的 Token 总数 |
| 总Block | 当前请求的 Block 总数 |
| 复用Block | 复用的 Block 数量 |
| 新Block | 新存储的 Block 数量 |
| 复用Token | 复用的 Token 数量 |
| 复用率 | 复用 Token 占当前请求 Token 的比例 |
| 淘汰Block | 本次请求导致的 Block 淘汰数量 |

### Output Mode 1/2

| 字段 | 说明 |
|------|------|
| 编号 | 请求序号 |
| 时间 | 请求时间戳 |
| 经过时间(s) | 相对于第一个请求的经过时间 |
| Token数 | 当前请求的 Token 总数 |
| 总Block | 当前请求的 Block 总数 |
| 复用Block | 复用的 Block 数量 |
| 复用Token | 复用的 Token 数量 |
| 复用率 | 复用 Token 占当前请求 Token 的比例 |
| 淘汰Block | Input 导致的 Block 淘汰数量 |
| 输出Block | Output Block 数量 |
| 输出淘汰 | Output 导致的 Block 淘汰数量 |

## 支持的时间戳格式

| 格式 | 示例 | 说明 |
|------|------|------|
| ISO 格式 | `2024-01-01T12:00:00` | ISO 8601 标准格式 |
| 毫秒级时间戳 | `1776150709995` | 13 位 Unix 时间戳（毫秒） |
| 秒级时间戳 | `1776150709` | 10 位 Unix 时间戳（秒） |

## 输入文件格式

输入文件为 JSONL 格式，每行一个 JSON 对象：

```json
{"timestamp": 1764900079870, "input": "Hello, world!", "output": "...", "session_id": "..."}
{"timestamp": 1764900085123, "input": "[system]: You are a helpful assistant. [user]: Hello!", "output": "...", "session_id": "..."}
```

### 必需字段

| 字段 | 类型 | 说明 |
|------|------|------|
| `timestamp` | integer/string | 请求时间戳 |
| `input` | string | 输入文本 |
