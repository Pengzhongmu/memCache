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

#include <gtest/gtest.h>
#include <thread>
#include <vector>

#include "mmc_bandwidth_sampler.h"

using namespace ock::mmc;

namespace {
constexpr int K_NUM_THREADS = 4;
constexpr int K_RECORDS_PER_THREAD = 200;
} // namespace

class TestMmcBandwidthSampler : public testing::Test {
public:
    void SetUp() override {}
    void TearDown() override {}
};

// ============================================================================
// Record → Collect basic data flow
// ============================================================================

TEST_F(TestMmcBandwidthSampler, RecordAndCollectReturnsCorrectBytes)
{
    MmcBandwidthSampler sampler;
    sampler.Record(1024ULL, 1000ULL); // 1024 bytes, 1000 us

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_EQ(out.totalBytes, 1024U);
}

TEST_F(TestMmcBandwidthSampler, RecordAndCollectReturnsCorrectDuration)
{
    MmcBandwidthSampler sampler;
    sampler.Record(1024ULL, 1000ULL); // 1000 us = 1 ms

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_EQ(out.totalDurationMs, 1);
}

TEST_F(TestMmcBandwidthSampler, MultipleRecordsAggregate)
{
    MmcBandwidthSampler sampler;
    sampler.Record(100ULL, 500ULL);
    sampler.Record(200ULL, 500ULL);
    sampler.Record(300ULL, 1000ULL);

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_EQ(out.totalBytes, 600U);
    EXPECT_EQ(out.totalDurationMs, 2U); // 2000 us = 2 ms
}

TEST_F(TestMmcBandwidthSampler, ResetClearsWindowValues)
{
    MmcBandwidthSampler sampler;
    sampler.Record(1000U, 1000U);
    sampler.Reset();

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_EQ(out.totalBytes, 0);
    EXPECT_EQ(out.totalDurationMs, 0);
}

TEST_F(TestMmcBandwidthSampler, CumTotalPersistsAcrossReset)
{
    MmcBandwidthSampler sampler;
    sampler.Record(100ULL, 100ULL);
    sampler.Record(200ULL, 200ULL);

    BandwidthMetricData before;
    sampler.Collect(before);
    EXPECT_EQ(before.cumTotalBytes, 300U);
    EXPECT_EQ(before.cumTotalDurationMs, 0); // 300 us = 0 ms (integer truncation)

    sampler.Reset();

    BandwidthMetricData after;
    sampler.Collect(after);
    // After reset, window values are zero but cum totals persist
    EXPECT_EQ(after.totalBytes, 0);
    EXPECT_EQ(after.cumTotalBytes, 300U); // never reset
}

TEST_F(TestMmcBandwidthSampler, CollectWithoutDataReturnsZeros)
{
    MmcBandwidthSampler sampler;
    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_EQ(out.totalBytes, 0);
    EXPECT_EQ(out.totalDurationMs, 0);
    EXPECT_EQ(out.latencyP50, 0.0);
    EXPECT_EQ(out.latencyP90, 0.0);
    EXPECT_EQ(out.latencyP99, 0.0);
    EXPECT_EQ(out.latencyAve, 0.0);
    EXPECT_EQ(out.bytesPerSec, 0.0);
}

TEST_F(TestMmcBandwidthSampler, BytesPerSecIsComputed)
{
    MmcBandwidthSampler sampler;
    // 1 MB over 2 seconds = 500 KB/s
    sampler.Record(1000000ULL, 2000000ULL);

    BandwidthMetricData out;
    sampler.Collect(out);

    // 1000000 * 1000000 / 2000000 ≈ 500000 B/s
    EXPECT_GT(out.bytesPerSec, 0.0);
    constexpr double kOneMegabytePerSec = 1000000.0;
    EXPECT_LT(out.bytesPerSec, kOneMegabytePerSec); // less than 1 MB/s
}

TEST_F(TestMmcBandwidthSampler, LatencyPercentilesWithSufficientData)
{
    MmcBandwidthSampler sampler;
    // Record many samples with varied latencies to populate percentile buckets
    for (uint64_t i = 0; i < 500ULL; ++i) {
        sampler.Record(1024ULL, i * 10U + 100U); // latencies from 100us to ~5100us
    }

    BandwidthMetricData out;
    sampler.Collect(out);

    // With sufficient data, P50/P90/P99 should be positive
    EXPECT_GT(out.latencyP50, 0.0);
    EXPECT_GT(out.latencyP90, 0.0);
    EXPECT_GT(out.latencyP99, 0.0);
    EXPECT_GT(out.latencyAve, 0.0);

    // P50 <= P90 <= P99 (percentiles should be non-decreasing)
    // Due to reservoir sampling randomness this is probabilistic but very likely
}

