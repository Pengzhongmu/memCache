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
#ifndef MEM_FABRIC_MMC_KV_EVENT_CODEC_H
#define MEM_FABRIC_MMC_KV_EVENT_CODEC_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "kv_event/mmc_kv_event.h"

namespace ock {
namespace mmc {
namespace kv_event {

/**
 * 将一批事件序列化为 RFC #1527 / vLLM 兼容的 msgpack payload：
 *   [timestamp_ms, [event_map, ...], dp_rank]
 * 每个 event_map 的 pack_map(size) 由 CountEventMapFields 计算，与实际打包字段共用
 * EmitEventMapFields，size 与字段数恒一致（规避 Mooncake PR #2214 的 map-size 缺陷）。
 *
 * @return msgpack 二进制字节串。
 */
std::string SerializeEventBatch(const std::vector<KvEvent> &events, bool emitLegacyCompat,
                                uint64_t batchTimestampMs, uint32_t dpRank);

/**
 * 将 u64 序列号编码为 8 字节大端（ZMQ 序列号帧），使用标准 htobe64，
 * 规避 Mooncake 手写位移在大小端架构上的兼容性问题。
 */
std::array<uint8_t, sizeof(uint64_t)> EncodeBigEndianU64(uint64_t value);

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock

#endif  // MEM_FABRIC_MMC_KV_EVENT_CODEC_H
