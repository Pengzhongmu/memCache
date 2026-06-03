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
#include "kv_event/mmc_kv_event_codec.h"

#include <endian.h>

#include <cstring>

#include <msgpack.hpp>

namespace ock {
namespace mmc {
namespace kv_event {
namespace {

// 将 EmitEventMapFields 的字段写入 msgpack packer。每个方法恰好对应 map 中一个键值对，
// 与 CountingSink 一一对应，故 pack_map(size) 永不与实际字段数不一致。
class MsgpackSink {
public:
    explicit MsgpackSink(msgpack::packer<msgpack::sbuffer> &packer) : packer_(packer) {}

    void U64(const char *key, uint64_t v)
    {
        packer_.pack(key);
        packer_.pack(v);
    }

    void Str(const char *key, const std::string &v)
    {
        packer_.pack(key);
        packer_.pack(v);
    }

    void OptStr(const char *key, const std::string &v)
    {
        packer_.pack(key);
        if (v.empty()) {
            packer_.pack_nil();
        } else {
            packer_.pack(v);
        }
    }

    void OptU32(const char *key, const std::optional<uint32_t> &v)
    {
        packer_.pack(key);
        if (v.has_value()) {
            packer_.pack(v.value());
        } else {
            packer_.pack_nil();
        }
    }

    void NilField(const char *key)
    {
        packer_.pack(key);
        packer_.pack_nil();
    }

    void U64Array(const char *key, const std::vector<uint64_t> &v)
    {
        packer_.pack(key);
        packer_.pack_array(static_cast<uint32_t>(v.size()));
        for (const uint64_t item : v) {
            packer_.pack(item);
        }
    }

    void StrArray(const char *key, const std::vector<std::string> &v)
    {
        packer_.pack(key);
        packer_.pack_array(static_cast<uint32_t>(v.size()));
        for (const auto &item : v) {
            packer_.pack(item);
        }
    }

private:
    msgpack::packer<msgpack::sbuffer> &packer_;
};

}  // namespace

std::string SerializeEventBatch(const std::vector<KvEvent> &events, bool emitLegacyCompat,
                                uint64_t batchTimestampMs, uint32_t dpRank, bool emitHashAsInt)
{
    msgpack::sbuffer buffer;
    msgpack::packer<msgpack::sbuffer> packer(&buffer);

    const uint32_t outerElems = 3;  // [timestamp, [events], dp_rank]
    packer.pack_array(outerElems);
    packer.pack(batchTimestampMs);

    packer.pack_array(static_cast<uint32_t>(events.size()));
    for (const auto &event : events) {
        // pack_map 的 size 与下面打包的字段共用 EmitEventMapFields，二者恒一致。
        const uint32_t fieldCount = CountEventMapFields(event, emitLegacyCompat, emitHashAsInt);
        packer.pack_map(fieldCount);
        MsgpackSink sink(packer);
        EmitEventMapFields(event, emitLegacyCompat, emitHashAsInt, sink);
    }

    packer.pack(dpRank);

    return std::string(buffer.data(), buffer.size());
}

std::array<uint8_t, sizeof(uint64_t)> EncodeBigEndianU64(uint64_t value)
{
    const uint64_t be = htobe64(value);
    std::array<uint8_t, sizeof(uint64_t)> out{};
    std::memcpy(out.data(), &be, sizeof(be));
    return out;
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock
