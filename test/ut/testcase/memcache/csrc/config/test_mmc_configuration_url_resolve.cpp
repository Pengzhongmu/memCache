/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include "gtest/gtest.h"

#include <filesystem>
#include <fstream>
#include <string>

#define private public
#include "mmc_configuration.h"
#undef private

using namespace testing;
using namespace std;
using namespace ock::mmc;

namespace {
constexpr const char *kLocalhostMetaUrl = "tcp://localhost:5000";
constexpr const char *kLocalhostConfigStoreUrl = "tcp://localhost:6000";
constexpr const char *kLocalhostHcomUrl = "tcp://localhost:7000";
constexpr const char *kInvalidDomainUrl = "tcp://not-exist-domain-for-mmc-test.invalid:5000";
constexpr const char *kInvalidConfigStoreUrl = "tcp://not-exist-domain-for-mmc-test.invalid:6000";
constexpr const char *kInvalidHcomUrl = "tcp://not-exist-domain-for-mmc-test.invalid:7000";

local_config CreateLocalConfigForUrlResolveTest()
{
    local_config config{};
    SafeCopy(kLocalhostMetaUrl, config.meta_service_url, sizeof(config.meta_service_url));
    SafeCopy(kLocalhostConfigStoreUrl, config.config_store_url, sizeof(config.config_store_url));
    SafeCopy("info", config.log_level, sizeof(config.log_level));
    config.world_size = 1UL;
    SafeCopy("host_rdma", config.protocol, sizeof(config.protocol));
    SafeCopy(kLocalhostHcomUrl, config.hcom_url, sizeof(config.hcom_url));
    SafeCopy("1GB", config.dram_size, sizeof(config.dram_size));
    SafeCopy("0", config.hbm_size, sizeof(config.hbm_size));
    SafeCopy("64GB", config.max_dram_size, sizeof(config.max_dram_size));
    SafeCopy("0", config.max_hbm_size, sizeof(config.max_hbm_size));
    config.client_retry_milliseconds = 0;
    config.client_timeout_seconds = 60UL;
    config.read_thread_pool_size = 4UL;
    config.write_thread_pool_size = 4UL;
    config.aggregate_io = false;
    config.aggregate_num = 1UL;
    config.ubs_io_enable = false;
    config.tls_enable = false;
    config.config_store_tls_enable = false;
    config.hcom_tls_enable = false;
    return config;
}

void ExpectResolvedTcpUrl(const std::string &url, uint16_t expectedPort)
{
    ASSERT_FALSE(url.empty());
    ASSERT_TRUE(url.rfind("tcp://", 0) == 0);
    ASSERT_NE(url.find("localhost"), std::string::npos);

    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(url));
    EXPECT_EQ(parser.GetPort(), expectedPort);
    EXPECT_FALSE(parser.GetIp().empty());
}

std::string WriteTempConfigFile()
{
    const auto tempDir = std::filesystem::temp_directory_path();
    const auto filePath = tempDir / std::filesystem::path("mmc_url_resolve_test.conf");
    std::ofstream ofs(filePath, std::ios::trunc);
    ofs << "ock.mmc.meta_service_url=tcp://localhost:5000\n";
    ofs << "ock.mmc.meta_service.config_store_url=tcp://localhost:6000\n";
    ofs << "ock.mmc.meta_service.metrics_url=http://localhost:8000\n";
    ofs << "ock.mmc.local_service.config_store_url=tcp://localhost:6000\n";
    ofs << "ock.mmc.local_service.hcom_url=tcp://localhost:7000\n";
    ofs << "ock.mmc.local_service.protocol=host_rdma\n";
    ofs << "ock.mmc.local_service.dram.size=1GB\n";
    ofs.close();
    return filePath.string();
}
} // namespace

class TestMmcConfigurationUrlResolve : public testing::Test {
public:
    TestMmcConfigurationUrlResolve();
    void SetUp() override;
    void TearDown() override;
};

TestMmcConfigurationUrlResolve::TestMmcConfigurationUrlResolve() = default;
void TestMmcConfigurationUrlResolve::SetUp() {}
void TestMmcConfigurationUrlResolve::TearDown() {}

