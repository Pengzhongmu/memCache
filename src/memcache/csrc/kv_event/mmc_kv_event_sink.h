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
#ifndef MEM_FABRIC_MMC_KV_EVENT_SINK_H
#define MEM_FABRIC_MMC_KV_EVENT_SINK_H

#include <string>

namespace ock {
namespace mmc {
namespace kv_event {

// Minimal hook for MetaManager.
class IKvEventSink {
public:
    virtual ~IKvEventSink() = default;

    virtual void OnStored(const std::string &objectKey, const std::string &medium, const std::string &backendId) = 0;
    virtual void OnRemoved(const std::string &objectKey, const std::string &medium, const std::string &backendId) = 0;
    virtual void OnCleared() = 0;
};

}  // namespace kv_event
}  // namespace mmc
}  // namespace ock

#endif  // MEM_FABRIC_MMC_KV_EVENT_SINK_H
