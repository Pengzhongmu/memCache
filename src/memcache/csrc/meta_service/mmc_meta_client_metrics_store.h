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

#include "mmc_msg_client_meta.h"

namespace ock {
namespace mmc {

// 线程安全的 Client 指标存储，RPC 上报后存入，Prometheus拉取时返回并立即清空，保证每次scrape拿到最新数据
class MmcMetaClientMetricsStore {
public:
    static MmcMetaClientMetricsStore &GetInstance()
    {
        static MmcMetaClientMetricsStore instance;
        return instance;
    }

    void UpdateMetrics(uint32_t rankId, const PerClientMetrics &metrics)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        metricsMap_[rankId] = metrics;
    }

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
