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

#pragma once

#include <iostream>
#include <vector>
#include <thread>
#include <atomic>
#include <chrono>
#include <string>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <string>
#include <cctype>
#include <stdexcept>
#include <regex>
#include <string>
#include <thread>
#include <mutex>
#include <chrono>
#include <algorithm>
#include <cstring>
#include <cstdint>
#include <atomic>
#include <fstream>
#include <sstream>
#include <cctype>
#include <stdexcept>
#include <regex>
#include <iostream>
#include <numeric>
#include <sys/resource.h>
#include "mmcache_store.h"

#define LOG_INFO(fmt, ...) \
    do { \
        std::cout << "[INFO] " << fmt << std::endl; \
    } while(0)

#define LOG_ERROR(fmt, ...) \
    do { \
        std::cerr << "[ERROR] " << fmt << std::endl; \
    } while(0)

using namespace  ock::mmc;

void perf(MmcacheStore* store, const std::string&  size, uint32_t keyCountPerThread, uint32_t numThreads);
void gen(MmcacheStore* store, const std::string& size, uint32_t keys_per_thread, uint32_t num_threads);

static uint64_t CalculateHash1024(void *addr)
{
    constexpr uint64_t FNV_OFFSET_BASIS = 14695981039346656037ULL;
    constexpr uint64_t FNV_PRIME = 1099511628211ULL;
    const auto data = addr;
    constexpr auto size = 1024ULL;
    if (data == nullptr || size == 0) {
        return 0;
    }
    const auto *blocks = static_cast<const uint64_t *>(data);
    constexpr size_t block_count = size / sizeof(uint64_t);
    uint64_t hash = FNV_OFFSET_BASIS;

    for (size_t i = 0; i < block_count; ++i) {
        hash ^= blocks[i];
        hash *= FNV_PRIME;
    }

    const uint8_t *tail = static_cast<const uint8_t *>(data) + block_count * sizeof(uint64_t);
    const size_t remaining_bytes = size % sizeof(uint64_t);

    for (size_t i = 0; i < remaining_bytes; ++i) {
        hash ^= static_cast<uint64_t>(tail[i]);
        hash *= FNV_PRIME;
    }
    return hash;
}

inline uint64_t stringSizeToBytes(const std::string &sizeStr)
{
    // 去除首尾空格
    std::string str = sizeStr;
    str.erase(0, str.find_first_not_of(" \t\n\r"));
    str.erase(str.find_last_not_of(" \t\n\r") + 1);

    // 使用正则匹配：数字 + 单位（KB/MB，不区分大小写）
    std::regex pattern(R"(^(\d+\.?\d*)\s*([kK][bB]|[mM][bB])$)");
    std::smatch match;

    if (!std::regex_match(str, match, pattern)) {
        LOG_ERROR("Invalid size format. Expected e.g. '100KB', '2.5MB'");
        return 0;
    }

    double value = std::stod(match[1].str());
    std::string unit = match[2].str();

    // 转换为字节数
    uint64_t bytes = 0;

    if (unit == "KB" || unit == "kb" || unit == "Kb" || unit == "k" || unit == "K") {
        bytes = static_cast<uint64_t>(value * 1024);
    } else if (unit == "MB" || unit == "mb" || unit == "Mb" || unit == "m" || unit == "M") {
        bytes = static_cast<uint64_t>(value * 1024 * 1024);
    } else {
        LOG_ERROR("Invalid size format. Expected e.g. '100KB', '2.5MB'");
        return 0;
    }

    return bytes;
}

// 设置当前进程的nice值（-20 ~ 19）
// 返回true表示设置成功，false表示失败（但不中断程序）
inline void TrySetProcessNice(int nice_value)
{
    // 1. 检查nice_value是否在有效范围内
    if (nice_value < -20 || nice_value > 19) {
        LOG_ERROR("Invalid nice value: " << nice_value << " (must be between -20 and 19)");
        return;
    }

    // 2. 设置当前进程的nice值
    int result = setpriority(PRIO_PROCESS, 0, nice_value);

    if (result == 0) {
        LOG_ERROR("Successfully set process nice to " << nice_value);
    } else {
        LOG_ERROR("Failed to set process nice to " << nice_value << " (errno=" << errno << "): " << strerror(errno));
    }
}