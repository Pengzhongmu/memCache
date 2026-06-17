# MMC KV Event Replay Design

This document describes a future replay interface for MMC KV events. It is intended as an implementation guide for adding vLLM-style short-term replay to the existing ZMQ PUB event stream.

## Goal

Replay lets a consumer recover recently missed KV event batches after a short disconnect, subscriber restart, or sequence gap. It is not a durable message queue and it does not replace snapshot rebuild from authoritative metadata.

The current PUB stream sends:

```text
[topic, seq_be_u64, payload]
```

`payload` is the serialized batch:

```text
[timestamp_ms, [event_map, ...], dp_rank]
```

Replay should return the same batch payloads that were successfully published, keyed by the same ZMQ sequence number.

## When Consumers Request Replay

Consumers should track the last fully processed `seq`. Replay is needed when the next live PUB message is not continuous:

```text
expected_seq = last_seq + 1
actual_seq   = received_seq

if actual_seq > expected_seq:
    request replay from expected_seq
```

If replay returns a first sequence greater than `expected_seq`, the gap is no longer recoverable from memory and the consumer must rebuild its locality index from snapshot metadata.

## Replay Wire Protocol

Use a dedicated ZMQ `ROUTER` socket, separate from the existing PUB socket.

Request frames:

```text
[client_id, empty_delim, start_seq_be_u64]
```

Response frames:

```text
[client_id, empty_delim, seq_be_u64, payload]
...
[client_id, empty_delim, END_SEQ, ""]
```

`END_SEQ` should be eight bytes of `0xff`, matching the common vLLM marker pattern. Invalid requests should be logged and ignored.

## What To Buffer

Buffer published batches, not individual events:

```cpp
struct ReplayRecord {
    uint64_t seq;
    std::string payload;
};
```

Only append to the buffer after `IKvEventTransport::Send(seq, payload)` succeeds. This keeps replay aligned with what the live PUB socket attempted to publish.

## Buffer Sizing

Configure replay by batch count:

```text
replay_buffer_size >= peak_batches_per_second * tolerated_disconnect_seconds * safety_factor
```

Recommended initial defaults:

- `4096` for development or low traffic.
- `8192` as the general default.
- `16384` or `32768` for high-throughput clusters.
- Use a safety factor of `2` to `3`.

Example:

```text
500 batch/s * 10 s * 2 = 10000 records
```

If average payload size is 4 KiB, `8192` records costs about 32 MiB.

## Configuration Additions

Extend `mmc_kv_events_config_t` and config parsing:

```cpp
char replayEndpoint[DISCOVERY_URL_SIZE]; // e.g. tcp://0.0.0.0:5558
uint32_t replayBufferSize;               // default 8192, 0 disables replay
```

Replay should be disabled unless both `replayEndpoint` and a positive `replayBufferSize` are configured.

## Implementation Placement

Implement replay in the ZMQ transport layer, not in event schema code:

- `KvEventPublisher` already generates `seq` and `payload`.
- `IKvEventTransport::Send(seq, payload)` is the natural point to publish and record replay data.
- `ZmqPubTransport` can own the PUB socket, ROUTER socket, replay thread, and ring buffer.

Suggested internal components:

- `ReplayBuffer`: mutex-protected ring buffer of `ReplayRecord`.
- `ZmqReplayServer`: background thread polling the ROUTER socket.
- `ReplayStats`: request count, miss count, min seq, max seq, current size.

The replay thread should stop cleanly in the transport destructor, using `ZMQ_LINGER=0`.

## Snapshot Interaction

Replay is valid only for short gaps still covered by memory. Snapshot rebuild is required when:

- `start_seq` is older than the replay buffer minimum sequence.
- `snapshot_required=true` is reported by `/kv_events/status`.
- The consumer observes an unrecoverable replay gap.
- MetaService restarts or HA leadership changes and sequence continuity is lost.

Consumer strategy:

```text
if live seq is continuous:
    process normally
elif replay can fill the gap:
    process replayed batches, then resume live stream
else:
    rebuild from authoritative metadata
```

## Status And Metrics

Extend `/kv_events/status` and Prometheus metrics with:

```text
replay_enabled
replay_endpoint
replay_buffer_size
replay_available_count
replay_min_sequence
replay_max_sequence
replay_requests
replay_misses
```

`replay_misses` should increment when the requested `start_seq` is older than the oldest buffered record.

## Testing Plan

Add unit tests without requiring real network where possible:

- Ring buffer preserves order and evicts oldest records.
- Replay from an existing `start_seq` returns all matching records and `END_SEQ`.
- Replay from before `min_seq` increments miss count and returns available records or only `END_SEQ`.
- `Send()` stores records only after successful transport send.
- Destructor stops replay thread cleanly.

Add an integration-style ZMQ test if CI has libzmq:

- Start PUB + ROUTER transport.
- Send three batches.
- Request replay from the second sequence.
- Verify responses contain second and third payloads followed by `END_SEQ`.

## Non-Goals

- No disk persistence.
- No exactly-once delivery guarantee.
- No reconstruction of events from current metadata.
- No replacement for snapshot rebuild.
- No per-event sequence; replay is batch-level because the current ZMQ sequence is batch-level.
