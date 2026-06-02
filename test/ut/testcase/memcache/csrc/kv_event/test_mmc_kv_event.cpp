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
#include <cstring>
#include <string>
#include <vector>

#include "gtest/gtest.h"

#include "kv_event/mmc_kv_event.h"
#include "kv_event/mmc_kv_event_config.h"

using namespace testing;
using namespace ock::mmc::kv_event;

namespace {

template <size_t N>
void SafeCopyForTest(char (&dst)[N], const char *src)
{
    std::strncpy(dst, src, N - 1);
    dst[N - 1] = '\0';
}

// 记录 EmitEventMapFields 发射的键名与顺序，用于校验线格式与 RFC #1527 对齐。
class RecordingSink {
public:
    void U64(const char *key, uint64_t) { keys_.emplace_back(key); }
    void Str(const char *key, const std::string &) { keys_.emplace_back(key); }
    void OptStr(const char *key, const std::string &) { keys_.emplace_back(key); }
    void OptU32(const char *key, const std::optional<uint32_t> &) { keys_.emplace_back(key); }
    void NilField(const char *key) { keys_.emplace_back(key); }
    void U64Array(const char *key, const std::vector<uint64_t> &) { keys_.emplace_back(key); }

    const std::vector<std::string> &Keys() const { return keys_; }

private:
    std::vector<std::string> keys_;
};

KvEvent MakeStoredEvent()
{
    KvEvent event;
    event.eventId = 42;
    event.timestampMs = 1739145600000ULL;
    event.type = KvEventType::STORED;
    event.modelName = "llama-3.1-8b";
    event.blockSize = 64;
    event.tenantId = "default";
    event.backendId = "npu-0";
    event.medium = "hbm";
    event.dpRank = 0;
    event.seqHashes = {1234567890ULL};
    return event;
}

}  // namespace

// ---- ParseSeqHashFromObjectKey ----

TEST(MmcKvEventParseTest, DecimalAndHexAreParsed)
{
    EXPECT_EQ(ParseSeqHashFromObjectKey("12345"), 12345ULL);
    EXPECT_EQ(ParseSeqHashFromObjectKey("0x2a"), 42ULL);
    EXPECT_EQ(ParseSeqHashFromObjectKey("0XFF"), 255ULL);
    EXPECT_EQ(ParseSeqHashFromObjectKey("18446744073709551615"), 18446744073709551615ULL);
}

TEST(MmcKvEventParseTest, InvalidKeysAreSkipped)
{
    EXPECT_FALSE(ParseSeqHashFromObjectKey("").has_value());
    EXPECT_FALSE(ParseSeqHashFromObjectKey("not-a-hash").has_value());
    EXPECT_FALSE(ParseSeqHashFromObjectKey("123abc").has_value());
    EXPECT_FALSE(ParseSeqHashFromObjectKey("0x").has_value());
}

// composite key 当前按 Mooncake 整串语义解析会失败（被 skip）。
// 这是预期行为：composite 解析规则为遗留项，待与 connector owner 确认后在此处替换。
TEST(MmcKvEventParseTest, CompositeKeyIsSkippedForNow)
{
    const std::string compositeKey =
        "llama-3.1-8b@pcp0@dcp0@head_or_tp_rank:0@pp_rank:0@0x2a";
    EXPECT_FALSE(ParseSeqHashFromObjectKey(compositeKey).has_value());
}

// ---- 字段数（pack_map size 的来源）----

TEST(MmcKvEventFieldTest, StoredFieldCountWithLegacy)
{
    EXPECT_EQ(CountEventMapFields(MakeStoredEvent(), /*emitLegacyCompat=*/true), 18u);
}

TEST(MmcKvEventFieldTest, StoredFieldCountWithoutLegacy)
{
    EXPECT_EQ(CountEventMapFields(MakeStoredEvent(), /*emitLegacyCompat=*/false), 15u);
}

TEST(MmcKvEventFieldTest, RemovedFieldCount)
{
    KvEvent event = MakeStoredEvent();
    event.type = KvEventType::REMOVED;
    EXPECT_EQ(CountEventMapFields(event, /*emitLegacyCompat=*/true), 15u);
    EXPECT_EQ(CountEventMapFields(event, /*emitLegacyCompat=*/false), 13u);
}

