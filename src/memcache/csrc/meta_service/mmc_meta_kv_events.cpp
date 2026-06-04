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
#include "mmc_meta_kv_events.h"

#include "mmc_logger.h"
#include "mmc_meta_manager.h"

#ifdef MMC_ENABLE_KV_EVENTS
#include "kv_event/mmc_kv_event_config.h"
#include "kv_event/mmc_kv_event_zmq_transport.h"
#endif

namespace ock {
namespace mmc {

#ifdef MMC_ENABLE_KV_EVENTS
struct MmcMetaKvEvents::Impl {
    std::unique_ptr<kv_event::KvEventPublisher> publisher;
};
#else
struct MmcMetaKvEvents::Impl {};
#endif

MmcMetaKvEvents::MmcMetaKvEvents() = default;
MmcMetaKvEvents::~MmcMetaKvEvents() = default;
MmcMetaKvEvents::MmcMetaKvEvents(MmcMetaKvEvents &&) noexcept = default;
MmcMetaKvEvents &MmcMetaKvEvents::operator=(MmcMetaKvEvents &&) noexcept = default;

void MmcMetaKvEvents::Start(const mmc_meta_service_config_t &options, MmcMetaManager *metaManager)
{
#ifdef MMC_ENABLE_KV_EVENTS
    kv_event::KvEventConfig kvConfig = kv_event::BuildKvEventConfig(options);
    if (!kvConfig.enabled) {
        return;
    }
    impl_ = std::make_unique<Impl>();
    auto transport = kv_event::MakeZmqPubTransport(kvConfig);
    impl_->publisher = std::make_unique<kv_event::KvEventPublisher>(kvConfig, std::move(transport));
    impl_->publisher->SetActive(!options.haEnable);
    if (metaManager != nullptr) {
        metaManager->SetEventSink(impl_->publisher.get(), kvConfig.backendId);
    }
    MMC_LOG_INFO("kv_events publisher created, enabled=" << impl_->publisher->Enabled()
                                                        << " ha=" << options.haEnable);
#else
    (void)options;
    (void)metaManager;
#endif
}

void MmcMetaKvEvents::PublishCleared()
{
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->publisher != nullptr) {
        impl_->publisher->PublishCleared();
    }
#endif
}

void MmcMetaKvEvents::Shutdown(MmcMetaManager *metaManager)
{
#ifdef MMC_ENABLE_KV_EVENTS
    if (metaManager != nullptr) {
        metaManager->SetEventSink(nullptr, std::string());
    }
    impl_.reset();
#else
    (void)metaManager;
#endif
}

void MmcMetaKvEvents::SetPublishActive(bool active)
{
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->publisher != nullptr) {
        impl_->publisher->SetActive(active);
    }
#else
    (void)active;
#endif
}

bool MmcMetaKvEvents::Enabled() const
{
#ifdef MMC_ENABLE_KV_EVENTS
    return impl_ != nullptr && impl_->publisher != nullptr && impl_->publisher->Enabled();
#else
    return false;
#endif
}

MmcKvEventStats MmcMetaKvEvents::GetStats() const
{
    MmcKvEventStats stats;
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->publisher != nullptr) {
        const kv_event::KvEventStats kvStats = impl_->publisher->GetStats();
        stats.publishedBatches = kvStats.publishedBatches;
        stats.publishedEvents = kvStats.publishedEvents;
        stats.droppedEvents = kvStats.droppedEvents;
        stats.skippedUnparsedKeys = kvStats.skippedUnparsedKeys;
    }
#endif
    return stats;
}

} // namespace mmc
} // namespace ock