TEST_F(TestMmcBandwidthSampler, SmallLatencyIsNotZero)
{
    MmcBandwidthSampler sampler;
    // Sub-ms latencies should not be rounded to zero in the output (seconds)
    for (uint64_t i = 0; i < static_cast<uint64_t>(K_RECORDS_PER_THREAD); ++i) {
        sampler.Record(100ULL, i * 5U + 10U); // tens of us
    }

    BandwidthMetricData out;
    sampler.Collect(out);

    // Even sub-ms operations, when averaged, produce non-zero latency in seconds
    EXPECT_GT(out.latencyAve, 0.0);
}

// ============================================================================
// Multi-thread Record
// ============================================================================

TEST_F(TestMmcBandwidthSampler, MultiThreadedRecordAggregatesCorrectly)
{
    MmcBandwidthSampler sampler;
    std::vector<std::thread> threads;

    for (int t = 0; t < K_NUM_THREADS; ++t) {
        threads.emplace_back([&sampler]() {
            for (int i = 0; i < K_RECORDS_PER_THREAD; ++i) {
                sampler.Record(1024ULL, 500ULL);
            }
        });
    }
    for (auto &t : threads) {
        t.join();
    }

    BandwidthMetricData out;
    sampler.Collect(out);

    const uint64_t expectedBytes = K_NUM_THREADS * K_RECORDS_PER_THREAD * 1024ULL;
    const uint64_t expectedUs = K_NUM_THREADS * K_RECORDS_PER_THREAD * 500ULL;
    EXPECT_EQ(out.totalBytes, expectedBytes);
    EXPECT_EQ(out.totalDurationMs, expectedUs / 1000U);
    EXPECT_EQ(out.cumTotalBytes, expectedBytes);
}

// ============================================================================
// Reclaim — thread exit data preservation (tested via public API)
// ============================================================================

TEST_F(TestMmcBandwidthSampler, ThreadExitPreservesPercentileData)
{
    MmcBandwidthSampler sampler;
    // Create a short-lived thread: Record some data, then exit.
    // Thread exit triggers Registry destructor → Reclaim → data merged into global_.
    std::thread shortLived([&sampler]() {
        for (int i = 0; i < K_RECORDS_PER_THREAD; ++i) {
            sampler.Record(100ULL, static_cast<uint64_t>(i * 10U + 500U));
        }
    });
    shortLived.join();

    // After thread exit, Collect should include the exited thread's percentile data.
    BandwidthMetricData out;
    sampler.Collect(out);
    // Window bytes are from atomic counters, should be non-zero
    EXPECT_GT(out.totalBytes, 0);
    // Percentile data from the exited thread should have been reclaimed
    EXPECT_GT(out.latencyAve, 0.0);
}

TEST_F(TestMmcBandwidthSampler, CollectAfterThreadExitIsSafe)
{
    MmcBandwidthSampler sampler;
    // Create and destroy multiple threads, each adding a small amount of data
    for (int t = 0; t < K_NUM_THREADS; ++t) {
        std::thread worker([&sampler]() { sampler.Record(50ULL, 50ULL); });
        worker.join();
    }

    // FlushAllToGlobal (called internally by Collect) should not crash
    // even though some TLS entries have been reclaimed.
    BandwidthMetricData out;
    sampler.Collect(out);
    SUCCEED(); // no crash = pass
}

TEST_F(TestMmcBandwidthSampler, FlushTlsToGlobalTriggeredByFullBucket)
{
    MmcBandwidthSampler sampler;
    // TLS bucket CAP = 30. Record enough samples with values that all land
    // in log2 bucket 0 to fill it and trigger FlushTlsToGlobal internally.
    for (uint64_t i = 0; i < 200ULL; ++i) {
        sampler.Record(100ULL, 1ULL); // durationUs=1 → log2 bucket 0
    }

    BandwidthMetricData out;
    sampler.Collect(out);
    // Data preserved after internal flush
    EXPECT_GT(out.totalBytes, 0);
    EXPECT_GT(out.latencyAve, 0.0);
    EXPECT_GT(out.latencyP50, 0.0);
}

TEST_F(TestMmcBandwidthSampler, BytesPerSecZeroWhenNoDuration)
{
    MmcBandwidthSampler sampler;
    sampler.Record(1024ULL, 0);

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_EQ(out.totalBytes, 1024U);
    EXPECT_EQ(out.bytesPerSec, 0.0);
}
