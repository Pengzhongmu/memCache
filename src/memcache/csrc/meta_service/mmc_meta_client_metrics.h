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
#include <mutex>
#include <unordered_map>

namespace ock {
namespace mmc {

// ============================================================================
// PerClientMetrics: 单个 Client 上报的实时指标快照
// ============================================================================
struct PerClientMetrics {
    uint32_t rankId_{0};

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

    // 更新指定 rank 的指标快照
    void UpdateMetrics(uint32_t rankId, const PerClientMetrics &metrics)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        metricsMap_[rankId] = metrics;
    }

    // 获取所有 rank 的指标快照 (返回拷贝，调用方无需持有锁)
    std::unordered_map<uint32_t, PerClientMetrics> GetAllMetrics() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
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
