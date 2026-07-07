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

#ifndef MF_HYBRID_MMC_META_CLIENT_METRICS_H
#define MF_HYBRID_MMC_META_CLIENT_METRICS_H

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>

#include "mmc_common_includes.h"

namespace ock {
namespace mmc {

struct PerClientMetrics {
    uint32_t rankId{0};
    bool alive{true};
    int64_t putBandwidthBps{0};
    int64_t getBandwidthBps{0};
    double putTransferP50Us{0.0};
    double putTransferP99Us{0.0};
    double putTransferP999Us{0.0};
    double putTransferAvgUs{0.0};
    double putTransferMaxUs{0.0};
    double putWaitP50Us{0.0};
    double putWaitP99Us{0.0};
    double putWaitP999Us{0.0};
    double putWaitAvgUs{0.0};
    double putWaitMaxUs{0.0};
    double getTransferP50Us{0.0};
    double getTransferP99Us{0.0};
    double getTransferP999Us{0.0};
    double getTransferAvgUs{0.0};
    double getTransferMaxUs{0.0};
    double getWaitP50Us{0.0};
    double getWaitP99Us{0.0};
    double getWaitP999Us{0.0};
    double getWaitAvgUs{0.0};
    double getWaitMaxUs{0.0};
    uint64_t lastUpdateTimestamp{0};
};

constexpr uint64_t CLIENT_STALE_THRESHOLD_MS = 60000ULL;

class MmcMetaClientMetricsStore {
public:
    void UpdateMetrics(uint32_t rankId, const PerClientMetrics &metrics)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto entry = metrics;
        entry.lastUpdateTimestamp = NowMs();
        clientMetrics_[rankId] = entry;
    }

    void RemoveClient(uint32_t rankId)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        clientMetrics_.erase(rankId);
    }

    void RemoveStaleClients(uint64_t staleThresholdMs = CLIENT_STALE_THRESHOLD_MS)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        uint64_t nowMs = NowMs();
        for (auto it = clientMetrics_.begin(); it != clientMetrics_.end();) {
            if ((nowMs - it->second.lastUpdateTimestamp) > staleThresholdMs) {
                it = clientMetrics_.erase(it);
            } else {
                ++it;
            }
        }
    }

    std::map<uint32_t, PerClientMetrics> GetSnapshot() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return clientMetrics_;
    }

private:
    static uint64_t NowMs()
    {
        auto now = std::chrono::steady_clock::now().time_since_epoch();
        return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
    }

    mutable std::mutex mutex_;
    std::map<uint32_t, PerClientMetrics> clientMetrics_;
};

} // namespace mmc
} // namespace ock

#endif // MF_HYBRID_MMC_META_CLIENT_METRICS_H
