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

#include <algorithm>
#include <cctype>

#include "mmc_copy_engine.h"
#define COPY_EXTEND_FLAG      (1UL << (1)) // Use MTE copy engine on supported platforms (e.g. A3 supernode)

namespace ock {
namespace mmc {

static std::string ToLower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

MmcCopyEngine &MmcCopyEngine::Instance()
{
    static MmcCopyEngine inst;
    return inst;
}

void MmcCopyEngine::Configure(const std::string &protocol, const std::string &transferEngine)
{
    const std::string proto = ToLower(protocol);
    const std::string engine = ToLower(transferEngine);

    if (engine == "mte") {
        if (proto != "device_sdma") {
            MMC_LOG_WARN("ock.mmc.local_service.transfer_engine=mte is only meaningful for device_sdma, protocol="
                         << protocol << ", keep sdma");
            extraCopyFlags_.store(0, std::memory_order_relaxed);
            return;
        }
        extraCopyFlags_.store(static_cast<uint32_t>(COPY_EXTEND_FLAG), std::memory_order_relaxed);
        MMC_LOG_INFO("smem_bm copy engine set to MTE (COPY_EXTEND_FLAG enabled)");
        return;
    }

    // Default / fallback.
    extraCopyFlags_.store(0, std::memory_order_relaxed);
    MMC_LOG_INFO("smem_bm copy engine set to SDMA (COPY_EXTEND_FLAG disabled)");
}

uint32_t MmcCopyEngine::Apply(uint32_t flags) const
{
    return flags | extraCopyFlags_.load(std::memory_order_relaxed);
}

} // namespace mmc
} // namespace ock

