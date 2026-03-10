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
{"timestamp": "2025-03-10T10:30:00.123456", "input": "Hello, world!", "output": "Hello! How can I help you today?", "session_id": "e6b6d1a9-fe8a-4cae-8dff-ad24a59d4337"}
{"timestamp": "2025-03-10T10:30:05.789012", "input": "[user]: Hello!", "output": "Hi there! What can I do for you?", "session_id": "f7c7e2b0-ge9b-5dbf-9egg-be35b60e5448"}
```

### 字段说明

| 字段 | 类型 | 说明 |
|------|------|------|
| `timestamp` | string | ISO 格式时间戳 |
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
