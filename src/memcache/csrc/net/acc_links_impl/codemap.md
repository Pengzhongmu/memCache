# src/memcache/csrc/net/acc_links_impl/

## Responsibility

This folder provides the accelerator-oriented network-link implementation for the parent
`src/memcache/csrc/net/` abstraction. It binds `NetEngine`, `NetLink`, and `NetContext`
to the accelerator TCP stack (`AccTcpServer` / `AccTcpLinkComplexPtr`) and carries
request/response traffic over the accelerator link path instead of the generic transport.

Concrete files/types:
- `mmc_net_engine_acc.h/cpp`: `NetEngineAcc`, the concrete `NetEngine` used by
  `mmc_net_engine.cpp::NetEngine::Create()`.
- `mmc_net_link_acc.h`: `NetLinkAcc`, a `NetLink` wrapper around `TcpLinkPtr`.
- `mmc_net_ctx_acc.h`: `NetContextAcc`, an adapter from `TcpReqContext` to `NetContext`.
- `mmc_net_ctx_store.h`: `NetContextStore`, seq-no to waiter/context storage for sync calls.
- `mmc_net_wait_handle.h`: `NetWaitHandler`, the blocking wait primitive for replies.
- `mmc_net_common_acc.h`: accelerator-specific aliases, seq-no layout, and link-map typedefs.

## Design Patterns

- **Concrete engine specialization**: `NetEngineAcc` is the only backend instantiated by the
  parent net layer, so accelerator behavior lives behind the generic `NetEngine` interface.
- **Adapter wrappers**: `NetLinkAcc` and `NetContextAcc` convert accelerator TCP objects into
  the repo-wide `NetLink` / `NetContext` contracts.
- **Callback-driven server**: `AccTcpServer` handlers are registered for new links, requests,
  sent notifications, and link breaks.
- **Sharded concurrent state**: `NetLinkMapAcc` reuses the generic `NetLinkMap` for peer links,
  and `NetContextStore` combines flat buckets plus hash buckets for seq-no lookup.
- **Wait/notify RPC**: `NetWaitHandler` uses pthread condition variables to block a caller until
  the corresponding accelerator request reply is delivered.
- **Reference-counted ownership**: links, contexts, waiters, and the context store use `MmcRef`
  / `MmcReferable` to keep cross-callback lifetimes safe.

## Data & Control Flow

1. `mmc_net_engine.cpp::NetEngine::Create()` returns `MmcMakeRef<NetEngineAcc>()`, so all net
   traffic enters this implementation.
2. `NetEngineAcc::Start()` validates `NetEngineOptions`, initializes `NetLinkMapAcc`,
   `NetContextStore`, `TcpServer`, and a worker `MmcThreadPool`, then registers handlers on the
   accelerator TCP server.
3. `ConnectToPeer()` serializes peer metadata into `TcpConnReq`, connects through
   `AccTcpServer::ConnectToPeerServer()`, wraps the returned `TcpLinkPtr` in `NetLinkAcc`, and
   caches it in `peerLinkMap_`.
4. `Call()` finds the peer link, copies request bytes into `ock::acc::AccDataBuffer`, creates a
   `NetWaitHandler`, stores it in `NetContextStore` with a seq-no, and sends via
   `RealLink()->NonBlockSend(MSG_TYPE_DATA, ...)`.
5. The reply path is `HandleAllRequests4Response()`: incoming `TcpReqContext` seq-no is resolved
   back to a waiter, response bytes are copied into an accelerator data buffer, and the waiter is
   notified.
6. The server-side request path is `HandleNeqRequest()`: accelerator request data is copied out of
   the TCP buffer, wrapped in `NetContextAcc`, and dispatched to `reqReceivedHandlers_` on the
   worker pool.
7. `HandleLinkBroken()` removes stale `NetLinkAcc` entries and forwards the event to the parent
   net-layer callback.

## Integration Points

Parent net layer:
- `src/memcache/csrc/net/mmc_net_engine.h` defines the abstract `NetEngine` / `NetLink` /
  `NetContext` interfaces and callback registration APIs.
- `src/memcache/csrc/net/mmc_net_engine.cpp` hardwires `NetEngine::Create()` to `NetEngineAcc`.
- `src/memcache/csrc/net/mmc_net_common.h` supplies shared `NetEngineOptions`, protocol version,
  and generic link/context types.

Accelerator transport / runtime:
- `acc_tcp_server.h`, `acc_def.h`, `mf_tls_util.h`, `mmc_ptracer.h`, and `mmc_msg_base.h` provide
  the accelerator TCP/TLS transport, tracing, and message constants used by `NetEngineAcc`.
- `AccDataBuffer` and `AccTcpRequestContext` are the concrete buffer/context types bridged by
  `NetContextAcc` and the request handlers.

Relation to under_api backends:
- `src/memcache/csrc/under_api/mf_smem/` and `src/memcache/csrc/under_api/ubs_io/` are separate
  storage backends built on top of their own vendor APIs (`smem_bm_api.*`, `mmc_ubs_io_proxy.*`).
- This folder does not implement those storage operations; it provides the accelerator-side network
  path that other layers can use to reach peers, while under_api modules encapsulate storage/data
  movement backends behind higher-level APIs.
