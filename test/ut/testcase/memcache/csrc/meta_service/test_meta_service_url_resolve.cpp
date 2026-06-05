/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You can use this software according to the terms of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "gtest/gtest.h"

#define private public
#include "mmc_meta_service_process.h"
#undef private

#include "common/mmc_ip_validator.h"

using namespace testing;
using namespace std;
using namespace ock::mmc;

namespace {
constexpr const char *kInvalidMetaUrl = "tcp://not-exist-domain-for-mmc-test.invalid:5000";
constexpr const char *kInvalidConfigStoreUrl = "tcp://not-exist-domain-for-mmc-test.invalid:6000";
constexpr const char *kInvalidMetricsUrl = "http://not-exist-domain-for-mmc-test.invalid:8000";

void FillMetaConfig(mmc_meta_service_config_t &config, const std::string &metaUrl,
                    const std::string &configStoreUrl, const std::string &metricsUrl)
{
    config.logLevel = INFO_LEVEL;
    config.logRotationFileSize = 2UL * 1024UL * 1024UL;
    config.logRotationFileCount = 20UL;
    config.evictThresholdHigh = 70UL;
    config.evictThresholdLow = 60UL;
    config.haEnable = true;
    config.accTlsConfig.tlsEnable = false;
    config.configStoreTlsConfig.tlsEnable = false;
    config.ubsIoEnable = false;
    SafeCopy(metaUrl, config.discoveryURL, sizeof(config.discoveryURL));
    SafeCopy(configStoreUrl, config.configStoreURL, sizeof(config.configStoreURL));
    SafeCopy(metricsUrl, config.httpURL, sizeof(config.httpURL));
}

void ExpectResolvedUrl(const char *url, const char *scheme, uint16_t expectedPort)
{
    ASSERT_NE(url, nullptr);
    ASSERT_STRNE(url, "");
    ASSERT_TRUE(std::string(url).rfind(scheme, 0) == 0);

    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(url));
    EXPECT_EQ(parser.GetPort(), expectedPort);
    EXPECT_FALSE(parser.GetIp().empty());
}
} // namespace

class TestMetaServiceUrlResolve : public testing::Test {
public:
    void SetUp() override {}
    void TearDown() override {}
};

TEST_F(TestMetaServiceUrlResolve, Setup_ResolvesMetaServiceUrls)
{
    auto &process = MmcMetaServiceProcess::getInstance();
    mmc_meta_service_config_t config{};
    FillMetaConfig(config, "tcp://localhost:5000", "tcp://localhost:6000", "http://localhost:8000");

    ASSERT_EQ(process.Setup(config), 0);

    ExpectResolvedUrl(process.config_.discoveryURL, "tcp://", 5000U);
    ExpectResolvedUrl(process.config_.configStoreURL, "tcp://", 6000U);
    ExpectResolvedUrl(process.config_.httpURL, "http://", 8000U);
}

TEST_F(TestMetaServiceUrlResolve, Setup_InvalidUrlKeepsOriginalValue)
{
    auto &process = MmcMetaServiceProcess::getInstance();
    mmc_meta_service_config_t config{};
    FillMetaConfig(config, "tcp://not-exist-domain-for-mmc-test.invalid:5000",
                   "tcp://not-exist-domain-for-mmc-test.invalid:6000",
                   "http://not-exist-domain-for-mmc-test.invalid:8000");

    ASSERT_EQ(process.Setup(config), 0);
    EXPECT_STREQ(process.config_.discoveryURL, "tcp://not-exist-domain-for-mmc-test.invalid:5000");
    EXPECT_STREQ(process.config_.configStoreURL, "tcp://not-exist-domain-for-mmc-test.invalid:6000");
    EXPECT_STREQ(process.config_.httpURL, "http://not-exist-domain-for-mmc-test.invalid:8000");
}
