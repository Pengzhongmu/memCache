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

#include "mmc_ubs_io_collector.h"

#include "dl_ubsio_api.h"
#include "mmc_logger.h"
#include "mmc_ubs_io_proxy.h"

namespace ock {
namespace mmc {

void UbsIoCollector::Collect(ClientMetricSnapshot &out) const
{
    if (ubsIoProxy_ == nullptr) {
        MMC_LOG_WARN("ubsIo proxy not set, ubsIo metrics unavailable");
        return;  // out.ubsIo 保持默认 0
    }

    UbsioResourceInfo info{};
    if (ubsIoProxy_->GetResourceInfo(info) != MMC_OK) {
        // UbsiogetResourceInfo 为 UBS IO 库计划新增接口, 当前尚未导出,
        // 接口失败时 out.ubsIo 保持默认 0, 不抛异常, 不影响其他 collector
        MMC_LOG_WARN("Failed to get ubsio resource info, ubsIo metrics unavailable");
        return;
    }

    out.ubsIo.diskCap = info.diskCap;
    out.ubsIo.diskUsed = info.diskUsed;
    out.ubsIo.memCap = info.memCap;
    out.ubsIo.memUsed = info.memUsed;
}

} // namespace mmc
} // namespace ock
