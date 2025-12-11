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
#ifndef __MEMFABRIC_HYBRID_MMC_THREAD_POOL_H__
#define __MEMFABRIC_HYBRID_MMC_THREAD_POOL_H__

#include <vector>
#include <queue>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <future>
#include <stdexcept>
#include <type_traits>
#include <pthread.h>
#include <string>
#include "mmc_logger.h"
#include "mmc_types.h"
#include "mmc_ref.h"

#include <sys/resource.h>

namespace ock {
namespace mmc {
// 兼容 C++11/C++14
#if __cplusplus < 201703L
template<typename F, typename... Args>
using invoke_result_t = typename std::result_of<F(Args...)>::type;
#else
template<typename F, typename... Args>
using invoke_result_t = typename std::invoke_result<F, Args...>::type;
#endif
static std::atomic<uint64_t> nextId{1};
class MmcThreadPool  : public MmcReferable {
public:
    MmcThreadPool(std::string name, size_t numThreads) : poolName_(name), numThreads_(numThreads), stop_(false) {}

    // 设置当前进程的nice值（-20 ~ 19）
    // 返回true表示设置成功，false表示失败（但不中断程序）
    static inline void set_process_nice(int nice_value)
    {
        // 1. 检查nice_value是否在有效范围内
        if (nice_value < -20 || nice_value > 19) {
            MMC_LOG_WARN("Invalid nice value: " << nice_value << " (must be between -20 and 19)");
            return;
        }
        // 2. 设置当前进程的nice值
        int result = setpriority(PRIO_PROCESS, 0, nice_value);
        if (result == 0) {
            MMC_LOG_DEBUG("Successfully set process nice to " << nice_value);
            return;
        } else {
            MMC_LOG_WARN("Failed to set process nice to " << nice_value << " (errno=" << errno
                                                          << "): " << strerror(errno));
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
            MMC_LOG_WARN("Failed to set CPU affinity to CPU " << cpu_id);
            // 保留默认设置，不中断程序
        } else {
            MMC_LOG_DEBUG("Thread bound to CPU " << cpu_id);
        }

        // ✅ 3. 仅设置nice值（SCHED_OTHER策略下的最高优先级）
        int nice_value = -20; // SCHED_OTHER下最高优先级（-20 < 0）

        // 通过setpriority设置进程的nice值（所有线程共享）
        if (setpriority(PRIO_PROCESS, 0, nice_value) != 0) {
            MMC_LOG_WARN("Failed to set nice value to " << nice_value << " (errno=" << errno
                                                        << "): " << strerror(errno));
        } else {
            MMC_LOG_DEBUG("Thread nice value set to " << nice_value << " (highest for SCHED_OTHER)");
        }
    }

    int32_t Start(bool highNice = false)
    {
        if (numThreads_ == 0 || numThreads_ > MMC_THREAD_POOL_MAX_THREADS) {
            MMC_LOG_ERROR("Number of threads must be greater than 0 and less than " << MMC_THREAD_POOL_MAX_THREADS);
            return MMC_ERROR;
        }
        for (size_t i = 0; i < numThreads_; ++i) {
            workers_.emplace_back([this, highNice] {
                set_thread_affinity_and_priority();
                while (true) {
                    std::function<void()> task;
                    {
                        std::unique_lock<std::mutex> lock(queueMutex_);
                        condition_.wait(lock, [this] { return stop_ || !tasks_.empty(); });
                        if (stop_ && tasks_.empty()) {
                            break;
                        }
                        task = std::move(tasks_.front());
                        tasks_.pop();
                    }
                    task();
                }
                MMC_LOG_INFO("worker thread :" << std::this_thread::get_id() << " exit");
            });

            std::string threadName = poolName_ + std::to_string(i);
            int ret = pthread_setname_np(workers_.back().native_handle(), threadName.c_str());
            if (ret != 0) {
                MMC_LOG_ERROR("set thread name failed, i:" << i << ", ret:" << ret);
            }
        }
        return MMC_OK;
    }

    template<typename F, typename... Args>
    auto Enqueue(F&& f, Args&&... args) -> std::future<invoke_result_t<F, Args...>>
    {
        using return_type = invoke_result_t<F, Args...>;

        auto task = std::make_shared<std::packaged_task<return_type()>>(
            std::bind(std::forward<F>(f), std::forward<Args>(args)...));

        std::future<return_type> result = task->get_future();
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            if (stop_) {
                MMC_LOG_ERROR("thread pool stopped");
                return std::future<return_type>{}; // 返回无效的 future
            }
            tasks_.emplace([task]() { (*task)(); });
        }
        condition_.notify_one();
        return result;
    }

    void Shutdown()
    {
        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            stop_ = true;
        }
        condition_.notify_all();
        for (std::thread& worker : workers_) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }

    ~MmcThreadPool() { Shutdown(); }

    MmcThreadPool(const MmcThreadPool&) = delete;
    MmcThreadPool& operator=(const MmcThreadPool&) = delete;

private:
    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> tasks_;
    std::mutex queueMutex_;
    std::condition_variable condition_;
    std::string poolName_;
    size_t numThreads_;
    bool stop_;
};

using MmcThreadPoolPtr = MmcRef<MmcThreadPool>;
}  // namespace mmc
}  // namespace ock

#endif