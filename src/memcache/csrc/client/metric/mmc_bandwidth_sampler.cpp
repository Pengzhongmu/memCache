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

#include "mmc_bandwidth_sampler.h"

namespace ock {
namespace mmc {

constexpr double MSEC_PER_SEC = 1000.0;

// TLS percentile (adapted from memfabric ptracer)

TlsPercentile *MmcBandwidthSampler::GetTlsPct() const
{
    struct RegistryEntry {
        TlsPercentile *data;
        const MmcBandwidthSampler *owner;
    };
    struct Registry {
        std::unordered_map<const MmcBandwidthSampler *, RegistryEntry> entries;
    };
    static thread_local Registry registry;

    auto it = registry.entries.find(this);
    if (it != registry.entries.end()) {
        return it->second.data;
    }

    auto *data = new TlsPercentile();
    registry.entries[this] = {data, this};

    std::lock_guard<std::mutex> guard(mutex_);
    tlsEntries_.push_back({data, nullptr});
    return data;
}

void MmcBandwidthSampler::FlushTlsToGlobal(TlsPercentile *tls) const
{
    std::lock_guard<std::mutex> guard(mutex_);
    global_.MergeFromTls(*tls);
    tls->Clear();
}

CombinedPercentile MmcBandwidthSampler::FlushAllToGlobal() const
{
    std::lock_guard<std::mutex> guard(mutex_);
    for (auto &entry : tlsEntries_) {
        if (entry.pct) {
            global_.MergeFromTls(*entry.pct);
            entry.pct->Clear();
        }
    }
    CombinedPercentile result;
    result.MergeFromAny(global_);
    global_.Clear();
    return result;
}

// Thread-local max latency

int64_t *MmcBandwidthSampler::GetTlsMax() const
{
    struct RegistryEntry {
        int64_t *data;
        const MmcBandwidthSampler *owner;
    };
    struct Registry {
        std::unordered_map<const MmcBandwidthSampler *, RegistryEntry> entries;
    };
    static thread_local Registry registry;

    auto it = registry.entries.find(this);
    if (it != registry.entries.end()) {
        return it->second.data;
    }

    auto *data = new int64_t(0);
    registry.entries[this] = {data, this};

    std::lock_guard<std::mutex> guard(mutex_);
    for (auto &entry : tlsEntries_) {
        if (entry.max == nullptr) {
            entry.max = data;
            break;
        }
    }
    return data;
}

int64_t MmcBandwidthSampler::SnapshotAndResetMax() const
{
    std::lock_guard<std::mutex> guard(mutex_);
    int64_t result = globalMax_;
    for (auto &entry : tlsEntries_) {
        if (entry.max && *entry.max > result) {
            result = *entry.max;
        }
        if (entry.max) {
            *entry.max = 0;
        }
    }
    globalMax_ = 0;
    return result;
}

// Hot path — lock-free

void MmcBandwidthSampler::Record(uint64_t bytes, uint64_t durationMs)
{
    totalBytes_.fetch_add(bytes, std::memory_order_relaxed);
    totalDurationMs_.fetch_add(durationMs, std::memory_order_relaxed);
    sampleCount_.fetch_add(1, std::memory_order_relaxed);
    cumTotalBytes_.fetch_add(bytes, std::memory_order_relaxed);
    cumTotalDurationMs_.fetch_add(durationMs, std::memory_order_relaxed);

    int64_t dur = static_cast<int64_t>(durationMs);

    int64_t *tlsMax = GetTlsMax();
    if (dur > *tlsMax) {
        *tlsMax = dur;
    }

    TlsPercentile *tlsPct = GetTlsPct();
    if (tlsPct->Full()) {
        FlushTlsToGlobal(tlsPct);
    }
    tlsPct->AddValue64(dur);
}

// Cold path — periodic collect / reset

void MmcBandwidthSampler::Collect(BandwidthMetricData &out) const
{
    out.totalBytes = totalBytes_.load(std::memory_order_relaxed);
    out.totalDurationMs = totalDurationMs_.load(std::memory_order_relaxed);
    out.cumTotalBytes = cumTotalBytes_.load(std::memory_order_relaxed);
    out.cumTotalDurationMs = cumTotalDurationMs_.load(std::memory_order_relaxed);
    uint64_t totalCount = sampleCount_.load(std::memory_order_relaxed);

    CombinedPercentile combined = FlushAllToGlobal();

    out.latencyP50 = static_cast<double>(combined.GetPercentile(0.50)) / MSEC_PER_SEC;
    out.latencyP90 = static_cast<double>(combined.GetPercentile(0.90)) / MSEC_PER_SEC;
    out.latencyP99 = static_cast<double>(combined.GetPercentile(0.99)) / MSEC_PER_SEC;

    if (totalCount > 0) {
        out.latencyAve = static_cast<double>(out.totalDurationMs)
                       / static_cast<double>(totalCount) / MSEC_PER_SEC;
    }

    if (out.totalDurationMs > 0) {
        out.bytesPerSec = static_cast<double>(out.totalBytes) * MSEC_PER_SEC
                        / static_cast<double>(out.totalDurationMs);
    }
}

void MmcBandwidthSampler::Reset()
{
    totalBytes_.store(0, std::memory_order_relaxed);
    totalDurationMs_.store(0, std::memory_order_relaxed);
    sampleCount_.store(0, std::memory_order_relaxed);

    (void)SnapshotAndResetMax();
}

} // namespace mmc
} // namespace ock
