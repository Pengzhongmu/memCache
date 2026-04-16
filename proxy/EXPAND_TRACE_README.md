# expand_trace.py - 请求轨迹扩充工具

将请求轨迹数据按指定倍数 n 扩充，用于模拟更大规模的请求负载。扩充后的请求与原始请求相互独立，仅在同一个副本组内部保持复用关系。

## 依赖

```bash
pip install pandas openpyxl
```

## 使用方法

```bash
python expand_trace.py -i <输入文件> -o <输出文件> -n <扩充倍数>
```

### 参数说明

| 参数 | 说明 |
|------|------|
| `-i` / `--input` | 输入文件路径，支持 JSONL 或 XLSX 格式 |
| `-o` / `--output` | 输出文件路径，支持 JSONL 或 XLSX 格式 |
| `-n` / `--multiply` | 扩充倍数，必须 ≥ 1 |

### 使用示例

```bash
# JSONL → JSONL
python expand_trace.py -i trace.jsonl -o expanded.jsonl -n 3

# XLSX → XLSX
python expand_trace.py -i rawData.xlsx -o expanded.xlsx -n 3

# XLSX → JSONL（格式转换）
python expand_trace.py -i rawData.xlsx -o expanded.jsonl -n 3
```

输入和输出格式可以自由组合，程序根据文件后缀自动选择对应的解析/写入方式。

## 输入格式

### JSONL 格式

每行一条 JSON 记录：

```json
{"id": 1, "timestamp": "2025-03-10T10:30:00.123456", "elapsed_seconds": 0.0, "token_count": 15, "reused_from": "N/A", "reuse_rate": "0.00%", "reused_token_count": 0}
{"id": 2, "timestamp": "2025-03-10T10:30:05.456789", "elapsed_seconds": 5.33, "token_count": 20, "reused_from": "#1", "reuse_rate": "75.00%", "reused_token_count": 15}
```

### XLSX 格式

| 节点 | 经过时间(s) | Token数 | 复用来源 | 复用率(%) | 复用Token数 |
|------|------------|---------|---------|----------|------------|
| #1   | 0          | 3615    | N/A     | 0.00%    | 0          |
| #2   | 14.37      | 3703    | #1      | 97.25%   | 3601       |

## 扩充规则

1. **复制**：将原始请求整体复制 n 份
2. **时间偏移**：第 k 份副本的时间比原始请求晚 k 毫秒
3. **按时间排序**：所有副本混合后按时间排列，重新分配递增 id
4. **复用隔离**：每个副本组内部独立复用，不同副本之间无复用关系

### 扩充示例

原始 2 条请求，n=3，扩充为 6 条：

| 新 id | 副本号 | 原始 id | reused_from |
|-------|--------|---------|-------------|
| 1     | 1      | 1       | N/A         |
| 2     | 2      | 1       | N/A         |
| 3     | 3      | 1       | N/A         |
| 4     | 1      | 2       | #1          |
| 5     | 2      | 2       | #2          |
| 6     | 3      | 2       | #3          |

- 请求 4 复用请求 1（同属副本 1）
- 请求 5 复用请求 2（同属副本 2）
- 请求 6 复用请求 3（同属副本 3）
- 不同副本之间不存在复用关系
