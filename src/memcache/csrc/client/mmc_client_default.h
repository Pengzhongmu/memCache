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
#ifndef MEM_FABRIC_MMC_CLIENT_DEFAULT_H
#define MEM_FABRIC_MMC_CLIENT_DEFAULT_H

#include <atomic>
#include <condition_variable>
#include <memory>
#include <thread>

#include "mmc_common_includes.h"
#include "mmc_meta_net_client.h"
#include "mmc_def.h"
#include "mmc_bm_proxy.h"
#include "mmc_interval_map.h"
#include "mmc_ubs_io_proxy.h"
#include "mmc_thread_pool.h"
#include "mmc_msg_client_meta.h"
#include "mmc_periodic_task.h"

namespace ock {
namespace mmc {
class MmcClientDefault : public MmcReferable {
public:
    ~MmcClientDefault() override = default;

    Result Start(const mmc_client_config_t &config);

    void Stop();

    const std::string &Name() const;

    Result Put(const char *key, mmc_buffer *buf, mmc_put_options &options, uint32_t flags);

    Result Get(const char *key, mmc_buffer *buf, uint32_t flags);

    Result Put(const std::string &key, const MmcBufferArray &bufArr, mmc_put_options &options, uint32_t flags);

    Result Get(const std::string &key, const MmcBufferArray &bufArr, uint32_t flags);

    Result BatchPut(const std::vector<std::string> &keys, const std::vector<mmc_buffer> &bufs, mmc_put_options &options,
                    uint32_t flags, std::vector<int> &batchResult);

    Result BatchGet(const std::vector<std::string> &keys, std::vector<mmc_buffer> &bufs, uint32_t flags,
                    std::vector<int> &batchResult);

    Result BatchPut(const std::vector<std::string> &keys, const std::vector<MmcBufferArray> &bufArrs,
                    mmc_put_options &options, uint32_t flags, std::vector<int> &batchResult);

    Result BatchGet(const std::vector<std::string> &keys, const std::vector<MmcBufferArray> &bufArrs, uint32_t flags,
                    std::vector<int> &batchResult);

    Result Remove(const char *key, uint32_t flags) const;

    Result BatchRemove(const std::vector<std::string> &keys, std::vector<Result> &remove_results, uint32_t flags) const;

    Result RemoveAll(uint32_t flags) const;

    Result IsExist(const std::string &key, uint32_t flags) const;

    Result BatchIsExist(const std::vector<std::string> &keys, std::vector<int32_t> &exist_results,
                        uint32_t flags) const;

    Result Query(const std::string &key, mmc_data_info &query_info, uint32_t flags);

    Result BatchQuery(const std::vector<std::string> &keys, std::vector<mmc_data_info> &query_infos,
                      uint32_t flags);

    Result BatchMalloc(const std::vector<std::string> &keys, const std::vector<size_t> &sizes,
                       const mmc_put_options &options, std::vector<uintptr_t> &gvas);

    Result BatchCopy(std::vector<void *> &gvas, std::vector<void *> &buffers, std::vector<size_t> &sizes,
                     const int32_t direct);

    Result RegisterBuffer(uint64_t addr, uint64_t size);

    Result UnRegisterBuffer(uint64_t addr, uint64_t size);

    uint32_t RankId() const
    {
        return rankId_;
    }

    static Result RegisterInstance()
    {
        std::lock_guard<std::mutex> lock(gClientHandlerMtx);
        if (gClientHandler != nullptr) {
            MMC_LOG_INFO("client handler already registered");
            return MMC_OK;
        }
        gClientHandler = new (std::nothrow) MmcClientDefault("mmc_client");
        if (gClientHandler == nullptr) {
            MMC_LOG_ERROR("alloc client handler failed");
            return MMC_ERROR;
        }
        return MMC_OK;
    }

    static Result UnregisterInstance()
    {
        std::lock_guard<std::mutex> lock(gClientHandlerMtx);
        if (gClientHandler == nullptr) {
            MMC_LOG_INFO("client handler already unregistered");
            return MMC_OK;
        }
        delete gClientHandler;
        gClientHandler = nullptr;
        return MMC_OK;
    }

