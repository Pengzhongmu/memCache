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

#include <string>

namespace ock {
namespace mmc {
namespace kv_event {
namespace {

std::string BuildTopic(const std::string &sourceId, const std::string &modelName)
{
    std::string topic = "kv";
    if (!sourceId.empty()) {
        topic += "@";
        topic += sourceId;
    }
    if (!modelName.empty()) {
        topic += "@";
        topic += modelName;
    }
    return topic;
}

}  // namespace

KvEventConfig BuildKvEventConfig(const mmc_meta_service_config_t &meta)
{
    KvEventConfig config;
    config.enabled = meta.kvEvents.enable;
    config.bindEndpoint = meta.kvEvents.endpoint;
    config.modelName = meta.kvEvents.modelName;
    config.sourceId = (meta.kvEvents.backendId[0] != '\0') ? std::string(meta.kvEvents.backendId) : std::string();
    config.topic = BuildTopic(config.sourceId, config.modelName);
    config.tenantId = (meta.kvEvents.tenantId[0] != '\0') ? std::string(meta.kvEvents.tenantId) : std::string("default");
    if (meta.kvEvents.blockSize > 0) {
        config.blockSize = meta.kvEvents.blockSize;
    }
    if (meta.kvEvents.queueCapacity > 0) {
        config.queueCapacity = meta.kvEvents.queueCapacity;
    }
    config.emitHashAsInt = meta.kvEvents.hashAsInt;
    return config;
}

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock
