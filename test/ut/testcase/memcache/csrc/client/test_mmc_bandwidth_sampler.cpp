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

TEST_F(TestMmcBandwidthSampler, RecordAndCollectReturnsCorrectBytes)
{
    MmcBandwidthSampler sampler;
    sampler.Record(1024ULL, 1000ULL);

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_EQ(out.totalBytes, 1024U);
}

TEST_F(TestMmcBandwidthSampler, RecordAndCollectReturnsCorrectDuration)
{
    MmcBandwidthSampler sampler;
    sampler.Record(1024ULL, 1000ULL);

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
    EXPECT_EQ(out.totalDurationMs, 2U);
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
    EXPECT_EQ(before.cumTotalDurationMs, 0);

    sampler.Reset();

    BandwidthMetricData after;
    sampler.Collect(after);
    EXPECT_EQ(after.totalBytes, 0);
    EXPECT_EQ(after.cumTotalBytes, 300U);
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
    sampler.Record(1000000ULL, 2000000ULL);

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_GT(out.bytesPerSec, 0.0);
    constexpr double kOneMegabytePerSec = 1000000.0;
    EXPECT_LT(out.bytesPerSec, kOneMegabytePerSec);
}

TEST_F(TestMmcBandwidthSampler, LatencyPercentilesWithSufficientData)
{
    MmcBandwidthSampler sampler;
    for (uint64_t i = 0; i < 500ULL; ++i) {
        sampler.Record(1024ULL, i * 10U + 100U);
    }

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_GT(out.latencyP50, 0.0);
    EXPECT_GT(out.latencyP90, 0.0);
    EXPECT_GT(out.latencyP99, 0.0);
    EXPECT_GT(out.latencyAve, 0.0);
}

TEST_F(TestMmcBandwidthSampler, SmallLatencyIsNotZero)
{
    MmcBandwidthSampler sampler;
    for (uint64_t i = 0; i < static_cast<uint64_t>(K_RECORDS_PER_THREAD); ++i) {
        sampler.Record(100ULL, i * 5U + 10U);
    }

    BandwidthMetricData out;
    sampler.Collect(out);

    EXPECT_GT(out.latencyAve, 0.0);
}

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

TEST_F(TestMmcBandwidthSampler, ThreadExitPreservesPercentileData)
{
    MmcBandwidthSampler sampler;
    std::thread shortLived([&sampler]() {
        for (int i = 0; i < K_RECORDS_PER_THREAD; ++i) {
            sampler.Record(100ULL, static_cast<uint64_t>(i * 10U + 500U));
        }
    });
    shortLived.join();

    BandwidthMetricData out;
    sampler.Collect(out);
    EXPECT_GT(out.totalBytes, 0);
    EXPECT_GT(out.latencyAve, 0.0);
}

TEST_F(TestMmcBandwidthSampler, CollectAfterThreadExitIsSafe)
{
    MmcBandwidthSampler sampler;
    for (int t = 0; t < K_NUM_THREADS; ++t) {
        std::thread worker([&sampler]() { sampler.Record(50ULL, 50ULL); });
        worker.join();
    }

    BandwidthMetricData out;
    sampler.Collect(out);
    SUCCEED();
}

TEST_F(TestMmcBandwidthSampler, FlushTlsToGlobalTriggeredByFullBucket)
{
    MmcBandwidthSampler sampler;
    for (uint64_t i = 0; i < 200ULL; ++i) {
        sampler.Record(100ULL, 1ULL);
    }

    BandwidthMetricData out;
    sampler.Collect(out);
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
