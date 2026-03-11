import argparse
import asyncio
import json
import logging
import uuid
from datetime import datetime
from typing import Optional

import httpx
from fastapi import FastAPI, Request
from fastapi.responses import Response, StreamingResponse

try:
    import uvloop

    asyncio.set_event_loop_policy(uvloop.EventLoopPolicy())
except ImportError:
    pass

logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s - %(levelname)s - %(message)s",
)
logger = logging.getLogger(__name__)

app = FastAPI()

target_host: str = "localhost"
target_port: int = 8000
target_client: Optional[httpx.AsyncClient] = None
request_timeout: float = 300.0

trace_file: Optional[object] = None
tracing_enabled: bool = False
trace_filename: Optional[str] = None
trace_lock: Optional[asyncio.Lock] = None


def parse_args():
    parser = argparse.ArgumentParser(description="Trace Proxy Server")
    parser.add_argument("--host", type=str, default="0.0.0.0", help="Host to listen on")
    parser.add_argument("--port", type=int, default=8000, help="Port to listen on")
    parser.add_argument("--target-host", type=str, required=True, help="Target server host")
    parser.add_argument("--target-port", type=int, required=True, help="Target server port")
    parser.add_argument("--timeout", type=float, default=300.0, help="Request timeout in seconds (default: 300)")
    return parser.parse_args()


@app.on_event("startup")
async def startup_event():
    global target_host, target_port, target_client, trace_lock, request_timeout
    trace_lock = asyncio.Lock()
    target_client = httpx.AsyncClient(
        timeout=request_timeout,
        base_url=f"http://{target_host}:{target_port}",
        limits=httpx.Limits(max_connections=1000, max_keepalive_connections=1000),
    )
    logger.info(f"Proxy started, forwarding to {target_host}:{target_port}, timeout={request_timeout}s")


@app.on_event("shutdown")
async def shutdown_event():
    global target_client, trace_file, trace_lock
    if target_client:
        await target_client.aclose()
    if trace_lock and trace_file:
        async with trace_lock:
            if trace_file:
                trace_file.close()


def extract_input_text(request_data: dict) -> str:
    if "prompt" in request_data:
        prompt = request_data["prompt"]
        if isinstance(prompt, list):
            return " ".join(str(p) for p in prompt)
        return str(prompt)
    if "messages" in request_data:
        messages = request_data["messages"]
        if isinstance(messages, list):
            parts = []
            for msg in messages:
                role = msg.get("role", "")
                content = msg.get("content", "")
                parts.append(f"[{role}]: {content}")
            return " | ".join(parts)
        return str(messages)
    return json.dumps(request_data, ensure_ascii=False)


def extract_output_text(response_data: dict) -> str:
    if "choices" in response_data:
        choices = response_data["choices"]
        if isinstance(choices, list) and len(choices) > 0:
            choice = choices[0]
            if "text" in choice:
                return choice["text"]
            if "message" in choice:
                return choice["message"].get("content", "")
            if "delta" in choice:
                return choice["delta"].get("content", "")
    if "chunks" in response_data:
        texts = []
        for chunk in response_data.get("chunks", []):
            choices = chunk.get("choices", [])
            for choice in choices:
                delta = choice.get("delta", {})
                content = delta.get("content", "")
                if content:
                    texts.append(content)
        return "".join(texts)
    return json.dumps(response_data, ensure_ascii=False)


async def record_trace(request_data: dict, response_data: dict, session_id: str):
    global trace_file, tracing_enabled, trace_lock
    if not trace_lock:
        return
    async with trace_lock:
        if not tracing_enabled or not trace_file:
            return
        input_text = extract_input_text(request_data)
        output_text = extract_output_text(response_data)
        record = {
            "timestamp": int(datetime.now().timestamp() * 1000),
            "input": input_text,
            "output": output_text,
            "session_id": session_id,
        }
        trace_file.write(json.dumps(record, ensure_ascii=False) + "\n")
        trace_file.flush()


async def forward_request(request: Request, endpoint: str, should_trace: bool = False) -> Response:
    global target_client
    session_id = str(uuid.uuid4())
    body = await request.body()
    headers = {k: v for k, v in request.headers.items() if k.lower() not in ["host", "content-length"]}
    url = f"http://{target_host}:{target_port}{endpoint}"
    logger.info(f"[{session_id}] Forwarding request to {endpoint}")
    try:
        response = await target_client.request(
            method=request.method,
            url=url,
            content=body,
            headers=headers,
        )
        if tracing_enabled and should_trace:
            try:
                request_data = json.loads(body) if body else {}
                response_data = response.json()
                await record_trace(request_data, response_data, session_id)
                logger.info(f"[{session_id}] Trace recorded")
            except json.JSONDecodeError as e:
                logger.warning(f"[{session_id}] Failed to parse JSON: {e}")
        logger.info(f"[{session_id}] Request completed with status {response.status_code}")
        return Response(
            content=response.content,
            status_code=response.status_code,
            headers=dict(response.headers),
        )
    except httpx.TimeoutException as e:
        logger.error(f"[{session_id}] Request timeout: {e}")
        return Response(content=f"Proxy timeout: {str(e)}", status_code=504)
    except httpx.RequestError as e:
        logger.error(f"[{session_id}] Request error: {e}")
        return Response(content=f"Proxy error: {str(e)}", status_code=502)


async def forward_stream_request(request: Request, endpoint: str, should_trace: bool = False) -> StreamingResponse:
    global target_client
    session_id = str(uuid.uuid4())
    body = await request.body()
    headers = {k: v for k, v in request.headers.items() if k.lower() not in ["host", "content-length"]}
    url = f"http://{target_host}:{target_port}{endpoint}"
    try:
        request_data = json.loads(body) if body else {}
    except json.JSONDecodeError:
        request_data = {}
    full_response = b""
    logger.info(f"[{session_id}] Forwarding stream request to {endpoint}")
    async def stream_generator():
        nonlocal full_response
        try:
            async with target_client.stream(
                method=request.method,
                url=url,
                content=body,
                headers=headers,
            ) as response:
                async for chunk in response.aiter_bytes():
                    full_response += chunk
                    yield chunk
        except httpx.TimeoutException as e:
            logger.error(f"[{session_id}] Stream timeout: {e}")
            yield f"Proxy timeout: {str(e)}".encode()
            return
        except httpx.RequestError as e:
            logger.error(f"[{session_id}] Stream error: {e}")
            yield f"Proxy error: {str(e)}".encode()
            return
        if tracing_enabled and should_trace and full_response:
            try:
                response_text = full_response.decode("utf-8")
                output_data = []
                for line in response_text.strip().split("\n"):
                    if line.startswith("data: "):
                        line = line[6:]
                    if line.strip() and line != "[DONE]":
                        try:
                            output_data.append(json.loads(line))
                        except json.JSONDecodeError:
                            pass
                await record_trace(request_data, {"chunks": output_data}, session_id)
                logger.info(f"[{session_id}] Stream trace recorded")
            except Exception as e:
                logger.warning(f"[{session_id}] Failed to record stream trace: {e}")
        logger.info(f"[{session_id}] Stream completed")
    return StreamingResponse(stream_generator(), media_type="text/event-stream")


@app.post("/tracebegin")
async def trace_begin():
    global trace_file, tracing_enabled, trace_filename, trace_lock
    async with trace_lock:
        if tracing_enabled:
            logger.warning(f"Trace already in progress: {trace_filename}")
            return {"status": "already tracing", "file": trace_filename}
        timestamp = datetime.now().strftime("%Y%m%d_%H%M%S")
        trace_filename = f"trace_records_{timestamp}.jsonl"
        trace_file = open(trace_filename, "a", encoding="utf-8")
        tracing_enabled = True
    logger.info(f"Trace started: {trace_filename}")
    return {"status": "tracing started", "file": trace_filename}


@app.post("/traceend")
async def trace_end():
    global trace_file, tracing_enabled, trace_filename, trace_lock
    async with trace_lock:
        if not tracing_enabled:
            logger.warning("Trace end called but not tracing")
            return {"status": "not tracing"}
        tracing_enabled = False
        saved_file = trace_filename
        if trace_file:
            trace_file.close()
            trace_file = None
        trace_filename = None
    logger.info(f"Trace stopped: {saved_file}")
    return {"status": "tracing stopped", "file": saved_file}


@app.get("/healthcheck")
async def healthcheck():
    return {
        "status": "ok",
        "target": f"{target_host}:{target_port}",
        "tracing": tracing_enabled,
    }


@app.api_route("/v1/completions", methods=["GET", "POST", "PUT", "DELETE"])
async def handle_completions(request: Request):
    req_data = {}
    try:
        body = await request.body()
        if body:
            req_data = json.loads(body)
    except json.JSONDecodeError:
        pass
    stream = req_data.get("stream", False)
    if stream:
        return await forward_stream_request(request, "/v1/completions", should_trace=True)
    return await forward_request(request, "/v1/completions", should_trace=True)


@app.api_route("/v1/chat/completions", methods=["GET", "POST", "PUT", "DELETE"])
async def handle_chat_completions(request: Request):
    req_data = {}
    try:
        body = await request.body()
        if body:
            req_data = json.loads(body)
    except json.JSONDecodeError:
        pass
    stream = req_data.get("stream", False)
    if stream:
        return await forward_stream_request(request, "/v1/chat/completions", should_trace=True)
    return await forward_request(request, "/v1/chat/completions", should_trace=True)


@app.api_route("/v1/models", methods=["GET", "POST"])
async def handle_models(request: Request):
    return await forward_request(request, "/v1/models")


@app.api_route("/{path:path}", methods=["GET", "POST", "PUT", "DELETE"])
async def handle_catchall(request: Request, path: str):
    return await forward_request(request, f"/{path}")


if __name__ == "__main__":
    import uvicorn

    args = parse_args()
    target_host = args.target_host
    target_port = args.target_port
    request_timeout = args.timeout
    uvicorn.run(app, host=args.host, port=args.port)
