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

#ifndef MF_HYBRID_MMC_META_CONTAINER_PQ_H
#define MF_HYBRID_MMC_META_CONTAINER_PQ_H

#include <set>
#include <memory>
#include <unordered_map>

#include "mmc_mem_obj_meta.h"
#include "mf_rwlock.h"
#include "mmc_meta_container.h"

namespace ock {
namespace mmc {

template<typename Key, typename Value>
class MmcMetaContainerPq : public MmcMetaContainer<Key, Value> {
public:
    explicit MmcMetaContainerPq(std::function<MediaType(const Value &)> getTypeFunc) : getTypeFunc_(getTypeFunc) {}

private:
    struct PqEntry {
        Key key_;
        int priority_;
    };

    struct PqEntryCompare {
        bool operator()(const PqEntry &a, const PqEntry &b) const
        {
            if (a.priority_ != b.priority_) {
                return a.priority_ < b.priority_; // lower priority = evicted first = comes first in set
            }
            return a.key_ < b.key_; // tiebreaker for uniqueness
        }
    };

    struct ValuePqItem {
        Value value_;
        MediaType mediaType_;
        int priority_;
        typename std::set<PqEntry, PqEntryCompare>::iterator pqIter_;
    };

    std::unordered_map<Key, ValuePqItem> metaMap_;
    std::set<PqEntry, PqEntryCompare> PQ_[MEDIA_NONE];
    ock::mf::ReadWriteLock pqLock_;
    ock::mf::ReadWriteLock metaLock_;
    std::function<MediaType(const Value &)> getTypeFunc_;

public:
    Result Insert(const Key &key, const Value &value) override
    {
        MMC_LOG_ERROR("Insert(key, value) not supported in MmcMetaContainerPq, use Insert(key, value, priority)");
        return MMC_INVALID_PARAM;
    }

    Result Insert(const Key &key, const Value &value, const int priority)
    {
        ock::mf::WriteGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter != metaMap_.end()) {
            MMC_LOG_WARN("Fail to insert "
                         << key << " into MmcMetaContainerPq. Key already exists. ErrCode: " << MMC_DUPLICATED_OBJECT);
            return MMC_DUPLICATED_OBJECT;
        }

        ock::mf::WriteGuard pqLockGuard(pqLock_);
        MediaType blobType = GetBlobType(value);
        if (blobType == MEDIA_NONE) {
            MMC_LOG_ERROR("Failed to Insert, no medium registered. ");
            return MMC_ERROR;
        }

        PqEntry entry{key, priority};
        auto pqIter = PQ_[blobType].insert(entry);
        ValuePqItem pqItem{value, blobType, priority, pqIter.first};

        auto ret = metaMap_.emplace(key, pqItem);
        if (ret.second) {
            return MMC_OK;
        }
        PQ_[blobType].erase(pqIter.first);
        MMC_LOG_ERROR("Fail to insert " << key << " into MmcMetaContainerPq. ErrCode: " << MMC_ERROR);
        return MMC_ERROR;
    }

    Result Get(const Key &key, Value &value) override
    {
        ock::mf::ReadGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter != metaMap_.end()) {
            value = iter->second.value_;
            return MMC_OK;
        }
        MMC_LOG_DEBUG("Get: Key " << key << " not found in MmcMetaContainerPq. ErrCode: " << MMC_UNMATCHED_KEY);
        return MMC_UNMATCHED_KEY;
    }

    Result Erase(const Key &key) override
    {
        Value value;
        return Erase(key, value);
    }

