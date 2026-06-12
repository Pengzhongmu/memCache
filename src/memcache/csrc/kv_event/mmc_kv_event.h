/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
*/
#ifndef MEM_FABRIC_MMC_KV_EVENT_H
#define MEM_FABRIC_MMC_KV_EVENT_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ock {
namespace mmc {
namespace kv_event {

enum class KvEventType {
    STORED,
    REMOVED,
    CLEARED,
};

const char *KvEventTypeName(KvEventType type);

struct KvEvent {
    uint64_t eventId{0};
    uint64_t timestampMs{0};
    KvEventType type{KvEventType::STORED};

    std::string modelName;
    std::optional<uint32_t> blockSize;
    std::string additionalSalt;
    std::string loraName;
    std::string tenantId{"default"};
    std::string medium;

    // Canonical MemCache placement rank. It identifies the LocalService/storage
    // rank that owns the readable replica, not a vLLM compute dp_rank.
    std::optional<uint32_t> localServiceRank;
    // Compatibility field for vLLM-style consumers. For MemCache-originated
    // events it currently mirrors localServiceRank until upper-layer metadata is
    // available.
    std::optional<uint32_t> dpRank;
    // MemCache object-store keys for the readable/deleted object replica. Phase 1
    // currently emits one key per event, but the wire schema stays array-shaped.
    std::vector<std::string> objectKeys;
    // Phase 1 fallback: parsed from the object key tail for compatibility with
    // block-hash-based consumers. Long-term block hashes should come from
    // explicit writer-provided metadata instead of key parsing.
    std::vector<std::string> blockHashes;
};

std::optional<std::string> ExtractBlockHashFromObjectKey(const std::string &objectKey);

std::optional<uint64_t> BlockHashHexToU64(const std::string &hashHex);

std::optional<uint64_t> ParseSeqHashFromObjectKey(const std::string &objectKey);

namespace detail {

inline const char *LegacyTypeName(KvEventType type)
{
    switch (type) {
        case KvEventType::STORED:
            return "BlockStored";
        case KvEventType::REMOVED:
            return "BlockRemoved";
        case KvEventType::CLEARED:
            return "AllBlocksCleared";
        default:
            return "Unknown";
    }
}

}  // namespace detail

template <typename Sink>
void EmitEventMapFields(const KvEvent &event, bool emitLegacyCompat, bool emitHashAsInt, Sink &sink)
{
    sink.U64("event_id", event.eventId);
    sink.U64("timestamp", event.timestampMs);
    sink.Str("event_type", KvEventTypeName(event.type));
    if (emitLegacyCompat) {
        sink.Str("type", detail::LegacyTypeName(event.type));
    }
    sink.OptStr("model_name", event.modelName);
    sink.OptU32("block_size", event.blockSize);
    sink.OptStr("additional_salt", event.additionalSalt);
    sink.OptStr("lora_name", event.loraName);
    sink.Str("tenant_id", event.tenantId);
    sink.OptStr("medium", event.medium);
    sink.OptU32("local_service_rank", event.localServiceRank);
    sink.OptU32("dp_rank", event.dpRank);

    if (event.type == KvEventType::CLEARED) {
        return;
    }

    if (emitHashAsInt) {
        std::vector<uint64_t> ints;
        ints.reserve(event.blockHashes.size());
        for (const auto &hex : event.blockHashes) {
            ints.push_back(BlockHashHexToU64(hex).value_or(0));
        }
        sink.U64Array("seq_hashes", ints);
        if (emitLegacyCompat) {
            sink.U64Array("block_hashes", ints);
        }
    } else {
        sink.StrArray("seq_hashes", event.blockHashes);
        if (emitLegacyCompat) {
            sink.StrArray("block_hashes", event.blockHashes);
        }
    }
    sink.StrArray("object_keys", event.objectKeys);

    if (event.type == KvEventType::STORED) {
        sink.NilField("base_block_idx");
        sink.NilField("parent_hash");
        sink.NilField("token_ids");
        if (emitLegacyCompat) {
            sink.NilField("parent_block_hash");
        }
    } else {
        sink.NilField("base_block_idx");
    }
}

class CountingSink {
public:
    void U64(const char *, uint64_t) { ++count_; }
    void Str(const char *, const std::string &) { ++count_; }
    void OptStr(const char *, const std::string &) { ++count_; }
    void OptU32(const char *, const std::optional<uint32_t> &) { ++count_; }
    void NilField(const char *) { ++count_; }
    void U64Array(const char *, const std::vector<uint64_t> &) { ++count_; }
    void StrArray(const char *, const std::vector<std::string> &) { ++count_; }

    uint32_t Count() const { return count_; }

private:
    uint32_t count_{0};
};

inline uint32_t CountEventMapFields(const KvEvent &event, bool emitLegacyCompat, bool emitHashAsInt = false)
{
    CountingSink sink;
    EmitEventMapFields(event, emitLegacyCompat, emitHashAsInt, sink);
    return sink.Count();
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock

#endif  // MEM_FABRIC_MMC_KV_EVENT_H
