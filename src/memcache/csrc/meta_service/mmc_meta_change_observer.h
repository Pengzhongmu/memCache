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
#ifndef MEM_FABRIC_MMC_META_CHANGE_OBSERVER_H
#define MEM_FABRIC_MMC_META_CHANGE_OBSERVER_H

#include <cstdint>
#include <string>

namespace ock {
namespace mmc {

class IMmcMetaChangeObserver {
public:
    virtual ~IMmcMetaChangeObserver() = default;

    virtual void OnStored(const std::string &key, uint32_t rank, uint16_t mediaType) = 0;
    virtual void OnRemoved(const std::string &key, uint32_t rank, uint16_t mediaType) = 0;
};

} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MMC_META_CHANGE_OBSERVER_H
