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

#ifndef MEM_HTTP_SERVER_H
#define MEM_HTTP_SERVER_H

#include "cinatra/coro_http_server.hpp"
#include "ylt/coro_http/coro_http_client.hpp"

namespace ock {
namespace mmc {

class MmcHttpServer {
public:
    explicit MmcHttpServer(uint16_t port = 8000, const std::string& host = "127.0.0.1");
    ~MmcHttpServer();

    bool Start();

    void Stop();

    bool IsRunning() const { return running_; }

    MmcHttpServer(const MmcHttpServer&) = delete;
    MmcHttpServer& operator=(const MmcHttpServer&) = delete;

private:
    void RegisterUrls();

    uint16_t port_;
    std::string host_;
    std::unique_ptr<coro_http::coro_http_server> server_;
    std::unordered_map<std::string, std::string> store_;
    mutable std::mutex store_mutex_;
    bool running_;
};

}  // namespace mmc
}  // namespace ock

#endif