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
#ifndef MMC_COPY_ENGINE_H
#define MMC_COPY_ENGINE_H
#include <atomic>
#include <cstdint>
#include <string>
#include "mmc_logger.h"
#include "smem_bm_def.h"

namespace ock {
namespace mmc {

class MmcCopyEngine {
public:
    static MmcCopyEngine &Instance();
    void Configure(const std::string &protocol, const std::string &transferEngine);
    uint32_t Apply(uint32_t flags) const;
private:
    MmcCopyEngine() = default;
    std::atomic<uint32_t> extraCopyFlags_{0};
};

} // namespace mmc
} // namespace ock

#endif