    Result Erase(const Key &key, Value &value) override
    {
        ock::mf::WriteGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter == metaMap_.end()) {
            MMC_LOG_INFO("Key " << key << " not found in MmcMetaContainerPq. ErrCode: " << MMC_UNMATCHED_KEY);
            return MMC_UNMATCHED_KEY;
        }
        auto valueItem = iter->second;
        value = valueItem.value_;
        if (metaMap_.erase(key) > 0 && valueItem.mediaType_ != MEDIA_NONE) {
            ock::mf::WriteGuard pqLockGuard(pqLock_);
            PQ_[valueItem.mediaType_].erase(valueItem.pqIter_);
            return MMC_OK;
        }
        MMC_LOG_ERROR("Fail to erase " << key << " from MmcMetaContainerPq. ErrCode: " << MMC_ERROR);
        return MMC_ERROR;
    }

    Result EraseAll(std::function<void(const Key &, const Value &)> removeFunc) override
    {
        mf::WriteGuard metaGuard(metaLock_);
        mf::WriteGuard pqGuard(pqLock_);

        for (auto &pair : metaMap_) {
            removeFunc(pair.first, pair.second.value_);
        }

        metaMap_.clear();
        for (MediaType type = MEDIA_HBM; type != MEDIA_NONE; type = MoveDown(type)) {
            PQ_[type].clear();
        }
        return MMC_OK;
    }

    void EraseIf(std::function<bool(const Key &, const Value &)> matchFunc) override
    {
        ock::mf::WriteGuard lockGuard(metaLock_);
        for (auto iter = metaMap_.begin(); iter != metaMap_.end();) {
            if (matchFunc(iter->first, iter->second.value_)) {
                ock::mf::WriteGuard pqLockGuard(pqLock_);
                if (iter->second.mediaType_ != MEDIA_NONE) {
                    PQ_[iter->second.mediaType_].erase(iter->second.pqIter_);
                }
                iter = metaMap_.erase(iter);
            } else {
                ++iter;
            }
        }
    }

    void IterateIf(std::function<bool(const Key &, const Value &)> matchFunc,
                   std::map<Key, Value> &matchedValues) override
    {
        ock::mf::ReadGuard lockGuard(metaLock_);
        for (auto iter = metaMap_.begin(); iter != metaMap_.end();) {
            if (matchFunc(iter->first, iter->second.value_)) {
                matchedValues.emplace(std::make_pair(iter->first, iter->second.value_));
            }
            ++iter;
        }
    }

    void GetAllKeys(std::vector<Key> &keys) override
    {
        ock::mf::ReadGuard lockGuard(metaLock_);
        keys.reserve(metaMap_.size());
        for (const auto &pair : metaMap_) {
            keys.push_back(pair.first);
        }
        MMC_LOG_DEBUG("Retrieved all keys, count=" << keys.size());
    }

    Result Promote(const Key &key) override
    {
        MMC_LOG_ERROR("Promote not supported in MmcMetaContainerPq, use SetPriority");
        return MMC_INVALID_PARAM;
    }

    Result InsertLru(const Key &key, MediaType type) override
    {
        MMC_LOG_ERROR("InsertLru not supported in MmcMetaContainerPq, use Insert(key, value, priority)");
        return MMC_INVALID_PARAM;
    }

    Result SetPriority(const Key &key, const int priority)
    {
        ock::mf::WriteGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter == metaMap_.end()) {
            MMC_LOG_ERROR("SetPriority: Key " << key << " not found in MmcMetaContainerPq. ErrCode: "
                         << MMC_UNMATCHED_KEY);
            return MMC_UNMATCHED_KEY;
        }
        ock::mf::WriteGuard pqLockGuard(pqLock_);
        if (iter->second.mediaType_ != MEDIA_NONE) {
            PQ_[iter->second.mediaType_].erase(iter->second.pqIter_);
        }
        iter->second.priority_ = priority;
        MediaType mediaType = iter->second.mediaType_;
        if (mediaType != MEDIA_NONE) {
            PqEntry entry{key, priority};
            auto pqIter = PQ_[mediaType].insert(entry);
            iter->second.pqIter_ = pqIter.first;
        }
        MMC_LOG_DEBUG("SetPriority: key=" << key << ", priority=" << priority);
        return MMC_OK;
    }

    bool EvictOneLowestPriority(std::function<EvictResult(const Key &, const Value &, MediaType)> moveFunc,
                                const MediaType mediaType)
    {
        if (mediaType == MEDIA_NONE) {
            MMC_LOG_ERROR("Invalid mediaType: " << mediaType);
            return false;
        }
        ock::mf::WriteGuard lockGuard(metaLock_);
        ock::mf::WriteGuard pqLockGuard(pqLock_);
        if (PQ_[mediaType].empty()) {
            MMC_LOG_ERROR("Unable to evict, PQ is empty");
            return false;
        }
        auto pqIter = PQ_[mediaType].begin();
        Key key = pqIter->key_;

        auto mapIter = metaMap_.find(key);
        if (mapIter == metaMap_.end()) {
            PQ_[mediaType].erase(pqIter);
            MMC_LOG_INFO("Key " << key << " not found in MmcMetaContainerPq.");
            return true;
        }

        Value &value = mapIter->second.value_;

        EvictResult res = moveFunc(key, value, mediaType);
        if (res == EvictResult::REMOVE) {
            metaMap_.erase(mapIter);
            PQ_[mediaType].erase(pqIter);
            MMC_LOG_INFO("Key " << key << " was evicted.");
            return true;
        }
        if (res == EvictResult::MOVE_DOWN) {
            PQ_[mediaType].erase(pqIter);
            MediaType lowerType = MoveDown(mediaType);
            if (lowerType != MEDIA_NONE) {
                PqEntry entry{key, mapIter->second.priority_};
                auto newPqIter = PQ_[lowerType].insert(entry);
                mapIter->second.mediaType_ = lowerType;
                mapIter->second.pqIter_ = newPqIter.first;
            } else {
                // No lower level exists — fully remove the entry
                metaMap_.erase(mapIter);
            }
            return true;
        }
        MMC_LOG_ERROR("Failed to evict Key " << key << ", moveFunc failed.");
        return false;
    }

    void MultiLevelElimination(const uint16_t evictThresholdHigh, const uint16_t evictThresholdLow,
                               const std::vector<MediaType> &needEvictList,
                               const std::vector<uint16_t> &nowMemoryThresholds,
                               std::function<EvictResult(const Key &, const Value &, MediaType)> moveFunc) override
    {
        for (size_t i = 0; i < needEvictList.size(); ++i) {
            auto mediaType = needEvictList[i];
            auto nowThreshold = nowMemoryThresholds[i];
            if (mediaType == MEDIA_NONE) {
                MMC_LOG_ERROR("Invalid mediaType: " << mediaType);
                continue;
            }

            pqLock_.LockRead();
            size_t oriNum = PQ_[mediaType].size();
            pqLock_.UnLock();

            const size_t numEvictObjs =
                std::max(std::min(oriNum * (nowThreshold - evictThresholdLow) / evictThresholdHigh, oriNum),
                         static_cast<size_t>(1));

            for (size_t j = 0; j < numEvictObjs; ++j) {
                EvictOneLowestPriority(moveFunc, mediaType);
            }

            MMC_LOG_INFO("Evicted " << numEvictObjs << " keys from " << mediaType << ". Number of keys: " << oriNum
                                    << " => " << (oriNum - numEvictObjs) << ".");
        }
    }

    static MmcRef<MmcMetaContainer<Key, Value>> Create(std::function<MediaType(const Value &)> GetTypeFunc)
    {
        return MmcMakeRef<MmcMetaContainerPq<Key, Value>>(GetTypeFunc).Get();
    }

private:
    MediaType GetBlobType(const Value &value)
    {
        if (getTypeFunc_) {
            return getTypeFunc_(value);
        }
        return MEDIA_NONE;
    }
};

} // namespace mmc
} // namespace ock

#endif // MF_HYBRID_MMC_META_CONTAINER_PQ_H
