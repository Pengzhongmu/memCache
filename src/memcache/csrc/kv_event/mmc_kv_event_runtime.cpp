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
#include "kv_event/mmc_kv_event_runtime.h"

#include "mmc_logger.h"

#ifdef MMC_ENABLE_KV_EVENTS
#include "kv_event/mmc_kv_event_config.h"
#include "kv_event/mmc_kv_event_meta_adapter.h"
#include "kv_event/mmc_kv_event_zmq_transport.h"
#endif

namespace ock {
namespace mmc {

#ifdef MMC_ENABLE_KV_EVENTS
struct MmcKvEventRuntime::Impl {
    std::unique_ptr<kv_event::KvEventPublisher> publisher;
    std::unique_ptr<kv_event::KvEventMetaAdapter> adapter;
    std::function<std::string(uint32_t)> backendIdResolver;
};
#else
struct MmcKvEventRuntime::Impl {};
#endif

MmcKvEventRuntime::MmcKvEventRuntime() = default;
MmcKvEventRuntime::~MmcKvEventRuntime() = default;
MmcKvEventRuntime::MmcKvEventRuntime(MmcKvEventRuntime &&) noexcept = default;
MmcKvEventRuntime &MmcKvEventRuntime::operator=(MmcKvEventRuntime &&) noexcept = default;

void MmcKvEventRuntime::Start(const mmc_meta_service_config_t &options,
                              std::function<std::string(uint32_t)> backendIdResolver)
{
#ifdef MMC_ENABLE_KV_EVENTS
    kv_event::KvEventConfig kvConfig = kv_event::BuildKvEventConfig(options);
    if (!kvConfig.enabled) {
        return;
    }
    impl_ = std::make_unique<Impl>();
    impl_->backendIdResolver = std::move(backendIdResolver);
    auto transport = kv_event::MakeZmqPubTransport(kvConfig);
    impl_->publisher = std::make_unique<kv_event::KvEventPublisher>(kvConfig, std::move(transport));
    impl_->publisher->SetActive(!options.haEnable);
    impl_->adapter =
        std::make_unique<kv_event::KvEventMetaAdapter>(impl_->publisher.get(), impl_->backendIdResolver);
    MMC_LOG_INFO("kv_events publisher created, enabled=" << impl_->publisher->Enabled()
                                                        << " ha=" << options.haEnable);
#else
    (void)options;
#endif
}

void MmcKvEventRuntime::PublishCleared(uint32_t rank)
{
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->publisher != nullptr) {
        const std::string backendId = impl_->backendIdResolver ? impl_->backendIdResolver(rank) : std::string();
        impl_->publisher->PublishCleared(backendId);
    }
#else
    (void)rank;
#endif
}

void MmcKvEventRuntime::Shutdown()
{
#ifdef MMC_ENABLE_KV_EVENTS
    impl_.reset();
#endif
}

void MmcKvEventRuntime::SetPublishActive(bool active)
{
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->publisher != nullptr) {
        impl_->publisher->SetActive(active);
    }
#else
    (void)active;
#endif
}

void MmcKvEventRuntime::OnMetaStored(const std::string &key, uint32_t rank, uint16_t mediaType)
{
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->adapter != nullptr) {
        impl_->adapter->Stored(key, rank, mediaType);
    }
#else
    (void)key;
    (void)rank;
    (void)mediaType;
#endif
}

void MmcKvEventRuntime::OnMetaRemoved(const std::string &key, uint32_t rank, uint16_t mediaType)
{
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->adapter != nullptr) {
        impl_->adapter->Removed(key, rank, mediaType);
    }
#else
    (void)key;
    (void)rank;
    (void)mediaType;
#endif
}

bool MmcKvEventRuntime::Enabled() const
{
#ifdef MMC_ENABLE_KV_EVENTS
    return impl_ != nullptr && impl_->publisher != nullptr && impl_->publisher->Enabled();
#else
    return false;
#endif
}

MmcKvEventStats MmcKvEventRuntime::GetStats() const
{
    MmcKvEventStats stats;
#ifdef MMC_ENABLE_KV_EVENTS
    if (impl_ != nullptr && impl_->publisher != nullptr) {
        const kv_event::KvEventStats kvStats = impl_->publisher->GetStats();
        stats.publishedBatches = kvStats.publishedBatches;
        stats.publishedEvents = kvStats.publishedEvents;
        stats.publishedStoredEvents = kvStats.publishedStoredEvents;
        stats.publishedRemovedEvents = kvStats.publishedRemovedEvents;
        stats.publishedClearedEvents = kvStats.publishedClearedEvents;
        stats.publishedHbmEvents = kvStats.publishedHbmEvents;
        stats.publishedDramEvents = kvStats.publishedDramEvents;
        stats.publishedSsdEvents = kvStats.publishedSsdEvents;
        stats.publishedUnknownMediumEvents = kvStats.publishedUnknownMediumEvents;
        stats.droppedEvents = kvStats.droppedEvents;
        stats.droppedStoredEvents = kvStats.droppedStoredEvents;
        stats.droppedHighPriorityEvents = kvStats.droppedHighPriorityEvents;
        stats.skippedUnparsedKeys = kvStats.skippedUnparsedKeys;
        stats.queueSize = kvStats.queueSize;
        stats.queueCapacity = kvStats.queueCapacity;
        stats.lastSequence = kvStats.lastSequence;
        stats.publisherActive = kvStats.publisherActive;
        stats.snapshotRequired = kvStats.snapshotRequired;
    }
#endif
    return stats;
}

} // namespace mmc
} // namespace ock
