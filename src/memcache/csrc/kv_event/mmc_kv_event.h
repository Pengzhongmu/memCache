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

// RFC #1527 三种事件类型。
enum class KvEventType {
    STORED,
    REMOVED,
    CLEARED,
};

// RFC #1527 字段名（线格式，必须严格对齐消费端）。
const char *KvEventTypeName(KvEventType type);
// vLLM/SGLang 兼容别名（emit_legacy_compat 开启时使用）。
const char *KvEventLegacyTypeName(KvEventType type);

/**
 * RFC #1527 KV Cache 事件。memcache 作为存储层（无 token、无序列树），
 * base_block_idx / parent_hash / token_ids 恒为空，seq_hashes 由 object_key 解析得到。
 * 事件按 RFC 组合主键 (seq_hash, backend_id, medium) 粒度发布，逐副本逐介质各一条。
 */
struct KvEvent {
    uint64_t eventId{0};      // 按 (backend_id, medium) 流维度单调递增
    uint64_t timestampMs{0};  // 毫秒级 Unix 时间戳，仅信息用
    KvEventType type{KvEventType::STORED};

    // 信封维度
    std::string modelName;                // 空 -> nil
    std::optional<uint32_t> blockSize;    // nullopt -> nil
    std::string additionalSalt;           // 空 -> nil
    std::string loraName;                 // 存储层无 adapter 上下文，恒空 -> nil
    std::string tenantId{"default"};
    std::string backendId;                // rankId + deviceId, e.g. "npu-0"
    std::string medium;                   // "hbm"/"dram"/"ssd"/"remote_dram"...

    std::optional<uint32_t> dpRank;

    // 载荷（仅 stored/removed）。存从 object_key 末段提取的完整 block_hash hex 串
    // （如 sha256 的 64 个十六进制字符）；codec 按 emitHashAsInt 决定发完整 hex 还是
    // 截取低 64 位的整数，以对齐消费端（vLLM ExternalBlockHash 为 bytes|int 两形态）。
    std::vector<std::string> blockHashes;
    std::optional<uint32_t> baseBlockIdx;  // memcache 恒空
    std::optional<uint64_t> parentHash;    // memcache 恒空
};

/**
 * 从 object_key 提取 block_hash 的 hex 串：取最后一个 '@' 之后的子串；无 '@' 时用整串。
 * 空结果返回 nullopt（调用方应计入 skipped_unparsed_keys）。
 *
 * vllm(-ascend) store connector 的 key 形如
 *   {model}@tp_rank:{r}@pcp{r}@dcp{r}@pp_rank:{r}@group:{g}@{block_hash_hex}
 * 其中 block_hash_hex = BlockHash(bytes).hex()（默认 sha256 -> 64 hex 字符）。
 * 本函数即“取末段 hash”的解析点；字段顺序随 vLLM 版本可能变化，故按末段而非固定位置切分。
 */
std::optional<std::string> ExtractBlockHashFromObjectKey(const std::string &objectKey);

/**
 * 将 block_hash hex 串转为 u64（取低 64 位，对齐 vLLM
 * `int.from_bytes(hash_bytes, "big") & ((1<<64)-1)`：即末 16 个 hex 字符的大端值）。
 * 容忍可选的 0x/0X 前缀；非 hex / 空串返回 nullopt。
 */
std::optional<uint64_t> BlockHashHexToU64(const std::string &hashHex);

/**
 * 便利封装：取末段 hash 并转 u64。失败返回 nullopt。
 */
std::optional<uint64_t> ParseSeqHashFromObjectKey(const std::string &objectKey);

/**
 * 单一来源的字段发射器：codec 打包与 map-size 计数共用此函数，从根本上保证
 * pack_map(size) 与实际字段数恒一致，杜绝反序列化越界/崩溃。
 *
 * Sink 需提供以下成员（每次调用恰好对应 map 中的一个键值对）：
 *   void U64(const char *key, uint64_t v);
 *   void Str(const char *key, const std::string &v);
 *   void OptStr(const char *key, const std::string &v);            // 空串 -> nil
 *   void OptU32(const char *key, const std::optional<uint32_t> &v);// nullopt -> nil
 *   void NilField(const char *key);
 *   void U64Array(const char *key, const std::vector<uint64_t> &v);
 *   void StrArray(const char *key, const std::vector<std::string> &v);
 *
 * 字段顺序与 RFC #1527 对齐。
 * emitHashAsInt：seq_hashes/block_hashes 发整数（截取低 64 位）还是完整 hex 串。
 */
template <typename Sink>
void EmitEventMapFields(const KvEvent &event, bool emitLegacyCompat, bool emitHashAsInt, Sink &sink)
{
    // ---- 信封（所有事件类型共有）----
    sink.U64("event_id", event.eventId);
    sink.U64("timestamp", event.timestampMs);
    sink.Str("event_type", KvEventTypeName(event.type));
    if (emitLegacyCompat) {
        sink.Str("type", KvEventLegacyTypeName(event.type));
    }
    sink.OptStr("model_name", event.modelName);
    sink.OptU32("block_size", event.blockSize);
    sink.OptStr("additional_salt", event.additionalSalt);
    sink.OptStr("lora_name", event.loraName);
    sink.Str("tenant_id", event.tenantId);
    sink.Str("backend_id", event.backendId);
    sink.OptStr("medium", event.medium);
    sink.OptU32("dp_rank", event.dpRank);

    // ---- cleared 无载荷 ----
    if (event.type == KvEventType::CLEARED) {
        return;
    }

    // ---- stored / removed 载荷 ----
    if (emitHashAsInt) {
        // 截取低 64 位整数形态（对齐 vLLM VLLM_KV_EVENTS_USE_INT_BLOCK_HASHES=1）。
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
        // 完整 hash hex 透传（默认，不丢信息，对齐 vLLM 默认 bytes 形态）。
        sink.StrArray("seq_hashes", event.blockHashes);
        if (emitLegacyCompat) {
            sink.StrArray("block_hashes", event.blockHashes);
        }
    }

    if (event.type == KvEventType::STORED) {
        sink.OptU32("base_block_idx", event.baseBlockIdx);  // 恒空 -> nil
        // parent_hash 恒空 -> nil
        if (event.parentHash.has_value()) {
            sink.U64("parent_hash", event.parentHash.value());
        } else {
            sink.NilField("parent_hash");
        }
        sink.NilField("token_ids");  // 存储层无 token
        if (emitLegacyCompat) {
            sink.NilField("parent_block_hash");
        }
    } else {  // REMOVED
        sink.OptU32("base_block_idx", event.baseBlockIdx);
    }
}

// 计数 Sink：统计 EmitEventMapFields 发射的键值对数量，用于 msgpack pack_map(size)。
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

// 计算事件 map 的字段数（pack_map 的入参来源，与打包共用 EmitEventMapFields）。
// 字段数与 emitHashAsInt 无关（int/hex 模式字段名一致），默认 false 即可。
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
