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

namespace ock {
namespace mmc {
namespace kv_event {

KvEventConfig BuildKvEventConfig(const mmc_meta_service_config_t &meta)
{
    KvEventConfig config;
    config.enabled = meta.kvEventsEnable;
    config.bindEndpoint = meta.kvEventsEndpoint;
    config.modelName = meta.kvEventsModelName;
    config.backendId = meta.kvEventsBackendId;
    // tenant_id 为空时回退到 "default"。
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
