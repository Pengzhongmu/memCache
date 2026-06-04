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
#include "kv_event/mmc_kv_event_config.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include "mmc_logger.h"

namespace ock {
namespace mmc {
namespace kv_event {
namespace {

constexpr const char *K_ENV_BACKEND_ID = "MMC_KV_EVENTS_BACKEND_ID";

bool IsLoopbackInterfaceName(const char *name)
{
    return name != nullptr && std::strncmp(name, "lo", 2) == 0;
}

std::string LocalNonLoopbackIp()
{
    struct ifaddrs *ifa = nullptr;
    if (getifaddrs(&ifa) != 0) {
        return {};
    }

    std::string ipv6Candidate;
    for (const struct ifaddrs *p = ifa; p != nullptr; p = p->ifa_next) {
        if (p->ifa_addr == nullptr || (p->ifa_flags & IFF_LOOPBACK) != 0 ||
            IsLoopbackInterfaceName(p->ifa_name)) {
            continue;
        }
        if (p->ifa_addr->sa_family == AF_INET) {
            char buf[INET_ADDRSTRLEN] = {};
            const auto *sin = reinterpret_cast<const struct sockaddr_in *>(p->ifa_addr);
            if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf)) != nullptr) {
                freeifaddrs(ifa);
                return buf;
            }
        }
        if (p->ifa_addr->sa_family == AF_INET6 && ipv6Candidate.empty()) {
            char buf[INET6_ADDRSTRLEN] = {};
            const auto *sin6 = reinterpret_cast<const struct sockaddr_in6 *>(p->ifa_addr);
            if (IN6_IS_ADDR_LOOPBACK(&sin6->sin6_addr)) {
                continue;
            }
            if (inet_ntop(AF_INET6, &sin6->sin6_addr, buf, sizeof(buf)) != nullptr) {
                ipv6Candidate = buf;
            }
        }
    }
    freeifaddrs(ifa);
    return ipv6Candidate;
}

std::string LocalHostname()
{
    char buf[256] = {};
    if (gethostname(buf, sizeof(buf) - 1) != 0) {
        return {};
    }
    return buf;
}

// Fallback: env > non-loopback IP > hostname.
std::string ResolveBackendIdBase()
{
    const char *fromEnv = std::getenv(K_ENV_BACKEND_ID);
    if (fromEnv != nullptr && fromEnv[0] != '\0') {
        return fromEnv;
    }

    const std::string ip = LocalNonLoopbackIp();
    if (!ip.empty()) {
        return ip;
    }

    return LocalHostname();
}

}  // namespace

KvEventConfig BuildKvEventConfig(const mmc_meta_service_config_t &meta)
{
    KvEventConfig config;
    config.enabled = meta.kvEventsEnable;
    config.bindEndpoint = meta.kvEventsEndpoint;
    config.modelName = meta.kvEventsModelName;
    config.backendId =
        (meta.kvEventsBackendId[0] != '\0') ? std::string(meta.kvEventsBackendId) : std::string();
    if (config.backendId.empty() && meta.kvEventsEnable) {
        config.backendId = ResolveBackendIdBase();
        if (!config.backendId.empty()) {
            MMC_LOG_INFO("kv_events backend_id auto-resolved to \"" << config.backendId << "\"");
        }
    }
    config.tenantId = (meta.kvEventsTenantId[0] != '\0') ? std::string(meta.kvEventsTenantId) : std::string("default");
    if (meta.kvEventsBlockSize > 0) {
        config.blockSize = meta.kvEventsBlockSize;
    }
    if (meta.kvEventsQueueCapacity > 0) {
        config.queueCapacity = meta.kvEventsQueueCapacity;
    }
    config.emitHashAsInt = meta.kvEventsHashAsInt;
    return config;
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock
