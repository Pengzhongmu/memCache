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
#ifndef MEM_FABRIC_MMC_PERIODIC_TASK_H
#define MEM_FABRIC_MMC_PERIODIC_TASK_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <utility>

#include "mmc_logger.h"

namespace ock {
namespace mmc {

class MmcPeriodicTask {
public:
    using Task = std::function<void()>;

    MmcPeriodicTask() = default;
    ~MmcPeriodicTask()
    {
        Stop();
    }

    MmcPeriodicTask(const MmcPeriodicTask &) = delete;
    MmcPeriodicTask &operator=(const MmcPeriodicTask &) = delete;

    bool Start(std::string name, uint32_t intervalSeconds, Task task)
    {
        if (intervalSeconds == 0 || !task) {
            MMC_LOG_ERROR("Failed to start periodic task, invalid param: name=" << name
                           << ", intervalSeconds=" << intervalSeconds << ", task=" << (task ? "set" : "null"));
            return false;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (running_.load()) {
            MMC_LOG_WARN("Periodic task already running: " << name_);
            return true;
        }

        name_ = std::move(name);
        interval_ = std::chrono::seconds(intervalSeconds);
        task_ = std::move(task);
        stop_.store(false);
        running_.store(true);
        MMC_LOG_INFO("Starting periodic task: " << name_ << ", interval_seconds=" << interval_.count());
        worker_ = std::thread([this]() { Run(); });
        return true;
    }

    void Stop()
    {
        std::thread workerToJoin;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!running_.load()) {
                MMC_LOG_DEBUG("Periodic task not running, skip stop: " << name_);
                return;
            }
            MMC_LOG_INFO("Stopping periodic task: " << name_);
            stop_.store(true);
            workerToJoin = std::move(worker_);
        }
        cv_.notify_all();
        if (workerToJoin.joinable()) {
            workerToJoin.join();
        }
        running_.store(false);
        MMC_LOG_INFO("Periodic task stopped: " << name_);
    }

    bool IsRunning() const
    {
        return running_.load();
    }

private:
    void Run()
    {
        MMC_LOG_INFO("Periodic task worker entered: " << name_);
        while (!stop_.load()) {
            try {
                task_();
            } catch (const std::exception &e) {
                MMC_LOG_ERROR("Periodic task " << name_ << " failed: " << e.what());
            } catch (...) {
                MMC_LOG_ERROR("Periodic task " << name_ << " failed with unknown exception");
            }

            std::unique_lock<std::mutex> lock(mutex_);
            MMC_LOG_DEBUG("Periodic task waiting next round: " << name_ << ", interval_seconds=" << interval_.count());
            cv_.wait_for(lock, interval_, [this]() { return stop_.load(); });
        }
        MMC_LOG_INFO("Periodic task worker exiting: " << name_);
    }

private:
    std::string name_{"periodic_task"};
    std::chrono::seconds interval_{0};
    Task task_;
    std::thread worker_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_{false};
};

} // namespace mmc
} // namespace ock

#endif
