/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 */
#ifndef MEM_FABRIC_MMC_NET_WAIT_HANDLE_H
#define MEM_FABRIC_MMC_NET_WAIT_HANDLE_H

#include <ctime>
#include <pthread.h>

#include "mmc_net_ctx_store.h"
#include "mmc_mf_acc_api.h"

namespace ock {
namespace mmc {
class NetWaitHandler : public MmcReferable {
public:
    explicit NetWaitHandler(const NetContextStorePtr &ctxStore)
    {
        ctxStore_ = ctxStore.Get();
        if (LIKELY(ctxStore_ != nullptr)) {
            ctxStore_->IncreaseRef();
        }
    }

    ~NetWaitHandler() override
    {
        if (LIKELY(ctxStore_ != nullptr)) {
            ctxStore_->DecreaseRef();
            ctxStore_ = nullptr;
        }
        pthread_cond_destroy(&cond_);
    }

    Result Initialize()
    {
        pthread_condattr_t attr;
        pthread_condattr_init(&attr);
        auto err = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        if (UNLIKELY(err != 0)) {
            MMC_LOG_ERROR("Failed to init pthread condition, error " << err);
            pthread_condattr_destroy(&attr);
            return MMC_ERROR;
        }

        pthread_cond_init(&cond_, &attr);
        pthread_condattr_destroy(&attr);
        return MMC_OK;
    }

    Result TimedWait(int32_t second = UINT32_MAX) noexcept
    {
        pthread_mutex_lock(&mutex_);
        if (notified) {
            pthread_mutex_unlock(&mutex_);
            return MMC_OK;
        }

        struct timespec currentTime{};
        clock_gettime(CLOCK_MONOTONIC, &currentTime);

        struct timespec futureTime{};
        if (currentTime.tv_sec > std::numeric_limits<time_t>::max() - static_cast<time_t>(second)) {
            pthread_mutex_unlock(&mutex_);
            MMC_LOG_ERROR("Time overflow");
            return MMC_ERROR;
        }
        futureTime.tv_sec = currentTime.tv_sec + second;
        futureTime.tv_nsec = currentTime.tv_nsec;
        auto waitResult = pthread_cond_timedwait(&cond_, &mutex_, &futureTime);
        if (waitResult == ETIMEDOUT) {
            pthread_mutex_unlock(&mutex_);
            return MMC_TIMEOUT;
        }

        pthread_mutex_unlock(&mutex_);
        return MMC_OK;
    }

    Result Notify(int32_t result, const MmcAccDataBufPtr &data) noexcept
    {
        pthread_mutex_lock(&mutex_);
        if (notified) {
            pthread_mutex_unlock(&mutex_);
            return MMC_ALREADY_NOTIFIED;
        }

        data_ = data;
        result_ = result;
        pthread_cond_signal(&cond_);
        notified = true;
        pthread_mutex_unlock(&mutex_);
        return MMC_OK;
    }

    inline int32_t GetResult() const
    {
        return result_;
    }

    inline const MmcAccDataBufPtr &Data() const
    {
        return data_;
    }

private:
    NetContextStore *ctxStore_ = nullptr;
    MmcAccDataBufPtr data_;
    int32_t result_ = INT32_MAX;
    bool notified = false;
    pthread_mutex_t mutex_ = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cond_{};
};
} // namespace mmc
} // namespace ock

#endif
