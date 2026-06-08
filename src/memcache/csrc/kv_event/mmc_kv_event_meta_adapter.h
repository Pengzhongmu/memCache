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
#ifndef MEM_FABRIC_MMC_KV_EVENT_META_ADAPTER_H
#define MEM_FABRIC_MMC_KV_EVENT_META_ADAPTER_H

#include <cstdint>
#include <string>

#include "mmc_meta_change_observer.h"

namespace ock {
namespace mmc {
namespace kv_event {

class KvEventPublisher;

class KvEventMetaAdapter : public IMmcMetaChangeObserver {
public:
    explicit KvEventMetaAdapter(KvEventPublisher *publisher) : publisher_(publisher) {}

    void OnStored(const std::string &key, uint32_t rank, uint16_t mediaType) override;
    void OnRemoved(const std::string &key, uint32_t rank, uint16_t mediaType) override;

private:
    KvEventPublisher *publisher_{nullptr};
};

std::string KvEventMediumName(uint16_t mediaType);

} // namespace kv_event
} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MMC_KV_EVENT_META_ADAPTER_H
