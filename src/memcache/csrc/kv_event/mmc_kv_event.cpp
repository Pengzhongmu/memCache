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

const char *KvEventLegacyTypeName(KvEventType type)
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

std::optional<uint64_t> ParseSeqHashFromObjectKey(const std::string &objectKey)
{
    if (objectKey.empty()) {
        return std::nullopt;
    }

    // 当前对齐 Mooncake：整串必须是单个十进制或 0x 前缀十六进制 u64。
    // composite key 的切分规则为遗留项，后续在此替换（见头文件说明）。
    const int hexBase = 16;
    const int decBase = 10;
    try {
        std::size_t idx = 0;
        const bool isHex = objectKey.size() >= 2 && objectKey[0] == '0' &&
                           (objectKey[1] == 'x' || objectKey[1] == 'X');
        const uint64_t value = std::stoull(objectKey, &idx, isHex ? hexBase : decBase);
        if (idx == objectKey.size()) {
            return value;
        }
    } catch (const std::exception &) {
        return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock
