# src/memcache/csrc/net/

## Responsibility

Transport orchestration layer for MemCache_Hybrid RPC/IPC traffic. It defines the abstract net engine, link, and request context interfaces, plus the shared URL/options helpers used by clients, meta service, and local service to open connections, dispatch requests, and route replies.

## Design Patterns

Abstract base interfaces (`NetEngine`, `NetContext`, `NetLink`) isolate higher-level code from the concrete accelerator/TCP implementation. `NetEngine::Create()` is a factory that returns `NetEngineAcc`, while callback registration (`RegRequestReceivedHandler`, `RegNewLinkHandler`, etc.) turns the engine into an event-driven dispatcher. `NetLinkMap` shards peer links across multiple mutex-protected buckets, and `NetContextStore` combines a flat seq-no table with hashed overflow buckets for request/response correlation. `NetContextAcc`, `NetLinkAcc`, and `NetWaitHandler` are adapter/handle objects that bridge transport primitives with MemCache request lifecycles.

## Data & Control Flow

Startup flows through `NetEngineAcc::Start()`: validate options, build the TCP server, install request/link callbacks, create the peer link map and context store, and start the worker pool. Connection setup uses `ConnectToPeer()` to create a `NetLinkAcc`, store it by peer/rank id, and attach that id to the real TCP link via `UpCtx()`.

Request flow splits into two paths. For outbound calls, `Call()` serializes the request (or copies POD data), allocates a `NetWaitHandler`, stores it in `NetContextStore` to get a seqNo, sends the buffer with `NonBlockSend()`, and blocks until the waiter is notified; the response payload is then copied back to the caller. For inbound requests, the TCP server callback builds a `NetContextAcc` around the raw request buffer and either dispatches it to the registered request handler on the thread pool (service-side request path) or resolves it as a response by looking up the seqNo in `NetContextStore` and notifying the waiting caller (client-side response path). Broken-link callbacks remove stale entries from `NetLinkMap` and let higher layers rebuild connections.

## Integration Points

`mmc_net_engine.cpp` exposes the factory entry point; `acc_links_impl/` provides the concrete accelerator-backed engine, link, context, wait handle, and seq-no store. The concrete engine integrates with `acc_tcp_server`, TLS helpers, `mmc_thread_pool`, and `mmc_msg_packer/unpacker` for transport and serialization. Meta service/server and local service/client code use this layer to carry meta RPCs, BM registration, replication, blob copy, and discovery connections; tests also instantiate it directly to validate client/server behavior.
