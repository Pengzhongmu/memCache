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

    // 载荷（仅 stored/removed）
    std::vector<uint64_t> seqHashes;
    std::optional<uint32_t> baseBlockIdx;  // memcache 恒空
    std::optional<uint64_t> parentHash;    // memcache 恒空
};

/**
 * 从 object_key 解析 u64 seq_hash。失败返回 nullopt（调用方应计入 skipped_unparsed_keys）。
 *
 * 注意：本实现当前对齐 Mooncake PR #2214——要求整串为十进制或 0x 前缀十六进制 u64。
 * 但 vllm-ascend AscendStoreConnector 的真实 key 是 composite 形式
 *   {model_name}@pcp{r}@dcp{r}@head_or_tp_rank:{r}@pp_rank:{r}@{block_hash_hex}[@{layer_id}]
 * 其具体解析（切分取 block_hash_hex、宽度、与 Router hash 空间一致性）为遗留项，
 * 待与 connector / Router owner 确认后在此处替换。本函数即为该“可替换解析点”。
 */
std::optional<uint64_t> ParseSeqHashFromObjectKey(const std::string &objectKey);

/**
 * 单一来源的字段发射器：codec 打包与 map-size 计数共用此函数，从根本上规避
 * Mooncake PR #2214 “pack_map(size) 与实际字段数不一致导致反序列化崩溃”的缺陷。
 *
 * Sink 需提供以下成员（每次调用恰好对应 map 中的一个键值对）：
 *   void U64(const char *key, uint64_t v);
 *   void Str(const char *key, const std::string &v);
 *   void OptStr(const char *key, const std::string &v);            // 空串 -> nil
 *   void OptU32(const char *key, const std::optional<uint32_t> &v);// nullopt -> nil
 *   void NilField(const char *key);
 *   void U64Array(const char *key, const std::vector<uint64_t> &v);
 *
 * 字段顺序与 RFC #1527 / Mooncake 对齐。
 */
template <typename Sink>
void EmitEventMapFields(const KvEvent &event, bool emitLegacyCompat, Sink &sink)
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
    sink.U64Array("seq_hashes", event.seqHashes);
    if (emitLegacyCompat) {
        sink.U64Array("block_hashes", event.seqHashes);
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

    uint32_t Count() const { return count_; }

private:
    uint32_t count_{0};
};

// 计算事件 map 的字段数（pack_map 的入参来源，与打包共用 EmitEventMapFields）。
inline uint32_t CountEventMapFields(const KvEvent &event, bool emitLegacyCompat)
{
    CountingSink sink;
    EmitEventMapFields(event, emitLegacyCompat, sink);
    return sink.Count();
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock

#endif  // MEM_FABRIC_MMC_KV_EVENT_H
