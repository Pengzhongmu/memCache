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

#include "httplib.h"

namespace ock {
namespace mmc {

class MmcHttpServer {
public:
    explicit MmcHttpServer(const std::string& host = "127.0.0.1", uint16_t port = 8000);
    ~MmcHttpServer();

    bool Start();

    void Stop();

    bool IsRunning() const { return running_; }

    MmcHttpServer(const MmcHttpServer&) = delete;
    MmcHttpServer& operator=(const MmcHttpServer&) = delete;

private:
    void RegisterUrls();

    std::string host_;
    uint16_t port_;
    bool running_;
    httplib::Server server_{};
};

}  // namespace mmc
}  // namespace ock

#endif