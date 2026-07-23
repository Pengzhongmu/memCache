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

#include <string>

#include "mmc_client_metric_store.h"
#include "mmc_msg_client_meta.h"
#include "mmc_rest_api_facade.h"

using namespace ock::mmc;

class TestMmcPrometheusOutput : public testing::Test {
public:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TestMmcPrometheusOutput, OutputContainsExpectedMetricNames)
{
    auto &store = MmcClientMetricStore::GetInstance();
    const uint32_t testRank = 8000U;
    StatsReportRequest req;
    req.rank_ = testRank;
    req.bandwidths_[static_cast<size_t>(MetricOp::PUT)].totalBytes = 100U;
    req.bandwidths_[static_cast<size_t>(MetricOp::PUT)].totalDurationMs = 10U;
    store.Update(req);

    MmcRestApiFacade facade(nullptr, nullptr);
    std::string result;
    Result ret = facade.BuildClientMetricsPrometheus(result);
    EXPECT_EQ(ret, MMC_OK);
    EXPECT_FALSE(result.empty());

    // Verify metric names appear
    EXPECT_NE(result.find("memcache_client_bandwidth_bytes"), std::string::npos);
    EXPECT_NE(result.find("memcache_client_bandwidth_duration_ms"), std::string::npos);
    EXPECT_NE(result.find("memcache_client_bandwidth_bytes_cum_total"), std::string::npos);
    EXPECT_NE(result.find("memcache_client_bandwidth_duration_ms_cum_total"), std::string::npos);
    EXPECT_NE(result.find("memcache_client_bandwidth_latency_seconds"), std::string::npos);
    EXPECT_NE(result.find("memcache_client_bandwidth_bytes_per_sec"), std::string::npos);
    EXPECT_NE(result.find("memcache_client_metric_stale"), std::string::npos);

    // Verify labels
    EXPECT_NE(result.find("rank=\"8000\""), std::string::npos);
    EXPECT_NE(result.find("operation=\"put\""), std::string::npos);
    EXPECT_NE(result.find("quantile=\"P50\""), std::string::npos);
    EXPECT_NE(result.find("quantile=\"P90\""), std::string::npos);
    EXPECT_NE(result.find("quantile=\"P99\""), std::string::npos);
    EXPECT_NE(result.find("quantile=\"Avg\""), std::string::npos);

    // Verify HELP/TYPE headers
    EXPECT_NE(result.find("# HELP"), std::string::npos);
    EXPECT_NE(result.find("# TYPE"), std::string::npos);
}

TEST_F(TestMmcPrometheusOutput, StaleRankSkipsBandwidthMetrics)
{
    auto &store = MmcClientMetricStore::GetInstance();
    const uint32_t testRank = 8001U;
    StatsReportRequest req;
    req.rank_ = testRank;
    store.Update(req);

    // GetAll(0) makes anything stale immediately
    const auto views = store.GetAll(0);
    bool stale = false;
    for (const auto &v : views) {
        if (v.rank == testRank) {
            stale = v.stale;
            break;
        }
    }
    ASSERT_TRUE(stale);

    MmcRestApiFacade facade(nullptr, nullptr);
    std::string result;
    facade.BuildClientMetricsPrometheus(result);

    // stale metric exists for this rank
    EXPECT_NE(result.find("memcache_client_metric_stale{rank=\"8001\"}"), std::string::npos);

    // After stale line, no bandwidth metrics for the same rank should follow
    auto stalePos = result.find("memcache_client_metric_stale{rank=\"8001\"}");
    ASSERT_NE(stalePos, std::string::npos);
    auto tail = result.substr(stalePos + 1);
    EXPECT_EQ(tail.find("rank=\"8001\""), std::string::npos);
}
