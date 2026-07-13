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

#ifndef MMC_META_CLIENT_METRICS_STORE_H
#define MMC_META_CLIENT_METRICS_STORE_H

#include <mutex>
#include <unordered_map>

namespace ock {
namespace mmc {

// PerClientMetrics: 单个 Client 上报的指标快照
struct PerClientMetrics {
    uint32_t rankId{0};

    // Put 总传输延时 (us)
    double putLatencyP50{0.0};
    double putLatencyP99{0.0};
    double putLatencyP999{0.0};
    double putLatencyAvg{0.0};
    double putLatencyMax{0.0};

    // Get 总传输延时 (us)
    double getLatencyP50{0.0};
    double getLatencyP99{0.0};
    double getLatencyP999{0.0};
    double getLatencyAvg{0.0};
    double getLatencyMax{0.0};

    // Batch 传输大小 (bytes)
    double putSizeP50{0.0};
    double putSizeP99{0.0};
    double putSizeP999{0.0};
    double putSizeAvg{0.0};
    double putSizeMax{0.0};

    double getSizeP50{0.0};
    double getSizeP99{0.0};
    double getSizeP999{0.0};
    double getSizeAvg{0.0};
    double getSizeMax{0.0};
};

// MmcMetaClientMetricsStore: 线程安全的 Client 指标存储 (单例)
// RPC 上报后存入，Prometheus 拉取时返回并立即清空，保证每次 scrape 拿到最新数据。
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

    // 获取所有 rank 的指标快照，并立即清空
    std::unordered_map<uint32_t, PerClientMetrics> GetAllMetrics()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::unordered_map<uint32_t, PerClientMetrics> result;
        result.swap(metricsMap_);
        return result;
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

#endif // MMC_META_CLIENT_METRICS_STORE_H
