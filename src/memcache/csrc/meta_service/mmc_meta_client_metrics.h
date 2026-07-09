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

#ifndef MMC_META_CLIENT_METRICS_H
#define MMC_META_CLIENT_METRICS_H

#include <cstdint>
#include <ctime>
#include <mutex>
#include <unordered_map>

namespace ock {
namespace mmc {

constexpr int64_t CLIENT_METRICS_TTL_SEC = 90;  // 3x 上报周期, 超时未更新则清理

// ============================================================================
// PerClientMetrics: 单个 Client 上报的实时指标快照
// ============================================================================
struct PerClientMetrics {
    uint32_t rankId_{0};
    int64_t lastUpdateTimeSec_{0};  // 最后一次上报时间戳 (秒), 用于 TTL 过期清理

    // --- Swap 带宽 (B/s, Client 侧已计算速率) ---
    uint64_t putBandwidthBps_{0};
    uint64_t getBandwidthBps_{0};

    // --- 传输延时 (us) - Put Sync ---
    double putSyncP50_{0.0};
    double putSyncP99_{0.0};
    double putSyncP999_{0.0};
    double putSyncAvg_{0.0};
    double putSyncMax_{0.0};

    // --- 传输延时 (us) - Put Wait ---
    double putWaitP50_{0.0};
    double putWaitP99_{0.0};
    double putWaitP999_{0.0};
    double putWaitAvg_{0.0};
    double putWaitMax_{0.0};

    // --- 传输延时 (us) - Get Sync ---
    double getSyncP50_{0.0};
    double getSyncP99_{0.0};
    double getSyncP999_{0.0};
    double getSyncAvg_{0.0};
    double getSyncMax_{0.0};

    // --- 传输延时 (us) - Get Wait ---
    double getWaitP50_{0.0};
    double getWaitP99_{0.0};
    double getWaitP999_{0.0};
    double getWaitAvg_{0.0};
    double getWaitMax_{0.0};

    // --- BM 拷贝延时 (us) - Put ---
    double putBmCopyP50_{0.0};
    double putBmCopyP99_{0.0};
    double putBmCopyP999_{0.0};
    double putBmCopyAvg_{0.0};
    double putBmCopyMax_{0.0};

    // --- BM 拷贝延时 (us) - Get ---
    double getBmCopyP50_{0.0};
    double getBmCopyP99_{0.0};
    double getBmCopyP999_{0.0};
    double getBmCopyAvg_{0.0};
    double getBmCopyMax_{0.0};

    // --- Batch 传输大小 (bytes) - Put ---
    double putSizeP50_{0.0};
    double putSizeP99_{0.0};
    double putSizeP999_{0.0};
    double putSizeAvg_{0.0};
    double putSizeMax_{0.0};

    // --- Batch 传输大小 (bytes) - Get ---
    double getSizeP50_{0.0};
    double getSizeP99_{0.0};
    double getSizeP999_{0.0};
    double getSizeAvg_{0.0};
    double getSizeMax_{0.0};
};

// ============================================================================
// MmcMetaClientMetricsStore: 线程安全的 Client 指标存储 (单例)
// ============================================================================
// 由 MetaNetServer::HandleReportMetrics 写入。
// 由 MmcRestApiFacade::BuildPtracerParsedMetrics 读取。
// 定期清理断连 Client 的数据 (由 MetaNetServer::HandleLinkBroken 触发)。
class MmcMetaClientMetricsStore {
public:
    static MmcMetaClientMetricsStore &GetInstance()
    {
        static MmcMetaClientMetricsStore instance;
        return instance;
    }

    // 更新指定 rank 的指标快照 (同时记录更新时间用于 TTL)
    void UpdateMetrics(uint32_t rankId, const PerClientMetrics &metrics)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto entry = metrics;
        entry.lastUpdateTimeSec_ = static_cast<int64_t>(std::time(nullptr));
        metricsMap_[rankId] = entry;
    }

    // 获取所有 rank 的指标快照 (返回拷贝，调用方无需持有锁)
    // 同时清理超过 TTL 未更新的过期条目
    std::unordered_map<uint32_t, PerClientMetrics> GetAllMetrics()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto now = static_cast<int64_t>(std::time(nullptr));
        // 清理过期条目 (超过 TTL 未更新的断连 client)
        for (auto it = metricsMap_.begin(); it != metricsMap_.end();) {
            if (now - it->second.lastUpdateTimeSec_ > CLIENT_METRICS_TTL_SEC) {
                it = metricsMap_.erase(it);
            } else {
                ++it;
            }
        }
        return metricsMap_;
    }

    // 获取指定 rank 的指标
    PerClientMetrics GetMetrics(uint32_t rankId) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = metricsMap_.find(rankId);
        if (it != metricsMap_.end()) {
            return it->second;
        }
        return PerClientMetrics{};
    }

    // 清理断连 Client 的数据
    void RemoveMetrics(uint32_t rankId)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        metricsMap_.erase(rankId);
    }

    // 清空所有指标
    void Clear()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        metricsMap_.clear();
    }

private:
    MmcMetaClientMetricsStore() = default;
    ~MmcMetaClientMetricsStore() = default;
    MmcMetaClientMetricsStore(const MmcMetaClientMetricsStore &) = delete;
    MmcMetaClientMetricsStore &operator=(const MmcMetaClientMetricsStore &) = delete;

    mutable std::mutex mutex_;
    std::unordered_map<uint32_t, PerClientMetrics> metricsMap_;
};

} // namespace mmc
} // namespace ock

#endif // MMC_META_CLIENT_METRICS_H
