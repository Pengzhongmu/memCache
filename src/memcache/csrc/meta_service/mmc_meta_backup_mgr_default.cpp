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

#include "mmc_meta_backup_mgr_default.h"

#include "mmc_meta_backup_mgr_factory.h"
#include "mmc_msg_client_meta.h"
#include "mmc_ptracer.h"

namespace ock {
namespace mmc {

std::map<std::string, MmcRef<MMCMetaBackUpMgr>> MMCMetaBackUpMgrFactory::instances_;
std::mutex MMCMetaBackUpMgrFactory::instanceMutex_;

void MMCMetaBackUpMgrDefault::BackupThreadFunc()
{
    auto interval = std::chrono::milliseconds(asyncFlushIntervalMs_);
    while (true) {
        {
            std::unique_lock<std::mutex> lock(backupThreadLock_);
            backupThreadCv_.wait_for(lock, interval, [this] { return backupList_.size() || !started_; });
        }
        if (!started_) {
            MMC_LOG_INFO("backup thread destroy, thread id " << pthread_self());
            break;
        }
        MMC_LOG_DEBUG("MMCMetaBackU thread will backup count " << backupList_.size() << " thread id "
                                                               << pthread_self());

        SendBackup2Local();
    }
}

void MMCMetaBackUpMgrDefault::SendBackup2Local()
{
    MetaReplicateRequest request;
    Response response;
    uint32_t haveCount = 1;
    std::vector<uint32_t> ops;
    std::vector<std::string> keys;
    std::vector<MmcMemBlobDesc> blobs;
    uint32_t rank;
    while (haveCount && started_) {
        {
            std::lock_guard<std::mutex> lg(backupListLock_);
            rank = PopMetas2Backup(ops, keys, blobs);
            haveCount = backupList_.size();
            MMC_LOG_DEBUG("BackupThreadFunc bm rank=" << rank);
        }
        if (metaNetServer_ == nullptr) {
            MMC_LOG_WARN("MMCMetaBackUpMgr back up net not start");
            continue;
        }

        if (!keys.empty()) {
            request.ops_ = std::move(ops);
            request.keys_ = std::move(keys);
            request.blobs_ = std::move(blobs);
            if (asyncFlushEnabled_ && isSsdAvailableFunc_) {
                request.asyncFlush_ = isSsdAvailableFunc_(rank);
            }
            MMC_LOG_DEBUG("Backup flush rank=" << rank << " keys=" << request.keys_.size()
                                               << " asyncFlush=" << request.asyncFlush_);
            TP_TRACE_BEGIN(TP_MMC_META_ASYNC_FLUSH_RPC);
            Result ret = metaNetServer_->SyncCall(rank, request, response, 60);
            TP_TRACE_END(TP_MMC_META_ASYNC_FLUSH_RPC, ret);
            if (ret != MMC_OK) {
                MMC_LOG_ERROR("mmc meta back up failed, bm rank " << rank << ", keys: " << request.KeysString());
            } else if (!response.asyncFlushBlobs_.empty() && onAsyncFlushComplete_) {
                onAsyncFlushComplete_(rank, response.asyncFlushBlobs_);
            }
        }
    }
}

uint32_t MMCMetaBackUpMgrDefault::PopMetas2Backup(std::vector<uint32_t> &ops, std::vector<std::string> &keys,
                                                  std::vector<MmcMemBlobDesc> &blobs)
{
    TP_TRACE_BEGIN(TP_MMC_META_POP_BACKUP);
    ops.clear();
    keys.clear();
    blobs.clear();

    uint32_t rank = UINT32_MAX;
    if (!backupList_.empty()) {
        rank = backupList_.front().desc_.rank_;
    }

    uint32_t count = 0;
    auto it = backupList_.begin();
    while (it != backupList_.end()) {
        const auto &opInfo = *it;
        if (opInfo.desc_.rank_ == rank) {
            ops.push_back(opInfo.op_);
            keys.push_back(opInfo.key_);
            blobs.push_back(opInfo.desc_);
            it = backupList_.erase(it);
            count++;
        } else {
            ++it;
        }
        if (count >= asyncFlushBatchLimit_) {
            break;
        }
    }
    TP_TRACE_END(TP_MMC_META_POP_BACKUP, rank != UINT32_MAX ? MMC_OK : MMC_UNMATCHED_KEY);
    return rank;
}

} // namespace mmc
} // namespace ock
