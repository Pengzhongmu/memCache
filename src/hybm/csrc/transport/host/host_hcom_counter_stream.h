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

#ifndef MEMFABRIC_HYBRID_HCOM_WAITER_H
#define MEMFABRIC_HYBRID_HCOM_WAITER_H

#include <mutex>
#include <atomic>
#include <condition_variable>

class HostHcomCounterStream {
public:
    explicit HostHcomCounterStream(int32_t num) : num_{num} {}

    void FinishOne();
    void SubmitTasks(int32_t taskNum = 1);
    void Abort();
    void Reset();
    void Synchronize(int32_t task);

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    int32_t num_;
};

using HcomCounterStreamPtr = std::shared_ptr<HostHcomCounterStream>;

inline void HostHcomCounterStream::FinishOne()
{
    std::unique_lock<std::mutex> lock(mutex_);
    if (--num_ == 0) {
        cv_.notify_all();
    }
}

inline void HostHcomCounterStream::SubmitTasks(int32_t taskNum)
{
    std::unique_lock<std::mutex> lock(mutex_);
    num_ += taskNum;
}

inline void HostHcomCounterStream::Reset()
{
    std::unique_lock<std::mutex> lock(mutex_);
    num_ = 0;
}

inline void HostHcomCounterStream::Abort()
{
    cv_.notify_all();
}

inline void HostHcomCounterStream::Synchronize([[maybe_unused]] int32_t task)
{
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return num_ <= 0; });
}

#endif // MEMFABRIC_HYBRID_HCOM_WAITER_H