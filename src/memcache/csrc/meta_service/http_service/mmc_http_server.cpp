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

#include "mmc_http_server.h"

#include "mmc_logger.h"

namespace ock {
namespace mmc {

constexpr u_int32_t HTTP_SERVER_THREAD_NUMBER = 4;

MmcHttpServer::MmcHttpServer(uint16_t port, const std::string& host)
    : port_(port),
      host_(host),
      server_(std::make_unique<coro_http::coro_http_server>(HTTP_SERVER_THREAD_NUMBER, port, host)),
      running_(false)
{
    RegisterUrls();
}

MmcHttpServer::~MmcHttpServer() { Stop(); }

void MmcHttpServer::RegisterUrls()
{
    using namespace coro_http;

    // Health check endpoint
    server_->set_http_handler<GET>(
        "/health", [](coro_http_request& req, coro_http_response& resp) {
            resp.set_status_and_content(status_type::ok, "OK");
        });
}

bool MmcHttpServer::Start() {
    if (running_) {
        return true;
    }

    server_->async_start();
    running_ = true;
    MMC_LOG_INFO("HTTP server started on " << host_ << ":" << port_);
    return true;
}

void MmcHttpServer::Stop() {
    if (!running_) {
        return;
    }

    server_->stop();
    running_ = false;
    MMC_LOG_INFO("HTTP server stopped");
}

}
}
