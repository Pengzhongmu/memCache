/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2026. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "gtest/gtest.h"
#include "httplib.h"
#include "nlohmann/json.hpp"

#include "mmc_blob_allocator.h"
#include "mmc_meta_common.h"
#include "mmc_http_server.h"
#include "mmc_meta_service.h"
#include "mmc_msg_client_meta.h"
#include "mmc_ref.h"
#include "mmc_rest_api_facade.h"

using namespace testing;
using namespace std;
using namespace ock::mmc;

constexpr char HTTP_META_KEY[] = "http-contract-metadata";
constexpr char HTTP_ALLOC_KEY[] = "http-contract-key";
constexpr uint64_t HTTP_SEGMENT_CAPACITY_BYTES = 65536;
constexpr uint32_t HTTP_RANK_ID = 0;
constexpr int HTTP_START_RETRY_COUNT = 20;
constexpr uint16_t HTTP_TEST_PORT_BASE = 30000;
constexpr uint16_t HTTP_TEST_PORT_STRIDE = 20;

uint16_t BuildCandidatePort(int attempt, int offset)
{
    return static_cast<uint16_t>(HTTP_TEST_PORT_BASE + (getpid() % 1000) * HTTP_TEST_PORT_STRIDE + attempt * 3 +
                                 offset);
}

class TestMmcMetaServiceHttp : public testing::Test {
public:
    TestMmcMetaServiceHttp() = default;

    void SetUp() override;
    void TearDown() override;

protected:
    static uint16_t GetFreePort();
    static void CopyUrl(const std::string &url, char *dest);
    static std::shared_ptr<httplib::Response> WaitForResponse(httplib::Client &client, const std::string &path);

    void StartService();
    void MountSegments();
    void PrepareAllocatedKey();
    void StartHttpServer();

protected:
    uint16_t discoveryPort_{0};
    uint16_t configStorePort_{0};
    uint16_t httpPort_{0};
    mmc_meta_service_config_t metaServiceConfig_{};
    MmcMetaServicePtr metaService_;
    MmcMetaMgrProxyPtr metaMgrProxy_;
    MmcMetaManagerPtr metaManager_;
    MmcRestApiFacadePtr restApiFacade_;
    std::unique_ptr<MmcHttpServer> httpServer_;
};

