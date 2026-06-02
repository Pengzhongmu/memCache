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
#ifndef MEM_FABRIC_MMC_KV_EVENT_CONFIG_H
#define MEM_FABRIC_MMC_KV_EVENT_CONFIG_H

#include "mmc_def.h"

#include "kv_event/mmc_kv_event_publisher.h"

namespace ock {
namespace mmc {
namespace kv_event {

// 从 meta service 的 C 配置结构构建 KvEventConfig（依赖无关，便于单测）。
KvEventConfig BuildKvEventConfig(const mmc_meta_service_config_t &meta);

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock

#endif  // MEM_FABRIC_MMC_KV_EVENT_CONFIG_H
