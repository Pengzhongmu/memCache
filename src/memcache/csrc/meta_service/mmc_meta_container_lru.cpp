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

#ifndef MF_HYBRID_MMC_META_CONTAINER_LRU_H
#define MF_HYBRID_MMC_META_CONTAINER_LRU_H

#include <algorithm>
#include <unordered_map>

#include "mmc_mem_obj_meta.h"
#include "mf_rwlock.h"
#include "mmc_meta_container.h"

namespace ock {
namespace mmc {

template<typename Key, typename Value>
class MmcMetaContainerLRU : public MmcMetaContainer<Key, Value> {
private:
    struct ValueLruItem {
        Value value_;
        MediaType mediaType_;
        const Key *keyPtr_;
        ValueLruItem *prev_;
        ValueLruItem *next_;
        ValueLruItem(const Value &value, MediaType mediaType)
            : value_(value), mediaType_(mediaType), keyPtr_(nullptr), prev_(nullptr), next_(nullptr)
        {}
    };

    class LruList {
    public:
        LruList() = default;
        LruList(const LruList &) = delete;
        LruList &operator=(const LruList &) = delete;

        void PushFront(ValueLruItem *item)
        {
            if (head_ == nullptr) {
                item->prev_ = nullptr;
                item->next_ = nullptr;
                head_ = tail_ = item;
            } else {
                item->prev_ = nullptr;
                item->next_ = head_;
                head_->prev_ = item;
                head_ = item;
            }
            ++size_;
        }

        void Erase(ValueLruItem *item)
        {
            if (item->prev_ != nullptr) {
                item->prev_->next_ = item->next_;
            } else {
                head_ = item->next_;
            }
            if (item->next_ != nullptr) {
                item->next_->prev_ = item->prev_;
            } else {
                tail_ = item->prev_;
            }
            --size_;
        }

        bool Empty() const
        {
            return size_ == 0;
        }
        size_t Size() const
        {
            return size_;
        }
        ValueLruItem *Back() const
        {
            return tail_;
        }

        void Clear()
        {
            head_ = nullptr;
            tail_ = nullptr;
            size_ = 0;
        }

    private:
        ValueLruItem *head_ = nullptr;
        ValueLruItem *tail_ = nullptr;
        size_t size_ = 0;
    };

public:
    explicit MmcMetaContainerLRU(std::function<MediaType(const Value &)> getTypeFunc) : getTypeFunc_(getTypeFunc) {}

private:
    std::unordered_map<Key, ValueLruItem> metaMap_;
    LruList lruLists_[MEDIA_NONE];
    ock::mf::ReadWriteLock lruLock_;
    ock::mf::ReadWriteLock metaLock_;
    std::function<MediaType(const Value &)> getTypeFunc_;

public:
    Result Insert(const Key &key, const Value &value) override
    {
        ock::mf::WriteGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter != metaMap_.end()) {
            return MMC_DUPLICATED_OBJECT;
        }

        // insert into LRU and create lruItem
        ock::mf::WriteGuard lrucLockGuard(lruLock_);
        MediaType blobType = GetBlobType(value);
        if (blobType == MEDIA_NONE) {
            MMC_LOG_ERROR("Failed to Insert, no medium registered. ");
            return MMC_ERROR;
        }
        MediaType lruType = blobType != MEDIA_SSD ? blobType : MEDIA_NONE;
        auto ret = metaMap_.try_emplace(key, value, lruType);
        if (!ret.second) {
            MMC_LOG_ERROR("Fail to insert " << key << " into MmcMetaContainer. ErrCode: " << MMC_ERROR);
            return MMC_ERROR;
        }
        ValueLruItem &item = ret.first->second;
        item.keyPtr_ = &ret.first->first;
        if (lruType != MEDIA_NONE) {
            lruLists_[lruType].PushFront(&item);
        }
        return MMC_OK;
    }

