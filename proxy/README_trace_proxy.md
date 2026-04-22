# Trace Proxy Server

一个轻量级的请求转发代理服务器，支持追踪和记录 LLM 推理请求的输入输出。

## 功能特性

- 透明转发 OpenAI 兼容的 API 请求
- 支持流式 (streaming) 和非流式响应
- 追踪记录 `/v1/completions` 和 `/v1/chat/completions` 的输入输出
- 流式写入追踪记录，避免内存溢出
- 支持动态开启/关闭追踪
- 可配置请求超时时间
- 完整的日志记录，便于排查问题
- 每个请求分配唯一 session_id，便于关联追踪

## 安装依赖

```bash
pip install fastapi httpx uvicorn
```

可选（提升性能）：
```bash
pip install uvloop
```

## 启动方式

```bash
python trace_proxy.py --host 0.0.0.0 --port 9000 --target-host 127.0.0.1 --target-port 8001
```

### 参数说明

| 参数 | 说明 | 默认值 | 必填 |
|------|------|--------|------|
| `--host` | 代理服务器监听地址 | `0.0.0.0` | 否 |
| `--port` | 代理服务器监听端口 | `8000` | 否 |
| `--target-host` | 目标服务器地址 | - | 是 |
| `--target-port` | 目标服务器端口 | - | 是 |
| `--timeout` | 请求超时时间（秒） | `300` | 否 |

## API 端点

### 转发端点

| 端点 | 方法 | 说明 |
|------|------|------|
| `/v1/completions` | POST | 转发文本补全请求（记录追踪） |
| `/v1/chat/completions` | POST | 转发聊天补全请求（记录追踪） |
| `/v1/models` | GET/POST | 转发模型列表请求 |
| `/*` | ALL | 通用转发（其他路径） |

### 控制端点

| 端点 | 方法 | 说明 |
|------|------|------|
| `/tracebegin` | POST | 开始追踪记录 |
| `/traceend` | POST | 停止追踪记录 |

## 使用示例

### 1. 启动代理服务器

```bash
# 假设目标 LLM 服务运行在 127.0.0.1:8001
python trace_proxy.py --host 0.0.0.0 --port 9000 --target-host 127.0.0.1 --target-port 8001
```

### 2. 开始追踪

```bash
curl -X POST http://localhost:9000/tracebegin
```

响应：
```json
{"status": "tracing started", "file": "trace_records_20250310_103000.jsonl"}
```

### 3. 发送请求

```bash
# 文本补全
curl -X POST http://localhost:9000/v1/completions \
  -H "Content-Type: application/json" \
  -d '{"model": "gpt-3.5-turbo", "prompt": "Hello, world!", "max_tokens": 50}'

# 聊天补全
curl -X POST http://localhost:9000/v1/chat/completions \
  -H "Content-Type: application/json" \
  -d '{"model": "gpt-3.5-turbo", "messages": [{"role": "user", "content": "Hello!"}], "max_tokens": 50}'
```

### 4. 停止追踪

```bash
curl -X POST http://localhost:9000/traceend
```

响应：
```json
{"status": "tracing stopped", "file": "trace_records_20250310_103000.jsonl"}
```

### 5. 查看追踪记录

```bash
cat trace_records_20250310_103000.jsonl
```

## 追踪记录格式

文件格式：JSONL（每行一个 JSON 对象）

```json
{"timestamp": 1764900079870, "input": "Hello, world!", "output": "Hello! How can I help you today?", "session_id": "e6b6d1a9-fe8a-4cae-8dff-ad24a59d4337"}
{"timestamp": 1764900085123, "input": "[user]: Hello!", "output": "Hi there! What can I do for you?", "session_id": "f7c7e2b0-ge9b-5dbf-9egg-be35b60e5448"}
```

### 字段说明

| 字段 | 类型 | 说明 |
|------|------|------|
| `timestamp` | integer | 毫秒级时间戳 |
| `input` | string | 输入文本（从请求中提取） |
| `output` | string | 输出文本（从响应中提取） |
| `session_id` | string | 请求唯一标识符（UUID 格式） |

### 输入提取规则

- `/v1/completions`：提取 `prompt` 字段
- `/v1/chat/completions`：提取 `messages` 并格式化为 `[role]: content | [role]: content`

### 输出提取规则

- 非流式：提取 `choices[0].text` 或 `choices[0].message.content`
- 流式：拼接所有 `choices[0].delta.content`

## 注意事项

1. 只有 `/v1/completions` 和 `/v1/chat/completions` 的请求会被追踪记录
2. 追踪记录采用流式写入，每个请求完成后立即写入文件，不会占用大量内存
3. 支持同时追踪多个请求（并发安全）
4. 如果服务异常终止，已写入的追踪记录不会丢失
5. 每个请求都会分配唯一的 `session_id`，可在日志和追踪记录中关联

