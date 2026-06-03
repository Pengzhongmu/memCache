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
#include "kv_event/mmc_kv_event_publisher.h"

#include <chrono>
#include <utility>

#include "kv_event/mmc_kv_event_codec.h"

namespace ock {
namespace mmc {
namespace kv_event {
namespace {

uint64_t CurrentUnixTimeMs()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}

}  // namespace

KvEventPublisher::KvEventPublisher(KvEventConfig config, std::unique_ptr<IKvEventTransport> transport)
    : config_(std::move(config)), transport_(std::move(transport))
{
    enabled_ = config_.enabled && transport_ != nullptr;
    if (config_.maxBatchSize == 0) {
        config_.maxBatchSize = 1;
    }
    if (enabled_) {
        worker_ = std::thread(&KvEventPublisher::WorkerLoop, this);
    }
}

KvEventPublisher::~KvEventPublisher()
{
    if (!enabled_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stop_.store(true);
    }
    queueCv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool KvEventPublisher::IsAcceptingEvents() const
{
    return enabled_ && active_.load(std::memory_order_relaxed);
}

void KvEventPublisher::SetActive(bool active)
{
    active_.store(active, std::memory_order_relaxed);
}

void KvEventPublisher::PublishStored(const std::string &objectKey, const std::string &medium,
                                     const std::string &backendId)
{
    if (!IsAcceptingEvents()) {
        return;
    }
    Enqueue(PendingEvent{KvEventType::STORED, objectKey, medium, backendId});
}

void KvEventPublisher::PublishRemoved(const std::string &objectKey, const std::string &medium,
                                      const std::string &backendId)
{
    if (!IsAcceptingEvents()) {
        return;
    }
    Enqueue(PendingEvent{KvEventType::REMOVED, objectKey, medium, backendId});
}

void KvEventPublisher::PublishCleared(const std::string &medium, const std::string &backendId)
{
    if (!IsAcceptingEvents()) {
        return;
    }
    Enqueue(PendingEvent{KvEventType::CLEARED, std::string(), medium, backendId});
}

KvEventStats KvEventPublisher::GetStats() const
{
    KvEventStats stats;
    stats.publishedBatches = publishedBatches_.load(std::memory_order_relaxed);
    stats.publishedEvents = publishedEvents_.load(std::memory_order_relaxed);
    stats.droppedEvents = droppedEvents_.load(std::memory_order_relaxed);
    stats.skippedUnparsedKeys = skippedUnparsedKeys_.load(std::memory_order_relaxed);
    return stats;
}

void KvEventPublisher::Enqueue(PendingEvent event)
{
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        // 非对称丢弃：软上限仅约束 stored；removed/cleared 必须入队，避免 Router 幽灵缓存。
        if (event.kind == KvEventType::STORED && queue_.size() >= config_.queueCapacity) {
            droppedEvents_.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        queue_.push_back(std::move(event));
    }
    queueCv_.notify_one();
}

void KvEventPublisher::MoveBatchLocked(std::vector<PendingEvent> &batch)
{
    while (!queue_.empty() && batch.size() < config_.maxBatchSize) {
        batch.push_back(std::move(queue_.front()));
        queue_.pop_front();
    }
}

void KvEventPublisher::WorkerLoop()
{
    while (!stop_.load()) {
        std::vector<PendingEvent> batch;
        batch.reserve(config_.maxBatchSize);
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            queueCv_.wait(lock, [this] { return stop_.load() || !queue_.empty(); });
            MoveBatchLocked(batch);
        }
        PublishBatch(batch);
    }

    // 优雅退出：while 循环排空整个队列，确保尾批不丢（不可只 drain 一批）。
    while (true) {
        std::vector<PendingEvent> batch;
        {
            std::lock_guard<std::mutex> lock(queueMutex_);
            if (queue_.empty()) {
                break;
            }
            MoveBatchLocked(batch);
        }
        PublishBatch(batch);
    }
}

uint64_t KvEventPublisher::NextEventId(const std::string &backendId, const std::string &medium)
{
    // 仅 worker 线程访问，无需加锁。每个流 (backend_id, medium) 独立单调递增，
    // 对齐 RFC #1527：消费端按 consecutive event_id 处理同一流的事件。
    // 用 '\x1f'(US, 单元分隔符) 拼接避免不同 (backend,medium) 组合产生歧义碰撞。
    const std::string streamKey = backendId + '\x1f' + medium;
    uint64_t &counter = nextEventIdByStream_[streamKey];
    return counter++;
}

KvEvent KvEventPublisher::BuildEvent(const PendingEvent &pending)
{
    KvEvent event;
    event.type = pending.kind;
    event.timestampMs = CurrentUnixTimeMs();
    event.modelName = config_.modelName;
    event.blockSize = config_.blockSize;
    event.additionalSalt = config_.additionalSalt;
    event.loraName = config_.loraName;
    event.tenantId = config_.tenantId;
    // backend_id 优先用事件携带的逐副本标识；为空时回退到配置的静态 backend_id。
    event.backendId = pending.backendId.empty() ? config_.backendId : pending.backendId;
    event.medium = pending.medium;
    event.dpRank = config_.dpRank;
    return event;
}

void KvEventPublisher::PublishBatch(const std::vector<PendingEvent> &batch)
{
    if (batch.empty()) {
        return;
    }

    std::vector<KvEvent> events;
    events.reserve(batch.size());
    for (const auto &pending : batch) {
        KvEvent event = BuildEvent(pending);
        if (pending.kind != KvEventType::CLEARED) {
            // 取 object_key 末段 block_hash hex 透传；是否截成 u64 由 codec 按 emitHashAsInt 决定。
            const auto blockHash = ExtractBlockHashFromObjectKey(pending.objectKey);
            if (!blockHash.has_value()) {
                skippedUnparsedKeys_.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            event.blockHashes = {blockHash.value()};
        }
        event.eventId = NextEventId(event.backendId, event.medium);
        events.push_back(std::move(event));
    }

    if (events.empty()) {
        return;
    }

    const std::string payload = SerializeEventBatch(events, config_.emitLegacyCompat, CurrentUnixTimeMs(),
                                                     config_.dpRank, config_.emitHashAsInt);
    const uint64_t seq = nextZmqSequence_++;
    if (transport_->Send(seq, payload)) {
        publishedBatches_.fetch_add(1, std::memory_order_relaxed);
        publishedEvents_.fetch_add(events.size(), std::memory_order_relaxed);
    }
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock
