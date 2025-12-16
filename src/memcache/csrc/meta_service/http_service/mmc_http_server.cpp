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

MmcHttpServer::MmcHttpServer(const std::string& host, const uint16_t port)
    : host_(host),
      port_(port),
      running_(false)
{
    RegisterUrls();
}

MmcHttpServer::~MmcHttpServer() { Stop(); }

void MmcHttpServer::RegisterUrls()
{
    // Health check endpoint
    server_.Get("/health", [](const httplib::Request &, httplib::Response &res) {
        res.status = httplib::OK_200;
        res.set_content("OK", "text/plain");
    });
}

bool MmcHttpServer::Start() {
    if (running_) {
        return true;
    }

    if (server_.listen(host_, port_)) {
        running_ = true;
        MMC_LOG_INFO("HTTP server started on " << host_ << ":" << port_);
    } else {
        MMC_LOG_ERROR("Failed to start HTTP server on " << host_ << ":" << port_);
    }

    return true;
}

void MmcHttpServer::Stop() {
    if (!running_) {
        return;
    }

    server_.stop();
    running_ = false;
    MMC_LOG_INFO("HTTP server stopped");
}

}
}
