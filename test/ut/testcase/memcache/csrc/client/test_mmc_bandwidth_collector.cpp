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

#include "mmc_bandwidth_collector.h"

using namespace ock::mmc;

class TestMmcBandwidthCollector : public testing::Test {
public:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TestMmcBandwidthCollector, NameReturnsBandwidth)
{
    BandwidthCollector collector;
    EXPECT_EQ(collector.Name(), std::string("bandwidth"));
}

TEST_F(TestMmcBandwidthCollector, ObservePutUpdatesPutSlot)
{
    BandwidthCollector collector;
    collector.Observe(MetricOp::PUT, 1024ULL, 1000ULL);

    ClientMetricSnapshot snapshot;
    collector.Collect(snapshot);

    const auto &putData = snapshot.bandwidths[static_cast<size_t>(MetricOp::PUT)];
    EXPECT_EQ(putData.totalBytes, 1024U);
    EXPECT_EQ(putData.totalDurationMs, 1U);
}

TEST_F(TestMmcBandwidthCollector, ObserveGetUpdatesGetSlot)
{
    BandwidthCollector collector;
    collector.Observe(MetricOp::GET, 2048ULL, 2000ULL);

    ClientMetricSnapshot snapshot;
    collector.Collect(snapshot);

    const auto &getData = snapshot.bandwidths[static_cast<size_t>(MetricOp::GET)];
    EXPECT_EQ(getData.totalBytes, 2048U);
    EXPECT_EQ(getData.totalDurationMs, 2U);
}

TEST_F(TestMmcBandwidthCollector, ObservePutDoesNotAffectGetSlot)
{
    BandwidthCollector collector;
    collector.Observe(MetricOp::PUT, 1024ULL, 1000ULL);

    ClientMetricSnapshot snapshot;
    collector.Collect(snapshot);

    const auto &getData = snapshot.bandwidths[static_cast<size_t>(MetricOp::GET)];
    EXPECT_EQ(getData.totalBytes, 0);
}

TEST_F(TestMmcBandwidthCollector, ResetClearsAllSlots)
{
    BandwidthCollector collector;
    collector.Observe(MetricOp::PUT, 1024ULL, 500ULL);
    collector.Observe(MetricOp::GET, 512ULL, 300ULL);
    collector.Reset();

    ClientMetricSnapshot snapshot;
    collector.Collect(snapshot);

    for (size_t i = 0; i < static_cast<size_t>(MetricOp::COUNT); ++i) {
        EXPECT_EQ(snapshot.bandwidths[i].totalBytes, 0);
    }
}

TEST_F(TestMmcBandwidthCollector, MultipleObservesAggregate)
{
    BandwidthCollector collector;
    collector.Observe(MetricOp::PUT, 100ULL, 100ULL);
    collector.Observe(MetricOp::PUT, 200ULL, 200ULL);
    collector.Observe(MetricOp::PUT, 300ULL, 300ULL);

    ClientMetricSnapshot snapshot;
    collector.Collect(snapshot);

    const auto &putData = snapshot.bandwidths[static_cast<size_t>(MetricOp::PUT)];
    EXPECT_EQ(putData.totalBytes, 600U);
    EXPECT_EQ(putData.totalDurationMs, 0); // 600 us = 0 ms (truncation)
}

TEST_F(TestMmcBandwidthCollector, CollectFillsSnapshotRankToDefault)
{
    BandwidthCollector collector;
    ClientMetricSnapshot snapshot;
    collector.Collect(snapshot);

    // Rank should remain at default since collector doesn't set it
    EXPECT_EQ(snapshot.rank, UINT32_MAX);
}

TEST_F(TestMmcBandwidthCollector, ObserveInvalidOpDoesNotCrash)
{
    BandwidthCollector collector;
    // Passing an invalid MetricOp should hit the default branch and be a no-op
    collector.Observe(MetricOp::COUNT, 1024ULL, 1000ULL);

    ClientMetricSnapshot snapshot;
    collector.Collect(snapshot);

    // Neither slot should have data
    for (size_t i = 0; i < static_cast<size_t>(MetricOp::COUNT); ++i) {
        EXPECT_EQ(snapshot.bandwidths[i].totalBytes, 0U);
    }
}
