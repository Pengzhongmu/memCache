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
#ifndef MEM_FABRIC_MMC_KV_EVENT_PUBLISHER_H
#define MEM_FABRIC_MMC_KV_EVENT_PUBLISHER_H

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "kv_event/mmc_kv_event.h"
#include "kv_event/mmc_kv_event_sink.h"

namespace ock {
namespace mmc {
namespace kv_event {

// RFC #1527 发布者配置。envelope 维度多为静态值（存储层无 token/adapter 上下文）。
struct KvEventConfig {
    bool enabled{false};
    std::string bindEndpoint;          // ZMQ PUB bind 地址，如 "tcp://0.0.0.0:5557"
    std::string modelName;             // 空 -> 事件中为 nil
    std::string backendId;             // 缓存属主标识，如 "npu-0"（rankId+deviceId）
    std::string tenantId{"default"};
    std::string additionalSalt;
    std::string loraName;              // 存储层无 adapter 上下文，通常为空
    std::optional<uint32_t> blockSize;
    uint32_t dpRank{0};
    bool emitLegacyCompat{true};       // 同时发 vLLM/SGLang 旧字段名
    bool emitHashAsInt{true};          // 默认发低64位整数(对齐 vLLM VLLM_KV_EVENTS_USE_INT_BLOCK_HASHES=1)；false 发完整 hex
    uint32_t queueCapacity{65536};     // 软上限：仅对 stored 生效（见下）
    uint32_t maxBatchSize{64};         // 单次批量发送的最大事件数
};

// 发布运行时统计。
struct KvEventStats {
    uint64_t publishedBatches{0};
    uint64_t publishedEvents{0};
    uint64_t droppedEvents{0};         // 队列满时丢弃的 stored 事件数
    uint64_t skippedUnparsedKeys{0};   // object_key 无法解析为 seq_hash 的事件数
};

// 传输抽象：便于用 fake transport 单测队列/丢弃/drain 逻辑，与 ZMQ 解耦。
class IKvEventTransport {
public:
    virtual ~IKvEventTransport() = default;
    // 发送一帧已 msgpack 序列化的批量 payload；seq 为单调递增的传输层序列号。
    // 返回是否发送成功。
    virtual bool Send(uint64_t seq, const std::string &payload) = 0;
};

/**
 * 标准化 KV Cache 事件发布者（RFC #1527）。
 *
 * 设计要点：
 *  - 后台 worker 使用 condition_variable::wait(lock, pred) 阻塞挂起，不轮询；
 *  - 非对称丢弃：队列满时仅丢 stored（丢失一次命中，安全），removed/cleared 不丢
 *    （丢弃会让 Router 出现指向已释放内存的“幽灵缓存”）；
 *  - 优雅退出用 while 循环排空整个队列，不丢尾批；
 *  - event_id 按 (流维度) 单调递增——v1 中除 medium 外维度固定，故按 medium 计数，
 *    保证同一流内 event_id 连续（RFC 要求按 consecutive event_id 处理）。
 *
 * 线程安全：Publish*() 可被多个 MetaManager RPC 线程并发调用（非阻塞入队）。
 *
 * 同时实现 IKvEventSink，使业务侧（MmcMetaManager）只依赖纯接口即可埋点。
 */
class KvEventPublisher : public IKvEventSink {
public:
    KvEventPublisher(KvEventConfig config, std::unique_ptr<IKvEventTransport> transport);
    ~KvEventPublisher() override;

    KvEventPublisher(const KvEventPublisher &) = delete;
    KvEventPublisher &operator=(const KvEventPublisher &) = delete;

    bool Enabled() const { return enabled_; }

    // 非阻塞入队。object_key 在 worker 线程解析为 seq_hash（解析失败计入 skipped）。
    // backendId 为空时回退到配置的静态 backend_id；非空时按 RFC 组合主键
    // (seq_hash, backend_id, medium) 逐副本区分（event_id 流亦按此维度独立递增）。
    void PublishStored(const std::string &objectKey, const std::string &medium,
                       const std::string &backendId = std::string());
    void PublishRemoved(const std::string &objectKey, const std::string &medium,
                        const std::string &backendId = std::string());
    // cleared 为信封事件，无 object_key / seq_hash。
    void PublishCleared(const std::string &medium = std::string(), const std::string &backendId = std::string());

    // IKvEventSink：转发到对应 Publish*()。
    void OnStored(const std::string &objectKey, const std::string &medium, const std::string &backendId) override
    {
        PublishStored(objectKey, medium, backendId);
    }
    void OnRemoved(const std::string &objectKey, const std::string &medium, const std::string &backendId) override
    {
        PublishRemoved(objectKey, medium, backendId);
    }
    void OnCleared() override { PublishCleared(); }

    // 是否活跃发布。HA 下仅 leader 活跃；非活跃时 Publish*() 直接丢弃不入队，
    // 避免多活 MetaService 重复发布。默认活跃。
    void SetActive(bool active);

    KvEventStats GetStats() const;

private:
    struct PendingEvent {
        KvEventType kind;
        std::string objectKey;  // cleared 时为空
        std::string medium;
        std::string backendId;  // 空 -> 回退到 config_.backendId
    };

    bool IsAcceptingEvents() const;  // enabled_ && active_
    void Enqueue(PendingEvent event);
    void WorkerLoop();
    // 在持锁状态下从 queue_ 取出至多 maxBatchSize 个事件到 batch。
    void MoveBatchLocked(std::vector<PendingEvent> &batch);
    void PublishBatch(const std::vector<PendingEvent> &batch);
    KvEvent BuildEvent(const PendingEvent &pending);  // 仅 worker 线程调用
    // event_id 流维度 = (backend_id, medium)，对齐 RFC #1527 组合主键。仅 worker 线程调用。
    uint64_t NextEventId(const std::string &backendId, const std::string &medium);

    KvEventConfig config_;
    std::unique_ptr<IKvEventTransport> transport_;
    bool enabled_{false};

    mutable std::mutex queueMutex_;
    std::deque<PendingEvent> queue_;
    std::condition_variable queueCv_;
    std::thread worker_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> active_{true};  // HA leader 门控；非 leader 置 false

    // 仅 worker 线程访问，无需加锁。key 为 (backend_id, medium) 流标识。
    std::unordered_map<std::string, uint64_t> nextEventIdByStream_;
    uint64_t nextZmqSequence_{1};

    std::atomic<uint64_t> publishedBatches_{0};
    std::atomic<uint64_t> publishedEvents_{0};
    std::atomic<uint64_t> droppedEvents_{0};
    std::atomic<uint64_t> skippedUnparsedKeys_{0};
};

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock

#endif  // MEM_FABRIC_MMC_KV_EVENT_PUBLISHER_H
