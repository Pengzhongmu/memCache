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

#include <chrono>
#include <ctime>
#include <sstream>

#include "nlohmann/json.hpp"

#include "mmc_logger.h"
#include "mmc_meta_metric_manager.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wstack-usage="
#pragma GCC diagnostic ignored "-Wfloat-equal"
#include "mmc_http_server.h"
#pragma GCC diagnostic pop

constexpr int HTTP_INIT_WAIT_MILLISECONDS = 100;
constexpr char CONTENT_TYPE_JSON_UTF8[] = "application/json; charset=utf-8";
constexpr char CONTENT_TYPE_TEXT_UTF8[] = "text/plain; charset=utf-8";
constexpr char CONTENT_TYPE_PROMETHEUS[] = "text/plain; version=0.0.4";
constexpr char METADATA_UPDATED_TEXT[] = "metadata updated";
constexpr char METADATA_DELETED_TEXT[] = "metadata deleted";
constexpr char ERROR_NOT_SUPPORTED[] = "Not supported";
constexpr char ERROR_INTERNAL_SERVER[] = "Internal server error";
constexpr char ERROR_KEY_NOT_FOUND[] = "Key not found";
constexpr char ERROR_SEGMENT_NOT_FOUND[] = "Segment not found";
constexpr char ERROR_METADATA_NOT_FOUND[] = "Metadata key not found";

namespace {

uint64_t CurrentTimestamp()
{
    return static_cast<uint64_t>(std::time(nullptr));
}

std::string BuildMissingParameterMessage(const std::string &paramName)
{
    return "Missing '" + paramName + "' parameter";
}

void ReplyTextOk(httplib::Response &res, const std::string &body, const char *contentType = CONTENT_TYPE_TEXT_UTF8)
{
    res.status = httplib::OK_200;
    res.set_content(body, contentType);
}

void ReplyJsonOk(httplib::Response &res, const nlohmann::json &body)
{
    res.status = httplib::OK_200;
    res.set_content(body.dump(), CONTENT_TYPE_JSON_UTF8);
}

void ReplyJsonError200(httplib::Response &res, const std::string &message)
{
    nlohmann::json errorBody;
    errorBody["success"] = false;
    errorBody["error_message"] = message;
    errorBody["timestamp"] = CurrentTimestamp();
    ReplyJsonOk(res, errorBody);
}

bool GetRequiredParam(const httplib::Request &req, const std::string &paramName, std::string &value,
                      httplib::Response &res)
{
    const auto paramIt = req.params.find(paramName);
    if (paramIt == req.params.end()) {
        ReplyJsonError200(res, BuildMissingParameterMessage(paramName));
        return false;
    }
    value = paramIt->second;
    return true;
}

void RecordFailure(ock::mmc::RestMetricType metricType)
{
    ock::mmc::MmcMetaMetricManager::GetInstance().IncrementFailureCounter(metricType);
}

void SplitCommaSeparated(const std::string &source, std::vector<std::string> &items)
{
    items.clear();
    size_t start = 0;
    while (start <= source.size()) {
        const size_t end = source.find(',', start);
        if (end == std::string::npos) {
            items.push_back(source.substr(start));
            return;
        }
        items.push_back(source.substr(start, end - start));
        start = end + 1;
    }
}

} // namespace

namespace ock {
namespace mmc {

MmcHttpServer::~MmcHttpServer()
{
    Stop();
}

void MmcHttpServer::RegisterUrls()
{
    RegisterHealthCheckEndpoint();
    RegisterDataManagementEndpoints();
    RegisterSegmentManagementEndpoints();
    RegisterDrainJobEndpoints();
    RegisterMetricsEndpoint();
}

void MmcHttpServer::RegisterHealthCheckEndpoint()
{
    server_.Get("/health", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyJsonOk(res, restApiFacade_->BuildHealth(IsRunning()));
    });

    server_.Get("/role", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, restApiFacade_->GetRole());
    });

    server_.Get("/ha_status", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, restApiFacade_->GetHaStatus());
    });

    server_.Get("/leader", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyJsonOk(res, restApiFacade_->BuildLeader());
    });
}

