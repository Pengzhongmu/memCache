# src/memcache/csrc/proto/

## Responsibility

Defines the wire-format message layer for MemCache metadata traffic. This folder owns the generic packer/unpacker, the base message contract, and the concrete request/response structs used by client, meta service, local service, and replication/copy paths.

## Design Patterns

- Message hierarchy: `MsgBase` carries shared header fields (`msgVer`, `msgId`, `destRankId`) and forces `Serialize()` / `Deserialize()` in derived messages.
- Manual field-order packing: every message writes header fields first, then payload in a fixed order; request/response symmetry is enforced by matching deserialize order.
- Generic binary packing: `NetMsgPacker` / `NetMsgUnpacker` support trivially-copyable PODs, strings, vectors, and maps with length-prefix encoding.
- Lightweight payloads: serialized objects rely on descriptors such as `MmcMemBlobDesc` and `MemObjQueryInfo` instead of rich runtime objects.
- Handler-driven RPC: network code dispatches by opcode, while message types encode the opcode constants in `LOCAL_META_OPCODE_REQ/RESP`.

## Data & Control Flow

- Client paths build typed requests like `AllocRequest`, `GetRequest`, `BatchAllocRequest`, `BatchQueryRequest`, then `MetaNetClient`/`NetEngine::Call()` serializes them with `NetMsgPacker` before sending bytes to the meta server.
- Server paths in `meta_service/mmc_meta_net_server.cpp` receive raw bytes through `NetContext`, call `context->GetRequest<T>()`, and deserialize into the matching message type.
- Handlers route the request into `mmc_meta_mgr_proxy.cpp` / meta manager logic, fill a typed response, then reply with `context->Reply(req.msgId, resp)`.
- Local-service and replication traffic uses the same message layer for `BmRegisterRequest`, `BmUnregisterRequest`, `MetaReplicateRequest`, `BlobCopyRequest`, and `RemoveAllRequest`.
- `PingMsg` is the simple round-trip probe: deserialize request, serialize a mirror response, and return it directly.
- Container serialization is guarded by `MAX_CONTAINER_SIZE` for vectors/maps during unpacking.

## Integration Points

- `mmc_msg_packer.h` is the low-level serializer used by `mmc_net_engine.h`, `entities/mmc_mem_obj_meta.h`, and query/blob descriptor code.
- `mmc_msg_base.h` centralizes opcode definitions consumed by `client/`, `meta_service/`, and `local_service/` handlers.
- `client/mmc_client_default.cpp` constructs request objects and sends them through `mmc_meta_net_client.cpp`.
- `meta_service/mmc_meta_net_server.cpp` is the main server-side entry point that registers request handlers for all client/meta opcodes.
- `client/mmc_meta_net_client.cpp` handles meta-to-local callbacks for replication and blob copy, while `meta_service/mmc_meta_backup_mgr_default.cpp` uses the same request types to push backup state to local nodes.
- `local_service/mmc_local_service_default.cpp` uses `BmRegisterRequest` / `BmUnregisterRequest` to synchronize BM state with the meta layer.