    Result Get(const Key &key, Value &value) override
    {
        ock::mf::ReadGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter != metaMap_.end()) {
            value = iter->second.value_;
            return MMC_OK;
        }
        MMC_LOG_DEBUG("Get: Key " << key << " not found in MmcMetaContainer. ErrCode: " << MMC_UNMATCHED_KEY);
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
            MMC_LOG_DEBUG("Key " << key << " not found in MmcMetaContainer. ErrCode: " << MMC_UNMATCHED_KEY);
            return MMC_UNMATCHED_KEY;
        }
        value = iter->second.value_;
        if (iter->second.mediaType_ != MEDIA_NONE) {
            ock::mf::WriteGuard lruLockGuard(lruLock_);
            lruLists_[iter->second.mediaType_].Erase(&iter->second);
        }
        metaMap_.erase(iter);
        return MMC_OK;
    }

    Result EraseAll(std::function<void(const Key &, const Value &)> removeFunc) override
    {
        mf::WriteGuard metaGuard(metaLock_);
        mf::WriteGuard lruGuard(lruLock_);

        for (auto &pair : metaMap_) {
            removeFunc(pair.first, pair.second.value_);
        }

        metaMap_.clear();
        for (MediaType type = MEDIA_HBM; type != MEDIA_NONE; type = MoveDown(type)) {
            lruLists_[type].Clear();
        }
        return MMC_OK;
    }

    void EraseIf(std::function<bool(const Key &, const Value &)> matchFunc) override
    {
        ock::mf::WriteGuard lockGuard(metaLock_);
        for (auto iter = metaMap_.begin(); iter != metaMap_.end();) {
            if (matchFunc(iter->first, iter->second.value_)) {
                ock::mf::WriteGuard lruLockGuard(lruLock_);
                if (iter->second.mediaType_ != MEDIA_NONE) {
                    lruLists_[iter->second.mediaType_].Erase(&iter->second);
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
        for (auto iter = metaMap_.begin(); iter != metaMap_.end(); ++iter) {
            if (matchFunc(iter->first, iter->second.value_)) {
                matchedValues.emplace(std::make_pair(iter->first, iter->second.value_));
            }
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

    Result Promote(const Key &key)
    {
        ock::mf::ReadGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter == metaMap_.end()) {
            MMC_LOG_ERROR("Promote: Key " << key << " not found in MmcMetaContainer. ErrCode: " << MMC_UNMATCHED_KEY);
            return MMC_UNMATCHED_KEY;
        }
        if (iter->second.mediaType_ == MEDIA_NONE) {
            MMC_LOG_DEBUG("Skipped promotion for key=" << key << ", mediaType is NONE (key in transition)");
            return MMC_OK;
        }
        UpdateLRU(iter->second);
        return MMC_OK;
    }

    Result InsertLru(const Key &key, MediaType type)
    {
        ock::mf::ReadGuard lockGuard(metaLock_);
        auto iter = metaMap_.find(key);
        if (iter != metaMap_.end()) {
            ock::mf::WriteGuard lockGuard(lruLock_);
            if (iter->second.mediaType_ != MEDIA_NONE) {
                lruLists_[iter->second.mediaType_].Erase(&iter->second);
                iter->second.mediaType_ = MEDIA_NONE;
            }
            if (type != MEDIA_NONE && type != MEDIA_SSD) {
                iter->second.mediaType_ = type;
                lruLists_[type].PushFront(&iter->second);
            }
            MMC_LOG_DEBUG("Inserted LRU entry, key=" << key << ", type=" << type);
            return MMC_OK;
        }
        MMC_LOG_ERROR("insert lru: Key " << key << " not found. ErrCode: " << MMC_UNMATCHED_KEY);
        return MMC_UNMATCHED_KEY;
    }

    bool EvictOneLeastRecentlyUsed(std::function<EvictResult(const Key &, const Value &, MediaType)> moveFunc,
                                   const MediaType mediaType)
    {
        if (mediaType == MEDIA_NONE) {
            MMC_LOG_ERROR("Invalid mediaType: " << mediaType);
            return false;
        }
        ock::mf::WriteGuard lockGuard(metaLock_);
        ock::mf::WriteGuard lruLockGuard(lruLock_);
        if (lruLists_[mediaType].Empty()) {
            MMC_LOG_ERROR("Unable to evict, LRU list is empty");
            return false;
        }
        ValueLruItem *node = lruLists_[mediaType].Back();
        Key key = *node->keyPtr_;

        // 1、查找value
        auto mapIter = metaMap_.find(key);
        if (mapIter == metaMap_.end()) {
            lruLists_[mediaType].Erase(node);
            MMC_LOG_INFO("Key " << key << " not found in MmcMetaContainer.");
            return true;
        }

        // 2、删除map和lru
        Value &value = mapIter->second.value_;

        // 3、回调处理key，value
        EvictResult res = moveFunc(key, value, mediaType);
        if (res == EvictResult::REMOVE) {
            lruLists_[mediaType].Erase(node);
            metaMap_.erase(mapIter);
            MMC_LOG_INFO("Key " << key << " was evicted.");
            return true;
        }
        if (res == EvictResult::MOVE_DOWN) {
            // 从当前level的lru删去，标记type为NONE，待move完成，再更新回来
            lruLists_[mediaType].Erase(node);
            mapIter->second.mediaType_ = MEDIA_NONE;
            return true;
        }
        MMC_LOG_ERROR("Failed to evict Key " << key << ", moveFunc failed.");
        return false;
    }

    void MultiLevelElimination(const std::vector<std::pair<uint16_t, uint16_t>> &evictWatermarks,
                               const std::vector<MediaType> &needEvictList,
                               const std::vector<uint16_t> &nowMemoryThresholds,
                               std::function<EvictResult(const Key &, const Value &, MediaType)> moveFunc)
    {
        for (size_t i = 0; i < needEvictList.size(); ++i) {
            auto mediaType = needEvictList[i];
            auto nowThreshold = nowMemoryThresholds[i];
            if (mediaType >= MEDIA_NONE || mediaType == MEDIA_SSD) {
                MMC_LOG_ERROR("Invalid mediaType: " << mediaType);
                continue;
            }

            uint16_t high = evictWatermarks[mediaType].first;
            uint16_t low = evictWatermarks[mediaType].second;
            if (high == 0) {
                MMC_LOG_WARN("Skip eviction for mediaType=" << mediaType << ", evictThresholdHigh is 0");
                continue;
            }

            lruLock_.LockRead();
            size_t oriNum = lruLists_[mediaType].Size();
            lruLock_.UnLock();

            const size_t numEvictObjs =
                std::max(std::min(oriNum * (nowThreshold - low) / high, oriNum), static_cast<size_t>(1));

            for (size_t j = 0; j < numEvictObjs; ++j) {
                EvictOneLeastRecentlyUsed(moveFunc, mediaType);
            }

            MMC_LOG_INFO("Evicted " << numEvictObjs << " keys from " << mediaType << ". Number of keys: " << oriNum
                                    << " => " << (oriNum - numEvictObjs) << ".");
        }
    }

private:
    void UpdateLRU(ValueLruItem &lruItem)
    {
        // 只支持在同层级内部更新
        if (lruItem.mediaType_ != MEDIA_NONE) {
            ock::mf::WriteGuard lockGuard(lruLock_);
            lruLists_[lruItem.mediaType_].Erase(&lruItem);
            lruLists_[lruItem.mediaType_].PushFront(&lruItem);
        }
    }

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

#endif // MF_HYBRID_MMC_META_CONTAINER_LRU_H
