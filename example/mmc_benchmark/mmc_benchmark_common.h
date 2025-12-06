#include <iostream>
#include <vector>
#include <thread>
#include <atomic>
#include <chrono>
#include <string>
#include <cstring>
#include <cstdlib>
#include <fstream>

#include "mmcache_store.h"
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

static uint64_t stringSizeToBytes(const std::string& sizeStr) {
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
static inline void set_process_nice(int nice_value)
{
    // 1. 检查nice_value是否在有效范围内
    if (nice_value < -20 || nice_value > 19) {
        std::cerr << "Invalid nice value: " << nice_value << " (must be between -20 and 19)" << std::endl;
        return;
    }

    // 2. 设置当前进程的nice值
    int result = setpriority(PRIO_PROCESS, 0, nice_value);

    if (result == 0) {
        std::cout << "Successfully set process nice to " << nice_value << std::endl;
        return;
    } else {
        std::cerr << "Failed to set process nice to " << nice_value << " (errno=" << errno << "): " << strerror(errno)
                  << std::endl;
        return;
    }
}

static inline void set_thread_affinity_and_priority()
{
    static thread_local bool initialized = false;
    if (initialized) {
        return;
    }
    initialized = true;

    // ✅ 1. 获取系统CPU数量（关键！避免越界）
    int num_cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if (num_cpus <= 0)
        num_cpus = 1; // 安全兜底

    // ✅ 2. 设置CPU亲和性（绑定到指定核心）
    cpu_set_t cpus;
    CPU_ZERO(&cpus);
    int cpu_id = nextId.fetch_add(1) % num_cpus; // 保证在[0, num_cpus-1]范围内
    CPU_SET(cpu_id, &cpus);

    if (pthread_setaffinity_np(pthread_self(), sizeof(cpus), &cpus) != 0) {
        std::cerr << "Failed to set CPU affinity to CPU " << cpu_id << std::endl;
        // 保留默认设置，不中断程序
    } else {
        std::cout << "Thread bound to CPU " << cpu_id << std::endl;
    }

    // ✅ 3. 仅设置nice值（SCHED_OTHER策略下的最高优先级）
    int nice_value = -20; // SCHED_OTHER下最高优先级（-20 < 0）

    // 通过setpriority设置进程的nice值（所有线程共享）
    if (setpriority(PRIO_PROCESS, 0, nice_value) != 0) {
        std::cerr << "Failed to set nice value to " << nice_value << " (errno=" << errno << "): " << strerror(errno)
                  << std::endl;
    } else {
        std::cout << "Thread nice value set to " << nice_value << " (highest for SCHED_OTHER)" << std::endl;
    }
}