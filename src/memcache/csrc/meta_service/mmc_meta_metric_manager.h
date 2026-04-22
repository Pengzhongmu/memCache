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

#ifndef MMC_META_METRIC_MANAGER_H
#define MMC_META_METRIC_MANAGER_H

#include <cstdint>
#include <stdexcept>

#include "prometheus/simpleapi.h"

namespace ock {
namespace mmc {

enum class RestMetricType : uint8_t {
    QUERY_KEY,
    BATCH_QUERY_KEYS,
    GET_ALL_KEYS,
    GET_ALL_SEGMENTS,
    QUERY_SEGMENT,
};

struct MmcMetaMetricSnapshot {
    uint64_t allocCount{0};
    uint64_t removeCount{0};
    uint64_t getCount{0};
    uint64_t batchGetCount{0};
    uint64_t evictCount{0};
    uint64_t keyCount{0};
    uint64_t queryKeyRequestCount{0};
    uint64_t queryKeyFailureCount{0};
    uint64_t batchQueryKeysRequestCount{0};
    uint64_t batchQueryKeysFailureCount{0};
    uint64_t getAllKeysRequestCount{0};
    uint64_t getAllKeysFailureCount{0};
    uint64_t getAllSegmentsRequestCount{0};
    uint64_t getAllSegmentsFailureCount{0};
    uint64_t querySegmentRequestCount{0};
    uint64_t querySegmentFailureCount{0};
};

class MmcMetaMetricManager {
public:
    static MmcMetaMetricManager &GetInstance()
    {
        static MmcMetaMetricManager staticInstance;
        return staticInstance;
    }

    MmcMetaMetricManager(const MmcMetaMetricManager &) = delete;
    MmcMetaMetricManager &operator=(const MmcMetaMetricManager &) = delete;
    MmcMetaMetricManager(MmcMetaMetricManager &&) = delete;
    MmcMetaMetricManager &operator=(MmcMetaMetricManager &&) = delete;

    MmcMetaMetricSnapshot GetSnapshot() const;

    void IncrementAllocCounter()
    {
        allocCounter_++;
    }
    void IncrementRemoveCounter()
    {
        removeCounter_++;
    }
    void IncrementGetCounter()
    {
        getCounter_++;
    }
    void IncrementBatchGetCounter()
    {
        batchGetCounter_++;
    }
    void IncrementEvictCounter()
    {
        evictCounter_++;
    }
    void SetKeyCount(const size_t count)
    {
        keyCountGauge_ = static_cast<int64_t>(count);
    }

    void IncrementRequestCounter(RestMetricType type);

    void IncrementFailureCounter(RestMetricType type);

private:
    MmcMetaMetricManager();
    ~MmcMetaMetricManager() = default;

    prometheus::simpleapi::counter_metric_t allocCounter_;
    prometheus::simpleapi::counter_metric_t removeCounter_;
    prometheus::simpleapi::counter_metric_t getCounter_;
    prometheus::simpleapi::counter_metric_t batchGetCounter_;
    prometheus::simpleapi::counter_metric_t evictCounter_;
    prometheus::simpleapi::gauge_metric_t keyCountGauge_;
    prometheus::simpleapi::counter_metric_t queryKeyRequestCounter_;
    prometheus::simpleapi::counter_metric_t queryKeyFailureCounter_;
    prometheus::simpleapi::counter_metric_t batchQueryKeysRequestCounter_;
    prometheus::simpleapi::counter_metric_t batchQueryKeysFailureCounter_;
    prometheus::simpleapi::counter_metric_t getAllKeysRequestCounter_;
    prometheus::simpleapi::counter_metric_t getAllKeysFailureCounter_;
    prometheus::simpleapi::counter_metric_t getAllSegmentsRequestCounter_;
    prometheus::simpleapi::counter_metric_t getAllSegmentsFailureCounter_;
    prometheus::simpleapi::counter_metric_t querySegmentRequestCounter_;
    prometheus::simpleapi::counter_metric_t querySegmentFailureCounter_;
};

} // namespace mmc
} // namespace ock

#endif
