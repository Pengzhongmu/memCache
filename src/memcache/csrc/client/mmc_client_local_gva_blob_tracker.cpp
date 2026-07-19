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

#include "mmc_client_local_gva_blob_tracker.h"

#include <limits>

#include "mmc_montotonic.h"

namespace ock {
namespace mmc {
namespace {
constexpr uint64_t kWriteFinishLeaseMs = 300UL * 1000UL;

uint64_t NowMs()
{
    return ock::dagger::Monotonic::TimeUs() / 1000ULL;
}
} // namespace

void LocalGvaBlobTracker::SetName(const std::string &name)
{
    name_ = name;
}

Result LocalGvaBlobTracker::RegisterFromBatchAlloc(const std::string &key, const MmcMemBlobDesc &blob,
                                                   uint64_t operateId)
{
    if (blob.gva_ == UINT64_MAX || blob.size_ == 0) {
        return MMC_INVALID_PARAM;
    }

    LocalGvaBlobInfoPtr info = MmcMakeRef<LocalGvaBlobInfo>();
    MMC_VALIDATE_RETURN(info != nullptr, "failed to alloc LocalGvaBlobInfo", MMC_MALLOC_FAILED);
    info->key = key;
    info->blob = blob;
    info->operateId = operateId;
    info->leaseDeadlineMs = 0;
    std::lock_guard<std::mutex> guard(mutex_);
    auto keyIt = blobStartByKey_.find(info->key);
    if (keyIt != blobStartByKey_.end()) {
        if (keyIt->second != info->blob.gva_) {
            MMC_LOG_ERROR("unexpected! key:" << info->key << ", gva:" << keyIt->second
                                             << ", insert gva:" << info->blob.gva_);
            return MMC_ERROR;
        }
        return MMC_OK;
    }

    if (!intervals_.Add(info->blob.gva_, info->blob.size_, info)) {
        MMC_LOG_ERROR("failed to register gva interval, gva:" << info->blob.gva_ << ", size:" << info->blob.size_);
        return MMC_ERROR;
    }
    blobsByStart_[info->blob.gva_] = info;
    blobStartByKey_[info->key] = info->blob.gva_;
    return MMC_OK;
}

Result LocalGvaBlobTracker::UpdateFromQuery(const std::string &key, const MmcMemBlobDesc &blob, uint64_t operateId,
                                            uint64_t leaseDeadlineMs)
{
    if (blob.gva_ == UINT64_MAX || blob.size_ == 0) {
        return MMC_INVALID_PARAM;
    }

    LocalGvaBlobInfoPtr info = MmcMakeRef<LocalGvaBlobInfo>();
    MMC_VALIDATE_RETURN(info != nullptr, "failed to alloc LocalGvaBlobInfo", MMC_MALLOC_FAILED);
    info->key = key;
    info->blob = blob;
    info->operateId = operateId;
    info->leaseDeadlineMs = leaseDeadlineMs;
    std::lock_guard<std::mutex> guard(mutex_);
    auto keyIt = blobStartByKey_.find(info->key);
    if (keyIt != blobStartByKey_.end()) {
        if (keyIt->second != info->blob.gva_) {
            MMC_LOG_ERROR("unexpected! key:" << info->key << ", gva:" << keyIt->second
                                             << ", insert gva:" << info->blob.gva_);
            return MMC_ERROR;
        }
        auto blobIt = blobsByStart_.find(keyIt->second);
        if (blobIt == blobsByStart_.end() || blobIt->second == nullptr) {
            MMC_LOG_ERROR("unexpected! key:" << info->key << ", gva:" << keyIt->second);
            return MMC_UNMATCHED_KEY;
        }
        if (!blobIt->second->IsReadable()) {
            MMC_LOG_ERROR("unexpected! read before write finish, key:" << info->key << ", gva:" << keyIt->second);
            return MMC_UNMATCHED_STATE;
        }
        return MMC_OK;
    }

    if (!intervals_.Add(info->blob.gva_, info->blob.size_, info)) {
        MMC_LOG_ERROR("failed to register gva interval, gva:" << info->blob.gva_ << ", size:" << info->blob.size_);
        return MMC_ERROR;
    }
    blobsByStart_[info->blob.gva_] = info;
    blobStartByKey_[info->key] = info->blob.gva_;
    return MMC_OK;
}

bool LocalGvaBlobInfo::IsReadable() const
{
    return blob.state_ == READABLE;
}

bool LocalGvaBlobInfo::IsWritable() const
{
    return blob.state_ == ALLOCATED;
}

bool LocalGvaBlobInfo::IsLeaseExpired(uint64_t nowMs) const
{
    return nowMs > leaseDeadlineMs;
}

Result LocalGvaBlobTracker::FindReadLeaseByKey(const std::string &key, LocalGvaBlobInfoPtr &info)
{
    info = nullptr;
    std::lock_guard<std::mutex> guard(mutex_);
    auto keyIt = blobStartByKey_.find(key);
    if (keyIt == blobStartByKey_.end()) {
        MMC_LOG_ERROR("unexpected! key:" << key);
        return MMC_UNMATCHED_KEY;
    }

    auto blobIt = blobsByStart_.find(keyIt->second);
    if (blobIt == blobsByStart_.end() || blobIt->second == nullptr) {
        MMC_LOG_ERROR("unexpected! key:" << key << ", gva:" << keyIt->second);
        return MMC_UNMATCHED_KEY;
    }

    info = blobIt->second;
    if (!info->IsReadable()) {
        MMC_LOG_ERROR("unexpected! key:" << key << ", state:" << info->blob.state_ << ", gva:" << info->blob.gva_);
        return MMC_UNMATCHED_STATE;
    }
    return MMC_OK;
}

Result LocalGvaBlobTracker::FindBlobByKey(const std::string &key, LocalGvaBlobInfoPtr &info)
{
    info = nullptr;
    std::lock_guard<std::mutex> guard(mutex_);
    auto keyIt = blobStartByKey_.find(key);
    if (keyIt == blobStartByKey_.end()) {
        return MMC_UNMATCHED_KEY;
    }

    auto blobIt = blobsByStart_.find(keyIt->second);
    if (blobIt == blobsByStart_.end() || blobIt->second == nullptr) {
        return MMC_UNMATCHED_KEY;
    }

    info = blobIt->second;
    return MMC_OK;
}

Result LocalGvaBlobTracker::FindReadable(uint64_t gva, uint64_t size, LocalGvaBlobInfoPtr &info)
{
    info = nullptr;
    std::lock_guard<std::mutex> guard(mutex_);
    auto *blobInfo = intervals_.Query(gva, size);
    if (blobInfo == nullptr || *blobInfo == nullptr) {
        return MMC_UNMATCHED_KEY;
    }

    info = *blobInfo;
    if (!info->IsReadable()) {
        return MMC_UNMATCHED_STATE;
    }
    if (info->IsLeaseExpired(NowMs())) {
        return MMC_LEASE_EXPIRED;
    }
    return MMC_OK;
}

Result LocalGvaBlobTracker::FindWritable(uint64_t gva, uint64_t size, LocalGvaBlobInfoPtr &info)
{
    info = nullptr;
    std::lock_guard<std::mutex> guard(mutex_);
    auto *blobInfo = intervals_.Query(gva, size);
    if (blobInfo == nullptr || *blobInfo == nullptr) {
        return MMC_UNMATCHED_KEY;
    }

    info = *blobInfo;
    if (!info->IsWritable()) {
        if (info->IsReadable()) {
            return MMC_WRITE_READABLE_BLOB;
        }
        MMC_LOG_ERROR("unexpected! key:" << info->key << ", state:" << info->blob.state_
                                         << ", gva:" << info->blob.gva_);
        return MMC_UNMATCHED_STATE;
    }
    return MMC_OK;
}

void LocalGvaBlobTracker::CollectExpiredReadFinishClaims(uint64_t nowMs, std::vector<LocalGvaBlobInfoPtr> &claimedInfos)
{
    std::vector<LocalGvaBlobInfoPtr> expiredInfos;
    CollectExpired(expiredInfos);
    claimedInfos.clear();
    claimedInfos.reserve(expiredInfos.size());
    for (const auto &info : expiredInfos) {
        if (info == nullptr || !info->IsLeaseExpired(nowMs)) {
            continue;
        }
        claimedInfos.push_back(info);
    }
}

void LocalGvaBlobTracker::CollectExpired(std::vector<LocalGvaBlobInfoPtr> &infos)
{
    infos.clear();
    std::lock_guard<std::mutex> guard(mutex_);
    const uint64_t nowMs = NowMs();
    for (auto &item : blobsByStart_) {
        auto &record = item.second;
        if (record == nullptr || !record->IsReadable() || !record->IsLeaseExpired(nowMs)) {
            continue;
        }
        infos.push_back(record);
    }
}

void LocalGvaBlobTracker::Remove(uint64_t blobStartGva)
{
    std::lock_guard<std::mutex> guard(mutex_);
    auto keyIt = blobsByStart_.find(blobStartGva);
    if (keyIt == blobsByStart_.end()) {
        return;
    }
    (void)intervals_.Remove(keyIt->second->blob.gva_, keyIt->second->blob.size_);
    blobStartByKey_.erase(keyIt->second->key);
    blobsByStart_.erase(keyIt);
}

void LocalGvaBlobTracker::RemoveByKey(const std::string &key)
{
    std::lock_guard<std::mutex> guard(mutex_);
    auto keyIt = blobStartByKey_.find(key);
    if (keyIt == blobStartByKey_.end()) {
        return;
    }
    uint64_t gva = keyIt->second;
    auto blobIt = blobsByStart_.find(gva);
    if (blobIt != blobsByStart_.end() && blobIt->second != nullptr) {
        (void)intervals_.Remove(gva, blobIt->second->blob.size_);
    }
    blobsByStart_.erase(gva);
    blobStartByKey_.erase(keyIt);
}

void LocalGvaBlobTracker::MarkWriteSuccess(uint64_t blobStartGva)
{
    std::lock_guard<std::mutex> guard(mutex_);
    auto it = blobsByStart_.find(blobStartGva);
    if (it == blobsByStart_.end() || it->second == nullptr) {
        return;
    }

    auto &info = *it->second.Get();
    info.blob.state_ = READABLE;
    info.leaseDeadlineMs = NowMs() + kWriteFinishLeaseMs;
}

void LocalGvaBlobTracker::Clear()
{
    std::lock_guard<std::mutex> guard(mutex_);
    blobsByStart_.clear();
    blobStartByKey_.clear();
    intervals_.Clear();
}
} // namespace mmc
} // namespace ock
