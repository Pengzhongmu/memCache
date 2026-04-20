# src/memcache/csrc/entities/

## Responsibility

Core entity/state layer for MemCache metadata. It models a logical memory object as one or more `MmcMemBlob` replicas, tracks each blob's locality (`rank`, `gva`, `size`, `mediaType`), and owns the per-blob lifecycle state machine plus lease bookkeeping. It also provides lightweight shared descriptors (`MmcMemBlobDesc`) and a sharded concurrent lookup map used by higher-level metadata containers.

## Design Patterns

- Reference-counted entities via `MmcRef` / `MmcReferable` (`MmcMemBlob`, `MmcMemObjMeta`, `MmcMetaLeaseManager`).
- Table-driven state machine: `BlobStateMachine::GetGlobalTransTable()` maps `(BlobState, Result)` to next state + lease action.
- Sharded hash map concurrency in `MmcLookupMap<Key, Value, numBuckets>` with per-bucket mutexes.
- Descriptor/value-object split: rich runtime objects stay in memory, while `MmcMemBlobDesc` is the serializable/lightweight copy used by backup, query, and network paths.

## Data & Control Flow

- `MmcMemObjMeta` owns the collection of blob replicas for one logical key; it stores blobs in a list, filters them by `MmcBlobFilter`, and exposes `GetBlobs*()` / `GetBlobsDesc()` for consumers.
- `AddBlob()` deduplicates by `MmcMemBlobDesc` and keeps object size/replica count aligned with the first blob added.
- `UpdateBlobsState()` fans out a blob action (`MMC_ALLOCATED_OK`, `MMC_WRITE_OK`, `MMC_READ_START`, `MMC_REMOVE_START`, etc.) to selected blobs.
- `FreeBlobs()` is the teardown path: optional backup removal, transition blobs to removing, then hand them to `MmcGlobalAllocator::Free()`.
- `MmcMemBlob` owns blob-local state (`ALLOCATED` → `READABLE` → `REMOVING` → `NONE`) and delegates lease actions (`Add/Remove/Wait/Extend`) to `MmcMetaLeaseManager` during state transitions.
- `MmcMetaLeaseManager` tracks active clients by `(rankId, requestId)` and waits for lease expiry / use-count drain before removal.
- `MmcMemBlob::Backup()` and `BackupRemove()` publish `MmcMemBlobDesc` to the meta backup manager for recovery / rebuild.
- `MmcLookupMap` provides a bucketed concurrent key-value index for metadata-like workloads where reads/writes are partitioned by hash.

## Integration Points

- `meta_service/mmc_meta_manager.*` consumes these entities to build `MmcMemObjMeta`, allocate/free blobs, update state, rebuild metadata, and serve query/replication/move operations.
- `meta_service/mmc_blob_allocator.*` creates and releases `MmcMemBlob` instances for concrete ranks/media types.
- `meta_service/mmc_meta_backup_mgr.*` stores/restores `MmcMemBlobDesc` for persistence and recovery.
- `client/`, `local_service/`, and `proto/` consume `MmcMemBlobDesc` for request construction, transfer, and reporting.
- `mmc_meta_container`, eviction logic, and locality strategy code depend on `MmcMemObjMeta` / `MmcMemBlob` to reason about placement, priority, and replication.
