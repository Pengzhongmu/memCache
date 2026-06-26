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

#include <utility>

namespace ock {
namespace mmc {
namespace kv_event {

KvEventMetaAdapter::KvEventMetaAdapter(KvEventPublisher *publisher,
                                       std::function<std::string(uint32_t)> backendIdResolver)
    : publisher_(publisher), backendIdResolver_(std::move(backendIdResolver))
{}

std::string KvEventMetaAdapter::ResolveBackendId(uint32_t rank) const
{
    if (backendIdResolver_) {
        return backendIdResolver_(rank);
    }
    return std::string();
}

std::string KvEventMediumName(uint16_t mediaType)
{
    switch (static_cast<MediaType>(mediaType)) {
        case MEDIA_HBM:
            return "xpu";
        case MEDIA_DRAM:
            return "cpu";
        case MEDIA_SSD:
            return "disk";
        default:
            return std::string();
    }
}

void KvEventMetaAdapter::Stored(const std::string &key, uint32_t rank, uint16_t mediaType)
{
    if (publisher_ == nullptr) {
        return;
    }
    publisher_->PublishStored(key, KvEventMediumName(mediaType), ResolveBackendId(rank));
}

void KvEventMetaAdapter::Removed(const std::string &key, uint32_t rank, uint16_t mediaType)
{
    if (publisher_ == nullptr) {
        return;
    }
    publisher_->PublishRemoved(key, KvEventMediumName(mediaType), ResolveBackendId(rank));
}

} // namespace kv_event
} // namespace mmc
} // namespace ock
