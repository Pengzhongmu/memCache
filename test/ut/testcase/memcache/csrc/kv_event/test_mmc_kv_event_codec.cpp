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
//
// 仅在 MMC_ENABLE_KV_EVENTS=ON（已安装 libzmq + msgpack-c）时编译。
// 序列化 -> 反序列化往返，验证 msgpack 字节合法、pack_map 与字段数严格一致、
// nil / 大端帧正确（保证 map-size 与字段数一致、端序无误）。
//
#include <map>
#include <string>

#include "gtest/gtest.h"

#include <msgpack.hpp>

#include "kv_event/mmc_kv_event.h"
#include "kv_event/mmc_kv_event_codec.h"

using namespace ock::mmc::kv_event;

namespace {

std::map<std::string, msgpack::object> AsMap(const msgpack::object &obj)
{
    EXPECT_EQ(obj.type, msgpack::type::MAP);
    std::map<std::string, msgpack::object> result;
    for (uint32_t i = 0; i < obj.via.map.size; ++i) {
        const auto &kv = obj.via.map.ptr[i];
        result[kv.key.as<std::string>()] = kv.val;
    }
    return result;
}

KvEvent MakeStored()
{
    KvEvent event;
    event.eventId = 42;
    event.timestampMs = 1739145600000ULL;
    event.type = KvEventType::STORED;
    event.modelName = "llama-3.1-8b";
    event.blockSize = 64;
    event.tenantId = "default";
    event.medium = "hbm";
    event.backendId = "10.0.0.1";
    event.localServiceRank = 0;
    event.dpRank = 0;
    event.objectKeys = {"llama@tp_rank:0@group:0@499602d2"};
    event.blockHashes = {"499602d2"};  // 0x499602d2 = 1234567890
    return event;
}

}  // namespace

TEST(MmcKvEventCodecTest, StoredRemovedRoundtripNoLegacy)
{
    KvEvent stored = MakeStored();
    KvEvent removed = stored;
    removed.type = KvEventType::REMOVED;
    removed.eventId = 43;
    removed.medium = "dram";

    const std::string buf = SerializeEventBatch({stored, removed}, 111ULL, 0);
    msgpack::object_handle oh = msgpack::unpack(buf.data(), buf.size());
    const msgpack::object root = oh.get();

    ASSERT_EQ(root.type, msgpack::type::ARRAY);
    ASSERT_EQ(root.via.array.size, 3u);
    EXPECT_EQ(root.via.array.ptr[0].as<uint64_t>(), 111ULL);

    const msgpack::object events = root.via.array.ptr[1];
    ASSERT_EQ(events.via.array.size, 2u);

    auto storedMap = AsMap(events.via.array.ptr[0]);
    EXPECT_EQ(storedMap.size(), 17u);
    EXPECT_EQ(storedMap["event_type"].as<std::string>(), "stored");
    // 默认 hex 透传：seq_hashes 为字符串数组（完整 block_hash hex）。
    EXPECT_EQ(storedMap["seq_hashes"].via.array.ptr[0].as<std::string>(), "499602d2");
    EXPECT_EQ(storedMap["object_keys"].via.array.ptr[0].as<std::string>(), "llama@tp_rank:0@group:0@499602d2");
    EXPECT_EQ(storedMap["backend_id"].as<std::string>(), "10.0.0.1");
    EXPECT_EQ(storedMap["local_service_rank"].as<uint32_t>(), 0u);
    EXPECT_EQ(storedMap["dp_rank"].as<uint32_t>(), 0u);
    EXPECT_TRUE(storedMap["lora_name"].is_nil());
    EXPECT_TRUE(storedMap["token_ids"].is_nil());

    auto removedMap = AsMap(events.via.array.ptr[1]);
    EXPECT_EQ(removedMap.size(), 15u);
    EXPECT_EQ(removedMap["event_type"].as<std::string>(), "removed");
    EXPECT_EQ(removedMap["medium"].as<std::string>(), "dram");
    EXPECT_EQ(removedMap["backend_id"].as<std::string>(), "10.0.0.1");
    EXPECT_EQ(removedMap["object_keys"].via.array.ptr[0].as<std::string>(), "llama@tp_rank:0@group:0@499602d2");
    EXPECT_EQ(removedMap["local_service_rank"].as<uint32_t>(), 0u);
}

TEST(MmcKvEventCodecTest, StoredRoundtrip)
{
    const std::string buf = SerializeEventBatch({MakeStored()}, 222ULL, 7);
    msgpack::object_handle oh = msgpack::unpack(buf.data(), buf.size());
    const msgpack::object root = oh.get();

    EXPECT_EQ(root.via.array.ptr[2].as<uint32_t>(), 7u);
    auto map = AsMap(root.via.array.ptr[1].via.array.ptr[0]);
    EXPECT_EQ(map.size(), 17u);
    EXPECT_EQ(map["backend_id"].as<std::string>(), "10.0.0.1");
    EXPECT_EQ(map["object_keys"].via.array.ptr[0].as<std::string>(), "llama@tp_rank:0@group:0@499602d2");
}

// emitHashAsInt=true：seq_hashes 发整数（截取低 64 位）。
TEST(MmcKvEventCodecTest, HashAsIntEmitsUint64)
{
    const std::string buf = SerializeEventBatch({MakeStored()}, 333ULL, 0, /*emitHashAsInt=*/true);
    msgpack::object_handle oh = msgpack::unpack(buf.data(), buf.size());
    auto map = AsMap(oh.get().via.array.ptr[1].via.array.ptr[0]);
    EXPECT_EQ(map["seq_hashes"].via.array.ptr[0].as<uint64_t>(), 1234567890ULL);
}

TEST(MmcKvEventCodecTest, ObjectOnlyEventKeepsNativeFieldsWhenHashMissing)
{
    KvEvent event = MakeStored();
    event.objectKeys = {"tenant@model@opaque-key"};
    event.blockHashes.clear();

    const std::string buf = SerializeEventBatch({event}, 444ULL, 9);
    msgpack::object_handle oh = msgpack::unpack(buf.data(), buf.size());
    auto map = AsMap(oh.get().via.array.ptr[1].via.array.ptr[0]);
    EXPECT_EQ(map["object_keys"].via.array.ptr[0].as<std::string>(), "tenant@model@opaque-key");
    EXPECT_EQ(map["local_service_rank"].as<uint32_t>(), 0u);
    EXPECT_EQ(map["seq_hashes"].via.array.size, 0u);
}

TEST(MmcKvEventCodecTest, BigEndianFrame)
{
    const auto be = EncodeBigEndianU64(0x0102030405060708ULL);
    EXPECT_EQ(be[0], 0x01);
    EXPECT_EQ(be[1], 0x02);
    EXPECT_EQ(be[7], 0x08);
}