    static MmcClientDefault *GetInstance()
    {
        std::lock_guard<std::mutex> lock(gClientHandlerMtx);
        return gClientHandler;
    }

private:
    explicit MmcClientDefault(const std::string &name) : name_(name) {}
    explicit MmcClientDefault(const MmcClientDefault &) = delete;
    MmcClientDefault &operator=(const MmcClientDefault &) = delete;

    inline uint32_t RankId(const affinity_policy &policy);
    Result PrepareAllocOpt(const uint64_t blobSize, const mmc_put_options &options, uint32_t flags,
                           AllocOptions &allocOpt);
    Result PrepareBlob(const MmcBufferArray &bufArr, const MmcMemBlobDesc &blob, MediaType &mediaType,
                       BatchCopyDesc &copyDesc, bool blobIsSrc);
    Result PrepareMultiBlobs(const MmcBufferArray &bufArr, const std::vector<MmcMemBlobDesc> &blobs,
                             MediaType &mediaType, BatchCopyDesc &copyDesc, bool blobIsSrc);
    Result PutData2Blobs(const std::vector<std::string> &keys, const std::vector<MmcBufferArray> &bufArrs,
                         const BatchAllocResponse &allocResponse, std::vector<int> &batchResult);
    void WaitFeatures(std::vector<std::tuple<uint32_t, uint32_t, std::future<int32_t>>> &futures,
                      std::vector<int> &batchResult);
    void SyncUpdateState(BatchUpdateRequest &updateRequest);
    void AsyncUpdateState(BatchUpdateRequest &updateRequest);
    Result SyncUpdateBlobByGva(BatchUpdateBlobRequest &updateRequest);
    std::future<int32_t> SubmitPutTask(BatchCopyDesc &copyDesc, MediaType mediaType, bool asyncExec);
    std::future<int32_t> SubmitGetTask(BatchCopyDesc &copyDesc, MediaType mediaType, bool asyncExec);
    Result BatchDataOperation(std::vector<void *> &gvas, std::vector<void *> &buffers, std::vector<size_t> &sizes,
                              int32_t direct);
    Result BatchCopyWritePath(std::vector<void *> &gvas, std::vector<void *> &buffers,
                              std::vector<size_t> &sizes, int32_t direct);
    Result BatchCopyReadPath(std::vector<void *> &gvas, std::vector<void *> &buffers,
                             std::vector<size_t> &sizes, int32_t direct);
    Result NotifyUpdateBlobByGva(const std::vector<void *> &gvas, const std::vector<size_t> &sizes,
                                 const std::vector<BlobActionResult> &actions);
    Result StartPeriodicTask(const std::string &taskName, uint32_t intervalSeconds, MmcPeriodicTask::Task task);
    void StopPeriodicTask();
    void ProcessExpiredReadLeases();
    Result ExecuteConcurrently(const std::vector<void *> &gvas, const std::vector<void *> &buffers,
                               const std::vector<size_t> &sizes, bool isPut, MediaType mediaType, size_t chunkSize);
    struct LocalGvaBlobInfo : public MmcReferable {
        std::string key{};
        MmcMemBlobDesc blob{};
        bool readable{false};
        uint64_t operateId{0};
        uint64_t leaseDeadlineMs{0};
        bool readStartSent{false};
        std::atomic<bool> readFinishInFlight{false};
        std::atomic<bool> removed{false};
        std::map<uint64_t, uint64_t> holes{};
        mutable std::mutex mutex{};

        bool IsWritable() const;
        bool IsReadable() const;
        bool IsLeaseExpired(uint64_t nowMs) const;
        Result ConsumePendingHole(uint64_t gva, uint64_t size, size_t &remainingHoleCount);
        bool TryClaimReadFinish();
    };
    using LocalGvaBlobInfoPtr = MmcRef<LocalGvaBlobInfo>;