TEST_F(TestMmcConfigurationUrlResolve, ResolveDomainToIp_Success)
{
    Configuration configuration;
    const std::string resolvedUrl = configuration.ResolveDomainToIp(kLocalhostMetaUrl);
    ASSERT_FALSE(resolvedUrl.empty());

    EXPECT_TRUE(resolvedUrl.rfind("tcp://", 0) == 0);
    EXPECT_NE(resolvedUrl, kLocalhostMetaUrl);

    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(resolvedUrl));
    EXPECT_EQ(parser.GetPort(), 5000U);
    EXPECT_FALSE(parser.GetIp().empty());
}

TEST_F(TestMmcConfigurationUrlResolve, ResolveDomainToIp_InvalidDomain_ReturnEmpty)
{
    Configuration configuration;
    const std::string resolvedUrl = configuration.ResolveDomainToIp(kInvalidDomainUrl);
    EXPECT_TRUE(resolvedUrl.empty());
}

TEST_F(TestMmcConfigurationUrlResolve, Setup_ResolvesConfiguredUrls)
{
    ClientConfig clientConfig;
    auto config = CreateLocalConfigForUrlResolveTest();

    const bool ret = clientConfig.Setup(&config);
    ASSERT_TRUE(ret);

    const std::string metaUrl = clientConfig.GetString(ConfConstant::OCK_MMC_META_SERVICE_URL);
    const std::string configStoreUrl = clientConfig.GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_BM_IP_PORT);
    const std::string hcomUrl = clientConfig.GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_BM_HCOM_URL);

    ExpectResolvedTcpUrl(metaUrl, 5000U);
    ExpectResolvedTcpUrl(configStoreUrl, 6000U);
    ExpectResolvedTcpUrl(hcomUrl, 7000U);
}

TEST_F(TestMmcConfigurationUrlResolve, Setup_InvalidUrlKeepsOriginalValue)
{
    ClientConfig clientConfig;
    auto config = CreateLocalConfigForUrlResolveTest();
    SafeCopy(kInvalidDomainUrl, config.meta_service_url, sizeof(config.meta_service_url));
    SafeCopy(kInvalidConfigStoreUrl, config.config_store_url, sizeof(config.config_store_url));
    SafeCopy(kInvalidHcomUrl, config.hcom_url, sizeof(config.hcom_url));

    const bool ret = clientConfig.Setup(&config);
    ASSERT_TRUE(ret);

    EXPECT_EQ(clientConfig.GetString(ConfConstant::OCK_MMC_META_SERVICE_URL), std::string(kInvalidDomainUrl));
    EXPECT_EQ(clientConfig.GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_BM_IP_PORT),
              std::string(kInvalidConfigStoreUrl));
    EXPECT_EQ(clientConfig.GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_BM_HCOM_URL), std::string(kInvalidHcomUrl));
}

TEST_F(TestMmcConfigurationUrlResolve, Setup_LoadFromFile_ResolvesConfiguredUrls)
{
    ClientConfig clientConfig;
    local_config config{};
    const std::string filePath = WriteTempConfigFile();
    SafeCopy(filePath, config.config_path, sizeof(config.config_path));

    const bool ret = clientConfig.Setup(&config);
    ASSERT_TRUE(ret);

    ExpectResolvedTcpUrl(clientConfig.GetString(ConfConstant::OCK_MMC_META_SERVICE_URL), 5000U);
    ExpectResolvedTcpUrl(clientConfig.GetString(ConfConstant::OCK_MMC_META_SERVICE_CONFIG_STORE_URL), 6000U);
    ASSERT_FALSE(clientConfig.GetString(ConfConstant::OCK_MMC_META_SERVICE_HTTP_URL).empty());
    EXPECT_TRUE(clientConfig.GetString(ConfConstant::OCK_MMC_META_SERVICE_HTTP_URL).rfind("http://", 0) == 0);
    EXPECT_NE(clientConfig.GetString(ConfConstant::OCK_MMC_META_SERVICE_HTTP_URL), "http://localhost:8000");
    ExpectResolvedTcpUrl(clientConfig.GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_BM_IP_PORT), 6000U);
    ExpectResolvedTcpUrl(clientConfig.GetString(ConfConstant::OKC_MMC_LOCAL_SERVICE_BM_HCOM_URL), 7000U);

    std::error_code ec;
    std::filesystem::remove(filePath, ec);
}