uint16_t TestMmcMetaServiceHttp::GetFreePort()
{
    const int socketFd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (socketFd < 0) {
        return 0;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (::bind(socketFd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        ::close(socketFd);
        return 0;
    }

    socklen_t addrLen = sizeof(addr);
    if (::getsockname(socketFd, reinterpret_cast<sockaddr *>(&addr), &addrLen) != 0) {
        ::close(socketFd);
        return 0;
    }

    ::close(socketFd);
    return ntohs(addr.sin_port);
}

void TestMmcMetaServiceHttp::CopyUrl(const std::string &url, char *dest)
{
    for (size_t i = 0; i < url.size(); ++i) {
        dest[i] = url[i];
    }
    dest[url.size()] = '\0';
}

std::shared_ptr<httplib::Response> TestMmcMetaServiceHttp::WaitForResponse(httplib::Client &client,
                                                                           const std::string &path)
{
    for (int i = 0; i < 50; ++i) {
        auto response = client.Get(path.c_str());
        if (response && response->status == httplib::OK_200) {
            return std::make_shared<httplib::Response>(*response);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return nullptr;
}

void TestMmcMetaServiceHttp::StartService()
{
    for (int attempt = 0; attempt < HTTP_START_RETRY_COUNT; ++attempt) {
        discoveryPort_ = BuildCandidatePort(attempt, 0);
        configStorePort_ = BuildCandidatePort(attempt, 1);

        metaService_ = MmcMakeRef<MmcMetaService>("httpMetaService");
        ASSERT_NE(metaService_, nullptr);

        metaServiceConfig_ = {};
        metaServiceConfig_.logLevel = INFO_LEVEL;
        metaServiceConfig_.logRotationFileSize = 2 * 1024 * 1024;
        metaServiceConfig_.logRotationFileCount = 20;
        metaServiceConfig_.evictThresholdHigh = 70;
        metaServiceConfig_.evictThresholdLow = 60;
        metaServiceConfig_.haEnable = false;
        metaServiceConfig_.accTlsConfig.tlsEnable = false;
        metaServiceConfig_.ubsIoEnable = false;

        const std::string discoveryUrl = "tcp://127.0.0.1:" + std::to_string(discoveryPort_);
        const std::string configStoreUrl = "tcp://127.0.0.1:" + std::to_string(configStorePort_);
        CopyUrl(discoveryUrl, metaServiceConfig_.discoveryURL);
        CopyUrl(configStoreUrl, metaServiceConfig_.configStoreURL);

        if (metaService_->Start(metaServiceConfig_) == MMC_OK) {
            metaMgrProxy_ = metaService_->GetMetaMgrProxy();
            ASSERT_NE(metaMgrProxy_, nullptr);
            metaManager_ = metaMgrProxy_->GetMetaManager();
            ASSERT_NE(metaManager_, nullptr);
            return;
        }

        if (metaService_ != nullptr) {
            metaService_->Stop();
        }
        metaService_ = nullptr;
        metaMgrProxy_ = nullptr;
        metaManager_ = nullptr;
    }

    FAIL() << "Failed to start meta service after retries";
}

void TestMmcMetaServiceHttp::MountSegments()
{
    std::vector<MmcLocation> locations;
    locations.emplace_back(HTTP_RANK_ID, MEDIA_HBM);
    locations.emplace_back(HTTP_RANK_ID, MEDIA_DRAM);

    std::vector<MmcLocalMemlInitInfo> initInfos;
    initInfos.push_back(MmcLocalMemlInitInfo{0, HTTP_SEGMENT_CAPACITY_BYTES});
    initInfos.push_back(MmcLocalMemlInitInfo{0, HTTP_SEGMENT_CAPACITY_BYTES});

    std::map<std::string, MmcMemBlobDesc> blobMap;
    ASSERT_EQ(metaManager_->Mount(locations, initInfos, blobMap), MMC_OK);
}

void TestMmcMetaServiceHttp::PrepareAllocatedKey()
{
    AllocRequest allocRequest(HTTP_ALLOC_KEY, AllocOptions(SIZE_32K, 1, MEDIA_HBM, {HTTP_RANK_ID}, 0),
                              GenerateOperateId(HTTP_RANK_ID));
    AllocResponse allocResponse;
    ASSERT_EQ(metaMgrProxy_->Alloc(allocRequest, allocResponse), MMC_OK);
    ASSERT_EQ(allocResponse.numBlobs_, 1);
    ASSERT_EQ(allocResponse.blobs_.size(), 1U);

    UpdateRequest updateRequest(MMC_WRITE_OK, HTTP_ALLOC_KEY, allocResponse.blobs_[0].rank_,
                                allocResponse.blobs_[0].mediaType_, allocRequest.operateId_);
    Response updateResponse;
    ASSERT_EQ(metaMgrProxy_->UpdateState(updateRequest, updateResponse), MMC_OK);
    ASSERT_EQ(updateResponse.ret_, MMC_OK);
}

void TestMmcMetaServiceHttp::StartHttpServer()
{
    restApiFacade_ = MmcMakeRef<MmcRestApiFacade>(metaService_.Get(), metaMgrProxy_, nullptr);
    ASSERT_NE(restApiFacade_, nullptr);

    for (int attempt = 0; attempt < HTTP_START_RETRY_COUNT; ++attempt) {
        httpPort_ = BuildCandidatePort(attempt, 2);

        httpServer_ = std::unique_ptr<MmcHttpServer>(new MmcHttpServer("127.0.0.1", httpPort_, restApiFacade_));
        ASSERT_TRUE(httpServer_->Start());

        httplib::Client client("127.0.0.1", httpPort_);
        if (WaitForResponse(client, "/health") != nullptr) {
            return;
        }

        httpServer_->Stop();
        httpServer_.reset();
    }

    FAIL() << "Failed to start HTTP server after retries";
}

void TestMmcMetaServiceHttp::SetUp()
{
    StartService();
    MountSegments();
    PrepareAllocatedKey();
    StartHttpServer();
}

void TestMmcMetaServiceHttp::TearDown()
{
    if (httpServer_ != nullptr) {
        httpServer_->Stop();
        httpServer_.reset();
    }
    if (metaService_ != nullptr) {
        metaService_->Stop();
    }
}

TEST_F(TestMmcMetaServiceHttp, RoutesContract)
{
    httplib::Client client("127.0.0.1", httpPort_);

    auto healthResponse = WaitForResponse(client, "/health");
    ASSERT_NE(healthResponse, nullptr);
    ASSERT_EQ(healthResponse->status, httplib::OK_200);
    auto healthJson = nlohmann::json::parse(healthResponse->body);
    EXPECT_EQ(healthJson.at("status"), "ok");
    EXPECT_EQ(healthJson.at("role"), "unknown");
    EXPECT_EQ(healthJson.at("ha_state"), "unknown");
    EXPECT_TRUE(healthJson.at("service_ready").get<bool>());

    auto roleResponse = WaitForResponse(client, "/role");
    ASSERT_NE(roleResponse, nullptr);
    EXPECT_EQ(roleResponse->body, "unknown");

    auto haStatusResponse = WaitForResponse(client, "/ha_status");
    ASSERT_NE(haStatusResponse, nullptr);
    EXPECT_EQ(haStatusResponse->body, "unknown");

    auto leaderResponse = WaitForResponse(client, "/leader");
    ASSERT_NE(leaderResponse, nullptr);
    auto leaderJson = nlohmann::json::parse(leaderResponse->body);
    EXPECT_FALSE(leaderJson.at("present").get<bool>());

    auto putResponse =
        client.Put((std::string("/metadata?key=") + HTTP_META_KEY).c_str(), "metadata-value-1", "text/plain");
    ASSERT_NE(putResponse, nullptr);
    EXPECT_EQ(putResponse->body, "metadata updated");

    auto getMetadataResponse = WaitForResponse(client, std::string("/metadata?key=") + HTTP_META_KEY);
    ASSERT_NE(getMetadataResponse, nullptr);
    EXPECT_EQ(getMetadataResponse->body, "metadata-value-1");

    auto queryKeyResponse = WaitForResponse(client, std::string("/query_key?key=") + HTTP_ALLOC_KEY);
    ASSERT_NE(queryKeyResponse, nullptr);
    auto queryKeyJson = nlohmann::json::parse(queryKeyResponse->body);
    EXPECT_EQ(queryKeyJson.at("key"), HTTP_ALLOC_KEY);
    EXPECT_TRUE(queryKeyJson.at("valid").get<bool>());
    EXPECT_EQ(queryKeyJson.at("size").get<uint64_t>(), SIZE_32K);
    EXPECT_EQ(queryKeyJson.at("numBlobs").get<uint64_t>(), 1U);
    EXPECT_EQ(queryKeyJson.at("blobs").size(), 1U);
    EXPECT_EQ(queryKeyJson.at("blobs").at(0).at("rank").get<uint32_t>(), HTTP_RANK_ID);
    EXPECT_EQ(queryKeyJson.at("blobs").at(0).at("medium"), "HBM");

    auto batchQueryResponse =
        WaitForResponse(client, std::string("/batch_query_keys?keys=") + HTTP_ALLOC_KEY + ",missing-key");
    ASSERT_NE(batchQueryResponse, nullptr);
    auto batchQueryJson = nlohmann::json::parse(batchQueryResponse->body);
    EXPECT_TRUE(batchQueryJson.at("success").get<bool>());
    ASSERT_EQ(batchQueryJson.at("data").size(), 2U);
    EXPECT_EQ(batchQueryJson.at("data").at(0).at("key"), HTTP_ALLOC_KEY);
    EXPECT_TRUE(batchQueryJson.at("data").at(0).at("valid").get<bool>());
    EXPECT_FALSE(batchQueryJson.at("data").at(1).at("valid").get<bool>());

    auto allKeysResponse = WaitForResponse(client, "/get_all_keys");
    ASSERT_NE(allKeysResponse, nullptr);
    EXPECT_EQ(allKeysResponse->body, std::string(HTTP_ALLOC_KEY) + "\n");

    auto allSegmentsResponse = WaitForResponse(client, "/get_all_segments");
    ASSERT_NE(allSegmentsResponse, nullptr);
    EXPECT_EQ(allSegmentsResponse->body, "rank-0-hbm\nrank-0-dram\n");

    auto querySegmentResponse = WaitForResponse(client, "/query_segment?segment=rank-0-hbm");
    ASSERT_NE(querySegmentResponse, nullptr);
    auto querySegmentJson = nlohmann::json::parse(querySegmentResponse->body);
    EXPECT_EQ(querySegmentJson.at("segment"), "rank-0-hbm");
    EXPECT_EQ(querySegmentJson.at("medium"), "HBM");
    EXPECT_EQ(querySegmentJson.at("total_bytes").get<uint64_t>(), HTTP_SEGMENT_CAPACITY_BYTES);
    EXPECT_EQ(querySegmentJson.at("used_bytes").get<uint64_t>(), SIZE_32K);
    EXPECT_EQ(querySegmentJson.at("remaining_bytes").get<uint64_t>(), HTTP_SEGMENT_CAPACITY_BYTES - SIZE_32K);

    auto segmentStatusResponse = WaitForResponse(client, "/api/v1/segments/status?segment=rank-0-hbm");
    ASSERT_NE(segmentStatusResponse, nullptr);
    auto segmentStatusJson = nlohmann::json::parse(segmentStatusResponse->body);
    EXPECT_TRUE(segmentStatusJson.at("success").get<bool>());
    EXPECT_EQ(segmentStatusJson.at("segment"), "rank-0-hbm");
    EXPECT_EQ(segmentStatusJson.at("status").get<int>(), 1);
    EXPECT_EQ(segmentStatusJson.at("status_name"), "OK");

    auto capacityUsageResponse = WaitForResponse(client, "/api/v1/capacity/usage");
    ASSERT_NE(capacityUsageResponse, nullptr);
    auto capacityUsageJson = nlohmann::json::parse(capacityUsageResponse->body);
    EXPECT_TRUE(capacityUsageJson.at("data_source_ready").get<bool>());
    EXPECT_FALSE(capacityUsageJson.at("degraded").get<bool>());
    EXPECT_EQ(capacityUsageJson.at("npu").at("total_bytes").get<uint64_t>(), HTTP_SEGMENT_CAPACITY_BYTES);
    EXPECT_EQ(capacityUsageJson.at("npu").at("used_bytes").get<uint64_t>(), SIZE_32K);
    EXPECT_EQ(capacityUsageJson.at("npu").at("free_bytes").get<uint64_t>(), HTTP_SEGMENT_CAPACITY_BYTES - SIZE_32K);
    EXPECT_DOUBLE_EQ(capacityUsageJson.at("npu").at("usage_ratio").get<double>(), 0.5);
    EXPECT_EQ(capacityUsageJson.at("cpu").at("total_bytes").get<uint64_t>(), HTTP_SEGMENT_CAPACITY_BYTES);
    EXPECT_EQ(capacityUsageJson.at("cpu").at("used_bytes").get<uint64_t>(), 0U);
    EXPECT_EQ(capacityUsageJson.at("cpu").at("free_bytes").get<uint64_t>(), HTTP_SEGMENT_CAPACITY_BYTES);
    EXPECT_DOUBLE_EQ(capacityUsageJson.at("cpu").at("usage_ratio").get<double>(), 0.0);

    auto segmentRemainingResponse = WaitForResponse(client, "/api/v1/capacity/segment_remaining");
    ASSERT_NE(segmentRemainingResponse, nullptr);
    auto segmentRemainingJson = nlohmann::json::parse(segmentRemainingResponse->body);
    EXPECT_TRUE(segmentRemainingJson.at("data_source_ready").get<bool>());
    EXPECT_FALSE(segmentRemainingJson.at("degraded").get<bool>());
    ASSERT_EQ(segmentRemainingJson.at("segments").size(), 2U);
    EXPECT_EQ(segmentRemainingJson.at("segments").at(0).at("segment_name"), "rank-0-hbm");
    EXPECT_EQ(segmentRemainingJson.at("segments").at(1).at("segment_name"), "rank-0-dram");

    auto drainJobResponse = client.Post("/api/v1/drain_jobs", "{}", "application/json");
    ASSERT_NE(drainJobResponse, nullptr);
    auto drainJobJson = nlohmann::json::parse(drainJobResponse->body);
    EXPECT_FALSE(drainJobJson.at("success").get<bool>());
    EXPECT_EQ(drainJobJson.at("error_message"), "Not supported");

    auto deleteMetadataResponse = client.Delete((std::string("/metadata?key=") + HTTP_META_KEY).c_str());
    ASSERT_NE(deleteMetadataResponse, nullptr);
    EXPECT_EQ(deleteMetadataResponse->body, "metadata deleted");

    auto missingMetadataResponse = WaitForResponse(client, std::string("/metadata?key=") + HTTP_META_KEY);
    ASSERT_NE(missingMetadataResponse, nullptr);
    auto missingMetadataJson = nlohmann::json::parse(missingMetadataResponse->body);
    EXPECT_FALSE(missingMetadataJson.at("success").get<bool>());
    EXPECT_EQ(missingMetadataJson.at("error_message"), "Metadata key not found");
}

TEST_F(TestMmcMetaServiceHttp, MetricsContract)
{
    httplib::Client client("127.0.0.1", httpPort_);

    auto metricsResponse = WaitForResponse(client, "/metrics");
    ASSERT_NE(metricsResponse, nullptr);
    EXPECT_NE(metricsResponse->body.find("memcache_alloc_operations_total"), std::string::npos);
    EXPECT_NE(metricsResponse->body.find("memcache_get_operations_total"), std::string::npos);
    EXPECT_NE(metricsResponse->body.find("memcache_stored_keys"), std::string::npos);
    EXPECT_NE(metricsResponse->body.find("memcache_segment_capacity_bytes"), std::string::npos);
    EXPECT_NE(metricsResponse->body.find("memcache_service_ready"), std::string::npos);
    EXPECT_NE(metricsResponse->body.find("memcache_total_capacity_bytes"), std::string::npos);

    auto summaryResponse = WaitForResponse(client, "/metrics/summary");
    ASSERT_NE(summaryResponse, nullptr);
    EXPECT_NE(summaryResponse->body.find(
                  "role=unknown state=unknown service_ready=true degraded=false keys=1 hbm_used=32768/65536 "
                  "dram_used=0/65536"),
              std::string::npos);
}
