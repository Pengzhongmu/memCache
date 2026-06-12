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
#include "kv_event/mmc_kv_event_meta_adapter.h"

#include "kv_event/mmc_kv_event_publisher.h"
#include "mmc_types.h"

namespace ock {
namespace mmc {
namespace kv_event {

std::string KvEventMediumName(uint16_t mediaType)
{
    switch (static_cast<MediaType>(mediaType)) {
        case MEDIA_HBM:
            return "hbm";
        case MEDIA_DRAM:
            return "dram";
        case MEDIA_SSD:
            return "ssd";
        default:
            return std::string();
    }
}

void KvEventMetaAdapter::Stored(const std::string &key, uint32_t rank, uint16_t mediaType)
{
    if (publisher_ == nullptr) {
        return;
    }
    // MemCache emits storage-locality events from meta state changes. rank is the
    // owning LocalService/storage rank, not a vLLM compute dp rank.
    publisher_->PublishStored(key, KvEventMediumName(mediaType), rank);
}

void KvEventMetaAdapter::Removed(const std::string &key, uint32_t rank, uint16_t mediaType)
{
    if (publisher_ == nullptr) {
        return;
    }
    publisher_->PublishRemoved(key, KvEventMediumName(mediaType), rank);
}

} // namespace kv_event
} // namespace mmc
} // namespace ock
