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
#ifndef MEM_FABRIC_MMC_META_KV_EVENTS_H
#define MEM_FABRIC_MMC_META_KV_EVENTS_H

#include <cstdint>
#include <memory>

#include "mmc_def.h"

namespace ock {
namespace mmc {

class MmcMetaManager;

struct MmcKvEventStats {
    uint64_t publishedBatches{0};
    uint64_t publishedEvents{0};
    uint64_t droppedEvents{0};
    uint64_t skippedUnparsedKeys{0};
};

class MmcMetaKvEvents {
public:
    MmcMetaKvEvents();
    ~MmcMetaKvEvents();
    MmcMetaKvEvents(MmcMetaKvEvents &&) noexcept;
    MmcMetaKvEvents &operator=(MmcMetaKvEvents &&) noexcept;
    MmcMetaKvEvents(const MmcMetaKvEvents &) = delete;
    MmcMetaKvEvents &operator=(const MmcMetaKvEvents &) = delete;

    void Start(const mmc_meta_service_config_t &options, MmcMetaManager *metaManager);
    void PublishCleared();
    void Shutdown(MmcMetaManager *metaManager);
    void SetPublishActive(bool active);
    bool Enabled() const;
    MmcKvEventStats GetStats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MMC_META_KV_EVENTS_H
