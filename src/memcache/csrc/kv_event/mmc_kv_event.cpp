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
#include "kv_event/mmc_kv_event.h"

#include <cstddef>

namespace ock {
namespace mmc {
namespace kv_event {

const char *KvEventTypeName(KvEventType type)
{
    switch (type) {
        case KvEventType::STORED:
            return "stored";
        case KvEventType::REMOVED:
            return "removed";
        case KvEventType::CLEARED:
            return "cleared";
        default:
            return "unknown";
    }
}

std::optional<std::string> ExtractBlockHashFromObjectKey(const std::string &objectKey)
{
    if (objectKey.empty()) {
        return std::nullopt;
    }
    // Phase 1 compatibility path: infer block_hash from the trailing object-key
    // segment. Long-term this should be supplied explicitly by the writer.
    const auto pos = objectKey.rfind('@');
    std::string tail = (pos == std::string::npos) ? objectKey : objectKey.substr(pos + 1);
    if (tail.size() >= 2 && tail[0] == '0' && (tail[1] == 'x' || tail[1] == 'X')) {
        tail = tail.substr(2);
    }
    if (tail.empty() || tail.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
        return std::nullopt;
    }
    return tail;
}

std::optional<uint64_t> BlockHashHexToU64(const std::string &hashHex)
{
    std::string hex = hashHex;
    if (hex.size() >= 2 && hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) {
        hex = hex.substr(2);
    }
    if (hex.empty() || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
        return std::nullopt;
    }
    const std::size_t kU64HexLen = 16;
    if (hex.size() > kU64HexLen) {
        hex = hex.substr(hex.size() - kU64HexLen);
    }
    const int hexBase = 16;
    try {
        return std::stoull(hex, nullptr, hexBase);
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

std::optional<uint64_t> ParseSeqHashFromObjectKey(const std::string &objectKey)
{
    const auto hex = ExtractBlockHashFromObjectKey(objectKey);
    if (!hex.has_value()) {
        return std::nullopt;
    }
    return BlockHashHexToU64(hex.value());
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock
