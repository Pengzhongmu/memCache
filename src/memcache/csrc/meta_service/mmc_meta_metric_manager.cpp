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

#include "mmc_meta_metric_manager.h"

namespace prometheus {
namespace simpleapi {
auto registry_ptr = std::make_shared<Registry>();
Registry &registry = *registry_ptr;
} // namespace simpleapi
} // namespace prometheus

namespace ock {
namespace mmc {

MmcMetaMetricManager::MmcMetaMetricManager()
    : allocCounter_("memcache_alloc_operations_total", "Total number of allocation operations"),
      removeCounter_("memcache_remove_operations_total", "Total number of remove operations"),
      getCounter_("memcache_get_operations_total", "Total number of get operations"),
      batchGetCounter_("memcache_batch_get_operations_total", "Total number of batch get operations"),
      evictCounter_("memcache_evict_operations_total", "Total number of eviction operations"),
      keyCountGauge_("memcache_stored_keys", "Current number of stored keys"),
      queryKeyRequestCounter_("memcache_query_key_requests_total", "Total number of query_key requests"),
      queryKeyFailureCounter_("memcache_query_key_failures_total", "Total number of query_key failures"),
      batchQueryKeysRequestCounter_("memcache_batch_query_keys_requests_total",
                                    "Total number of batch_query_keys requests"),
      batchQueryKeysFailureCounter_("memcache_batch_query_keys_failures_total",
                                    "Total number of batch_query_keys failures"),
      getAllKeysRequestCounter_("memcache_get_all_keys_requests_total", "Total number of get_all_keys requests"),
      getAllKeysFailureCounter_("memcache_get_all_keys_failures_total", "Total number of get_all_keys failures"),
      getAllSegmentsRequestCounter_("memcache_get_all_segments_requests_total",
                                    "Total number of get_all_segments requests"),
      getAllSegmentsFailureCounter_("memcache_get_all_segments_failures_total",
                                    "Total number of get_all_segments failures"),
      querySegmentRequestCounter_("memcache_query_segment_requests_total", "Total number of query_segment requests"),
      querySegmentFailureCounter_("memcache_query_segment_failures_total", "Total number of query_segment failures")
{}

MmcMetaMetricSnapshot MmcMetaMetricManager::GetSnapshot() const
{
    MmcMetaMetricSnapshot snapshot;
    snapshot.allocCount = static_cast<uint64_t>(allocCounter_.value());
    snapshot.removeCount = static_cast<uint64_t>(removeCounter_.value());
    snapshot.getCount = static_cast<uint64_t>(getCounter_.value());
    snapshot.batchGetCount = static_cast<uint64_t>(batchGetCounter_.value());
    snapshot.evictCount = static_cast<uint64_t>(evictCounter_.value());
    snapshot.keyCount = static_cast<uint64_t>(keyCountGauge_.value());
    snapshot.queryKeyRequestCount = static_cast<uint64_t>(queryKeyRequestCounter_.value());
    snapshot.queryKeyFailureCount = static_cast<uint64_t>(queryKeyFailureCounter_.value());
    snapshot.batchQueryKeysRequestCount = static_cast<uint64_t>(batchQueryKeysRequestCounter_.value());
    snapshot.batchQueryKeysFailureCount = static_cast<uint64_t>(batchQueryKeysFailureCounter_.value());
    snapshot.getAllKeysRequestCount = static_cast<uint64_t>(getAllKeysRequestCounter_.value());
    snapshot.getAllKeysFailureCount = static_cast<uint64_t>(getAllKeysFailureCounter_.value());
    snapshot.getAllSegmentsRequestCount = static_cast<uint64_t>(getAllSegmentsRequestCounter_.value());
    snapshot.getAllSegmentsFailureCount = static_cast<uint64_t>(getAllSegmentsFailureCounter_.value());
    snapshot.querySegmentRequestCount = static_cast<uint64_t>(querySegmentRequestCounter_.value());
    snapshot.querySegmentFailureCount = static_cast<uint64_t>(querySegmentFailureCounter_.value());
    return snapshot;
}

void MmcMetaMetricManager::IncrementRequestCounter(RestMetricType type)
{
    switch (type) {
        case RestMetricType::QUERY_KEY:
            queryKeyRequestCounter_++;
            return;
        case RestMetricType::BATCH_QUERY_KEYS:
            batchQueryKeysRequestCounter_++;
            return;
        case RestMetricType::GET_ALL_KEYS:
            getAllKeysRequestCounter_++;
            return;
        case RestMetricType::GET_ALL_SEGMENTS:
            getAllSegmentsRequestCounter_++;
            return;
        case RestMetricType::QUERY_SEGMENT:
            querySegmentRequestCounter_++;
            return;
        default:
            return;
    }
}

void MmcMetaMetricManager::IncrementFailureCounter(RestMetricType type)
{
    switch (type) {
        case RestMetricType::QUERY_KEY:
            queryKeyFailureCounter_++;
            return;
        case RestMetricType::BATCH_QUERY_KEYS:
            batchQueryKeysFailureCounter_++;
            return;
        case RestMetricType::GET_ALL_KEYS:
            getAllKeysFailureCounter_++;
            return;
        case RestMetricType::GET_ALL_SEGMENTS:
            getAllSegmentsFailureCounter_++;
            return;
        case RestMetricType::QUERY_SEGMENT:
            querySegmentFailureCounter_++;
            return;
        default:
            return;
    }
}

} // namespace mmc
} // namespace ock