TEST(MmcKvEventFieldTest, ClearedHasEnvelopeOnly)
{
    KvEvent event = MakeStoredEvent();
    event.type = KvEventType::CLEARED;
    EXPECT_EQ(CountEventMapFields(event, /*emitLegacyCompat=*/true), 12u);
    EXPECT_EQ(CountEventMapFields(event, /*emitLegacyCompat=*/false), 11u);
}

// 字段数必须严格等于发射的键数（核心不变量：杜绝 Mooncake 的 pack_map 不一致缺陷）。
TEST(MmcKvEventFieldTest, CountMatchesEmittedKeys)
{
    for (bool legacy : {false, true}) {
        for (KvEventType type : {KvEventType::STORED, KvEventType::REMOVED, KvEventType::CLEARED}) {
            KvEvent event = MakeStoredEvent();
            event.type = type;
            RecordingSink sink;
            EmitEventMapFields(event, legacy, sink);
            EXPECT_EQ(sink.Keys().size(), CountEventMapFields(event, legacy))
                << "legacy=" << legacy << " type=" << static_cast<int>(type);
        }
    }
}

// 校验 stored 事件的键名与顺序严格对齐 RFC #1527（含 legacy 别名）。
TEST(MmcKvEventFieldTest, StoredKeyOrderMatchesRfc)
{
    RecordingSink sink;
    EmitEventMapFields(MakeStoredEvent(), /*emitLegacyCompat=*/true, sink);
    const std::vector<std::string> expected = {
        "event_id", "timestamp", "event_type", "type", "model_name", "block_size",
        "additional_salt", "lora_name", "tenant_id", "backend_id", "medium", "dp_rank",
        "seq_hashes", "block_hashes", "base_block_idx", "parent_hash", "token_ids",
        "parent_block_hash"};
    EXPECT_EQ(sink.Keys(), expected);
}

TEST(MmcKvEventTypeTest, TypeNames)
{
    EXPECT_STREQ(KvEventTypeName(KvEventType::STORED), "stored");
    EXPECT_STREQ(KvEventTypeName(KvEventType::REMOVED), "removed");
    EXPECT_STREQ(KvEventTypeName(KvEventType::CLEARED), "cleared");
    EXPECT_STREQ(KvEventLegacyTypeName(KvEventType::STORED), "BlockStored");
    EXPECT_STREQ(KvEventLegacyTypeName(KvEventType::REMOVED), "BlockRemoved");
}

// ---- BuildKvEventConfig：从 meta C 配置映射 ----

TEST(MmcKvEventConfigTest, MapsFieldsFromMetaConfig)
{
    mmc_meta_service_config_t meta{};
    meta.kvEventsEnable = true;
    SafeCopyForTest(meta.kvEventsEndpoint, "tcp://0.0.0.0:5557");
    SafeCopyForTest(meta.kvEventsModelName, "llama-3.1-8b");
    SafeCopyForTest(meta.kvEventsBackendId, "npu-0");
    SafeCopyForTest(meta.kvEventsTenantId, "tenantA");
    meta.kvEventsBlockSize = 64;
    meta.kvEventsQueueCapacity = 1024;

    const KvEventConfig config = BuildKvEventConfig(meta);
    EXPECT_TRUE(config.enabled);
    EXPECT_EQ(config.bindEndpoint, "tcp://0.0.0.0:5557");
    EXPECT_EQ(config.modelName, "llama-3.1-8b");
    EXPECT_EQ(config.backendId, "npu-0");
    EXPECT_EQ(config.tenantId, "tenantA");
    ASSERT_TRUE(config.blockSize.has_value());
    EXPECT_EQ(config.blockSize.value(), 64u);
    EXPECT_EQ(config.queueCapacity, 1024u);
}

TEST(MmcKvEventConfigTest, DefaultsWhenUnset)
{
    mmc_meta_service_config_t meta{};  // 全零初始化（disabled、空串、block_size=0、capacity=0）
    const KvEventConfig config = BuildKvEventConfig(meta);
    EXPECT_FALSE(config.enabled);
    EXPECT_EQ(config.tenantId, "default");          // 空 tenant 回退默认
    EXPECT_FALSE(config.blockSize.has_value());      // block_size=0 -> 省略
    EXPECT_EQ(config.queueCapacity, 65536u);         // capacity=0 -> 保留结构默认
}
