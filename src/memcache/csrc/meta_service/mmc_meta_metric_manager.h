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

#ifndef MMC_META_METRIC_MANAGER_H
#define MMC_META_METRIC_MANAGER_H

#include <string>

namespace ock {
namespace mmc {

class MmcMetricManager {
public:
    static MmcMetricManager& GetInstance()
    {
        static MmcMetricManager static_instance;
        return static_instance;
    }

    MmcMetricManager(const MmcMetricManager&) = delete;
    MmcMetricManager& operator=(const MmcMetricManager&) = delete;
    MmcMetricManager(MmcMetricManager&&) = delete;
    MmcMetricManager& operator=(MmcMetricManager&&) = delete;

    // Get metrics summary in human-readable format
    std::string GetSummary();
    // Get metrics summary in prometheus format
    std::string GetPrometheusSummary();

private:
    MmcMetricManager();
    ~MmcMetricManager() = default;
};

}
}

#endif