    class LocalGvaBlobTracker {
    public:
        Result RegisterFromBatchAlloc(const std::string &key, const MmcMemBlobDesc &blob);
        Result UpdateFromQuery(const std::string &key, const MmcMemBlobDesc &blob, uint64_t operateId,
                               uint64_t leaseDeadlineMs);
        Result FindWritable(uint64_t gva, uint64_t size, LocalGvaBlobInfoPtr &info);
        Result FindReadable(uint64_t gva, uint64_t size, LocalGvaBlobInfoPtr &info);
        void MarkWriteSuccess(uint64_t blobStartGva);
        void CollectExpired(std::vector<LocalGvaBlobInfoPtr> &infos);
        void Remove(uint64_t blobStartGva);
        void Clear();

    private:
        static void ResetReadHoles(LocalGvaBlobInfo &info);
        void RemoveBlobLocked(uint64_t blobStartGva);
        Result UpsertBlobLocked(const LocalGvaBlobInfoPtr &info);

        std::mutex mutex_{};
        std::unordered_map<uint64_t, LocalGvaBlobInfoPtr> blobsByStart_{};
        std::unordered_map<std::string, uint64_t> blobStartByKey_{};
        MmcIntervalMap<LocalGvaBlobInfoPtr> intervals_{};
    };
    Result FinalizeWriteTracking(const std::vector<void *> &gvas, const std::vector<size_t> &sizes,
                                 const std::vector<LocalGvaBlobInfoPtr> &writeInfos, Result putResult,
                                 Result updateRet);
    void CollectExpiredReadFinishClaims(uint64_t nowMs, std::vector<LocalGvaBlobInfoPtr> &claimedInfos);
    Result ConsumeReadRangesAndCollectClaims(const std::vector<void *> &gvas, const std::vector<size_t> &sizes,
                                             const std::vector<LocalGvaBlobInfoPtr> &readInfos,
                                             bool &hasLeaseExpired,
                                             std::vector<LocalGvaBlobInfoPtr> &claimedInfos);
    void BuildReadFinishRequestsByOperateId(const std::vector<LocalGvaBlobInfoPtr> &claimedInfos,
                                            std::vector<BatchUpdateRequest> &requests);
    Result NotifyReadFinishClaims(const std::vector<LocalGvaBlobInfoPtr> &claimedInfos);

    // UBS IO相关数据结构
    struct UbsIoBatchGetData {
        const std::vector<std::string> &keys;
        const std::vector<MmcBufferArray> &bufArrs;
        std::vector<int> &batchResult;
        std::vector<std::string> &ubsIoKeys;
        std::vector<void*> &bufs;
        std::vector<std::string> &fallbackKeys;
        std::vector<mmc_buffer> &fallbackBuffers;
    };

    void ProcessUbsIoBatchGetWithHBM(UbsIoBatchGetData &data);

private:
    static std::mutex gClientHandlerMtx;
    static MmcClientDefault *gClientHandler;
    std::mutex mutex_;
    bool started_ = false;
    bool ubsIoEnable_ = false;
    MetaNetClientPtr metaNetClient_;
    MmcBmProxyPtr bmProxy_;
    MmcUbsIoProxyPtr ubsIoProxy_;
    std::string name_;
    uint32_t rankId_{UINT32_MAX};
    uint32_t rpcRetryTimeOut_ = 0;
    uint64_t defaultTtlMs_ = MMC_DATA_TTL_MS;
    MmcThreadPoolPtr threadPool_;
    MmcThreadPoolPtr readThreadPool_;
    bool aggregateIO_{false};
    size_t aggregateNum_{0};
    MmcThreadPoolPtr writeThreadPool_;
    uint64_t batchChunkSize_ = 0;
    uint32_t batchChunkCount_ = 0;
    LocalGvaBlobTracker gvaBlobTracker_{};
    std::unique_ptr<MmcPeriodicTask> periodicTask_;
};

uint32_t MmcClientDefault::RankId(const affinity_policy &policy)
{
    if (policy == NATIVE_AFFINITY) {
        return rankId_;
    } else {
        MMC_LOG_ERROR("affinity policy " << policy << " not supported");
        return 0;
    }
}
using MmcClientDefaultPtr = MmcRef<MmcClientDefault>;
} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MMC_CLIENT_DEFAULT_H