void MmcHttpServer::RegisterDataManagementEndpoints()
{
    server_.Get("/metadata", [this](const httplib::Request &req, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string key;
        if (!GetRequiredParam(req, "key", key, res)) {
            return;
        }

        std::string value;
        const Result ret = restApiFacade_->GetMetadata(key, value);
        if (ret != MMC_OK) {
            const std::string message =
                ret == ock::smem::StoreErrorCode::NOT_EXIST ? ERROR_METADATA_NOT_FOUND : ERROR_INTERNAL_SERVER;
            ReplyJsonError200(res, message);
            return;
        }
        ReplyTextOk(res, value);
    });

    server_.Put("/metadata", [this](const httplib::Request &req, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string key;
        if (!GetRequiredParam(req, "key", key, res)) {
            return;
        }

        const Result ret = restApiFacade_->PutMetadata(key, req.body);
        if (ret != MMC_OK) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, METADATA_UPDATED_TEXT);
    });

    server_.Delete("/metadata", [this](const httplib::Request &req, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string key;
        if (!GetRequiredParam(req, "key", key, res)) {
            return;
        }

        const Result ret = restApiFacade_->DeleteMetadata(key);
        if (ret != MMC_OK) {
            const std::string message =
                ret == ock::smem::StoreErrorCode::NOT_EXIST ? ERROR_METADATA_NOT_FOUND : ERROR_INTERNAL_SERVER;
            ReplyJsonError200(res, message);
            return;
        }
        ReplyTextOk(res, METADATA_DELETED_TEXT);
    });

    server_.Get("/get_all_keys", [this](const httplib::Request &, httplib::Response &res) {
        MmcMetaMetricManager::GetInstance().IncrementRequestCounter(RestMetricType::GET_ALL_KEYS);
        if (restApiFacade_ == nullptr) {
            RecordFailure(RestMetricType::GET_ALL_KEYS);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string result;
        const Result ret = restApiFacade_->GetAllKeysText(result);
        if (ret != MMC_OK) {
            RecordFailure(RestMetricType::GET_ALL_KEYS);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, result);
    });

    server_.Get("/query_key", [this](const httplib::Request &req, httplib::Response &res) {
        MmcMetaMetricManager::GetInstance().IncrementRequestCounter(RestMetricType::QUERY_KEY);
        if (restApiFacade_ == nullptr) {
            RecordFailure(RestMetricType::QUERY_KEY);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string key;
        if (!GetRequiredParam(req, "key", key, res)) {
            RecordFailure(RestMetricType::QUERY_KEY);
            return;
        }

        nlohmann::json result;
        const Result ret = restApiFacade_->QueryKey(key, result);
        if (ret != MMC_OK) {
            RecordFailure(RestMetricType::QUERY_KEY);
            const std::string message = ret == MMC_UNMATCHED_KEY ? ERROR_KEY_NOT_FOUND : ERROR_INTERNAL_SERVER;
            ReplyJsonError200(res, message);
            return;
        }
        ReplyJsonOk(res, result);
    });

    server_.Get("/batch_query_keys", [this](const httplib::Request &req, httplib::Response &res) {
        MmcMetaMetricManager::GetInstance().IncrementRequestCounter(RestMetricType::BATCH_QUERY_KEYS);
        if (restApiFacade_ == nullptr) {
            RecordFailure(RestMetricType::BATCH_QUERY_KEYS);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string keyString;
        if (!GetRequiredParam(req, "keys", keyString, res)) {
            RecordFailure(RestMetricType::BATCH_QUERY_KEYS);
            return;
        }

        std::vector<std::string> keys;
        SplitCommaSeparated(keyString, keys);
        nlohmann::json result;
        const Result ret = restApiFacade_->BatchQueryKeys(keys, result);
        if (ret != MMC_OK) {
            RecordFailure(RestMetricType::BATCH_QUERY_KEYS);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyJsonOk(res, result);
    });
}

void MmcHttpServer::RegisterSegmentManagementEndpoints()
{
    server_.Get("/get_all_segments", [this](const httplib::Request &, httplib::Response &res) {
        MmcMetaMetricManager::GetInstance().IncrementRequestCounter(RestMetricType::GET_ALL_SEGMENTS);
        if (restApiFacade_ == nullptr) {
            RecordFailure(RestMetricType::GET_ALL_SEGMENTS);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string result;
        const Result ret = restApiFacade_->GetAllSegmentsText(result);
        if (ret != MMC_OK) {
            RecordFailure(RestMetricType::GET_ALL_SEGMENTS);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, result);
    });

    server_.Get("/query_segment", [this](const httplib::Request &req, httplib::Response &res) {
        MmcMetaMetricManager::GetInstance().IncrementRequestCounter(RestMetricType::QUERY_SEGMENT);
        if (restApiFacade_ == nullptr) {
            RecordFailure(RestMetricType::QUERY_SEGMENT);
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string segmentId;
        if (!GetRequiredParam(req, "segment", segmentId, res)) {
            RecordFailure(RestMetricType::QUERY_SEGMENT);
            return;
        }

        RestSegmentSnapshot segment;
        const Result ret = restApiFacade_->QuerySegment(segmentId, segment);
        if (ret != MMC_OK) {
            RecordFailure(RestMetricType::QUERY_SEGMENT);
            const std::string message = ret == MMC_UNMATCHED_KEY ? ERROR_SEGMENT_NOT_FOUND : ERROR_INTERNAL_SERVER;
            ReplyJsonError200(res, message);
            return;
        }
        ReplyJsonOk(res, restApiFacade_->BuildSegment(segment));
    });

    server_.Get("/api/v1/segments/status", [this](const httplib::Request &req, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string segmentId;
        if (!GetRequiredParam(req, "segment", segmentId, res)) {
            return;
        }

        nlohmann::json result;
        const Result ret = restApiFacade_->BuildSegmentStatus(segmentId, result);
        if (ret != MMC_OK) {
            const std::string message = ret == MMC_UNMATCHED_KEY ? ERROR_SEGMENT_NOT_FOUND : ERROR_INTERNAL_SERVER;
            ReplyJsonError200(res, message);
            return;
        }
        ReplyJsonOk(res, result);
    });

    server_.Get("/api/v1/capacity/usage", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        nlohmann::json result;
        const Result ret = restApiFacade_->BuildCapacityUsage(result);
        if (ret != MMC_OK) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyJsonOk(res, result);
    });

    server_.Get("/api/v1/capacity/segment_remaining", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        nlohmann::json result;
        const Result ret = restApiFacade_->BuildSegmentRemaining(result);
        if (ret != MMC_OK) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyJsonOk(res, result);
    });
}

void MmcHttpServer::RegisterDrainJobEndpoints()
{
    auto notSupportedHandler = [](const httplib::Request &, httplib::Response &res) {
        ReplyJsonError200(res, ERROR_NOT_SUPPORTED);
    };
    server_.Post("/api/v1/drain_jobs", notSupportedHandler);
    server_.Get("/api/v1/drain_jobs/query", notSupportedHandler);
    server_.Post("/api/v1/drain_jobs/cancel", notSupportedHandler);
}

void MmcHttpServer::RegisterMetricsEndpoint()
{
    server_.Get("/metrics", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string result;
        const Result ret = restApiFacade_->BuildPrometheusMetrics(IsRunning(), result);
        if (ret != MMC_OK) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, result, CONTENT_TYPE_PROMETHEUS);
    });

    server_.Get("/metrics/summary", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string result;
        const Result ret = restApiFacade_->BuildMetricsSummary(IsRunning(), result);
        if (ret != MMC_OK) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, result);
    });

    server_.Get("/metrics/ptracer", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string result;
        const Result ret = restApiFacade_->GetPtracerText(result);
        if (ret != MMC_OK) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, result);
    });

    server_.Get("/api/v1/analysis/alloc_free_latency", [this](const httplib::Request &, httplib::Response &res) {
        if (restApiFacade_ == nullptr) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }

        std::string result;
        const Result ret = restApiFacade_->GetAllocFreeLatencyText(result);
        if (ret != MMC_OK) {
            ReplyJsonError200(res, ERROR_INTERNAL_SERVER);
            return;
        }
        ReplyTextOk(res, result);
    });
}

bool MmcHttpServer::Start()
{
    if (running_.load()) {
        return true;
    }

    serverThread_ = std::thread([this]() { server_.listen(host_, port_); });

    std::this_thread::sleep_for(std::chrono::milliseconds(HTTP_INIT_WAIT_MILLISECONDS));
    running_ = true;
    MMC_LOG_INFO("HTTP server started on " << host_ << ":" << port_);

    return true;
}

void MmcHttpServer::Stop()
{
    if (!running_.load()) {
        return;
    }

    server_.stop();
    if (serverThread_.joinable()) {
        serverThread_.join();
    }
    running_ = false;
    MMC_LOG_INFO("HTTP server stopped");
}

} // namespace mmc
} // namespace ock
