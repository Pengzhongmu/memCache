# Token Reuse Analyzer

一个用于分析 AI Agent 跟踪数据中 Token 复用率的工具。

## 功能特性

- 解析 JSONL 格式的 Agent 跟踪数据
- 将输入文本 Token 化
- 计算最长前缀匹配的复用率
- 统计每条请求的复用来源、复用 Token 数
- 显示经过时间（以第一条数据为基准）

## 输入格式

输入文件为 JSONL 格式，每行一个 JSON 对象：

```json
{"timestamp": "2025-03-10T10:30:00.123456", "input": "Hello, world!", "output": "Hello! How can I help you today?", "session_id": "e6b6d1a9-fe8a-4cae-8dff-ad24a59d4337"}
{"timestamp": "2025-03-10T10:30:05.456789", "input": "Hello, world! How are you?", "output": "I'm doing well!", "session_id": "e6b6d1a9-fe8a-4cae-8dff-ad24a59d4337"}
```

### 必需字段

| 字段 | 说明 |
|------|------|
| `timestamp` | ISO 8601 格式的时间戳 |
| `input` | 输入文本（用于 Token 化和复用分析） |

### 可选字段

| 字段 | 说明 |
|------|------|
| `output` | 输出文本（当前版本不参与分析） |
| `session_id` | 会话 ID（当前版本不参与分析） |

## 安装依赖

```bash
pip install transformers tqdm torch
```

## 使用方法

### 基本用法

```bash
python reuse_analyzer.py -i trace.jsonl
```

### 指定输出文件

```bash
python reuse_analyzer.py -i trace.jsonl -o results.jsonl
```

### 指定 Tokenizer

```bash
python reuse_analyzer.py -i trace.jsonl --tokenizer meta-llama/Llama-3.1-8B
```

### 完整参数

| 参数 | 简写 | 必需 | 默认值 | 说明 |
|------|------|------|--------|------|
| `--input` | `-i` | 是 | - | 输入 JSONL 文件路径 |
| `--output` | `-o` | 否 | - | 输出 JSONL 文件路径 |
| `--tokenizer` | - | 否 | `meta-llama/Llama-3.1-8B` | HuggingFace Tokenizer 名称 |

## 输出格式

### 控制台输出

```
========================================================================================================================
编号   时间                              经过时间(s)     Token数     复用来源     复用率(%)   复用Token数  
========================================================================================================================
#1     2025-03-10T10:30:00.123456       0.00           15          N/A         0.00%      0          
#2     2025-03-10T10:30:05.456789       5.33           20          #1          75.00%     15         
#3     2025-03-10T10:30:12.789012       12.67          25          #2          60.00%     15         
========================================================================================================================

Overall Statistics:
  Total requests: 3
  Total tokens: 60
  Total reused tokens: 30
  Overall reuse rate: 50.00%
```

### 输出字段说明

| 字段 | 说明 |
|------|------|
| 编号 | 请求序号，格式为 `#0`, `#1`, `#2` ... |
| 时间 | 原始 timestamp |
| 经过时间(s) | 从第一条数据开始经过的秒数 |
| Token数 | 输入文本的 Token 数量 |
| 复用来源 | 复用的是前面哪条请求（如 `#5` 或 `N/A`） |
| 复用率(%) | 匹配 Token 数 / 当前请求总 Token 数 |
| 复用Token数 | 匹配的 Token 数量 |

### JSONL 输出文件

使用 `-o` 参数时，结果会保存为 JSONL 格式：

```json
{"id": 1, "timestamp": "2025-03-10T10:30:00.123456", "elapsed_seconds": 0.0, "token_count": 15, "reused_from": "N/A", "reuse_rate": "0.00%", "reused_token_count": 0}
{"id": 2, "timestamp": "2025-03-10T10:30:05.456789", "elapsed_seconds": 5.33, "token_count": 20, "reused_from": "#1", "reuse_rate": "75.00%", "reused_token_count": 15}
```

## 复用率计算原理

### 前缀匹配

对于每条请求，系统会与之前所有请求的输入 Token 进行最长前缀匹配：

```
请求 #0: [Hello, world, !]              → 无匹配，复用率 0%
请求 #1: [Hello, world, !, How, are]    → 与 #0 前缀匹配 3 个 Token，复用率 60%
请求 #2: [Hello, world, !, How, are, you, ?] → 与 #1 前缀匹配 5 个 Token，复用率 71.4%
```

### 复用率公式

```
复用率 = 匹配的 Token 数 / 当前请求的 Token 总数
```

## 应用场景

- **缓存性能分析**：评估 KV Cache 的潜在命中率
- **Agent 行为分析**：了解 Agent 的上下文重用模式
- **系统优化**：为缓存策略设计提供数据支持

## 注意事项

1. 首次运行会自动下载 Tokenizer 模型，需要网络连接
2. 大文件处理时会显示进度条
3. 时间戳解析支持 ISO 8601 格式
4. 如果时间戳格式无效，经过时间将显示为 0.00

## 许可证

Apache-2.0