## 日志说明

服务运行时会输出详细日志，格式如下：

```
2025-03-10 10:30:00,123 - INFO - Proxy started, forwarding to 127.0.0.1:8001, timeout=300.0s
2025-03-10 10:30:05,456 - INFO - [e6b6d1a9-fe8a-4cae-8dff-ad24a59d4337] Forwarding request to /v1/chat/completions
2025-03-10 10:30:10,789 - INFO - [e6b6d1a9-fe8a-4cae-8dff-ad24a59d4337] Trace recorded
2025-03-10 10:30:10,790 - INFO - [e6b6d1a9-fe8a-4cae-8dff-ad24a59d4337] Request completed with status 200
```

日志中的 `session_id` 与追踪记录中的 `session_id` 对应，便于排查问题。

## Token 复用分析工具

`reuse_analyzer.py` 用于分析追踪记录中的 Token 复用情况，帮助评估前缀缓存的效果。

### 安装依赖

```bash
pip install tqdm transformers
```

### 使用方法

```bash
python reuse_analyzer.py -i trace_records_20250310_103000.jsonl
```

### 参数说明

| 参数 | 说明 | 默认值 | 必填 |
|------|------|--------|------|
| `-i, --input` | 输入 JSONL 文件路径 | - | 是 |
| `-o, --output` | 输出结果 JSONL 文件路径 | None | 否 |
| `--tokenizer` | HuggingFace tokenizer 模型名称 | `meta-llama/Llama-3.1-8B` | 否 |
| `--system-only` | 只分析输入以 `[system]:` 开头的请求（排除 `[user]:` 请求） | False | 否 |
| `--block-mode` | 启用按 block 复用分析模式，每个 block 必须完全匹配才能复用 | False | 否 |
| `--block-size` | Block 模式下的 block 大小（token 数） | 128 | 否 |

### 使用示例

```bash
# 基本用法
python reuse_analyzer.py -i trace_records_20250310_103000.jsonl

# 只分析 [system]: 开头的请求，排除 [user]: 请求
python reuse_analyzer.py -i trace_records_20250310_103000.jsonl --system-only

# 启用 block 模式（默认 128 token 一个 block）
python reuse_analyzer.py -i trace_records_20250310_103000.jsonl --block-mode

# 启用 block 模式并指定 block 大小
python reuse_analyzer.py -i trace_records_20250310_103000.jsonl --block-mode --block-size 64

# 指定输出文件和 tokenizer
python reuse_analyzer.py -i trace.jsonl -o results.jsonl --tokenizer meta-llama/Llama-3.1-8B
```

### Block 模式说明

启用 `--block-mode` 后，复用分析以 block 为单位进行：
- 从头开始划分 block，每个 block 包含固定数量的 token（默认 128）
- 只有当一个完整的 block 内所有 token 都完全匹配时，才算复用该 block
- 例如：如果前 128 个 token 完全匹配，但第 129-256 个 token 不完全匹配，则只复用 128 token

Block 模式适用于模拟实际 KVCache 的 block 粒度缓存机制。

### 支持的时间戳格式

`reuse_analyzer.py` 支持以下时间戳格式：

| 格式 | 示例 | 说明 |
|------|------|------|
| ISO 格式 | `2024-01-01T12:00:00` | ISO 8601 标准格式 |
| 毫秒级时间戳 | `1776150709995` | 13 位 Unix 时间戳（毫秒） |
| 秒级时间戳 | `1776150709` | 10 位 Unix 时间戳（秒） |

### 输出示例

```
========================================================================================================================
编号     时间                              经过时间(s)     Token数     复用来源     复用率(%)   复用Token数
========================================================================================================================
#1      1764900079870                   0.00          128        N/A         0.00%       0
#2      1764900085123                   5.15          256        #1          50.00%      128
#3      1764900090456                   10.26         384        #2          66.67%      256
========================================================================================================================

Overall Statistics:
  Total requests: 3
  Total tokens: 768
  Total reused tokens: 384
  Overall reuse rate: 50.00%
```

### 输出字段说明

| 字段 | 说明 |
|------|------|
| 编号 | 请求序号 |
| 时间 | 请求时间戳 |
| 经过时间(s) | 相对于第一个请求的经过时间 |
| Token数 | 当前请求的 Token 总数 |
| 复用来源 | 复用匹配的请求编号（N/A 表示无匹配） |
| 复用率(%) | 复用 Token 占当前请求 Token 的比例 |
| 复用Token数 | 复用的 Token 数量 |
