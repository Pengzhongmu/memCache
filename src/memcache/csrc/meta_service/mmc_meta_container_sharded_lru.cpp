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

#ifndef MF_HYBRID_MMC_META_CONTAINER_SHARDED_LRU_H
#define MF_HYBRID_MMC_META_CONTAINER_SHARDED_LRU_H

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <vector>

#include "mmc_meta_container_lru.cpp"

namespace ock {
namespace mmc {

constexpr uint64_t kShardHashBits = 64;
constexpr uint64_t kShardSelectBits = 4;
constexpr uint64_t kShardCount = 1ULL << kShardSelectBits;
constexpr uint64_t kShardSelectShift = kShardHashBits - kShardSelectBits;

template<typename Key, typename Value>
class MmcMetaContainerShardedLRU : public MmcMetaContainer<Key, Value> {
public:
    explicit MmcMetaContainerShardedLRU(std::function<MediaType(const Value &)> getTypeFunc)
    {
        for (uint64_t i = 0; i < kShardCount; ++i) {
            shards_[i] = std::make_unique<MmcMetaContainerLRU<Key, Value>>(getTypeFunc);
        }
    }

    Result Insert(const Key &key, const Value &value) override
    {
        return ShardOf(key).Insert(key, value);
    }

    Result Get(const Key &key, Value &value) override
    {
        return ShardOf(key).Get(key, value);
    }

    Result Erase(const Key &key) override
    {
        return ShardOf(key).Erase(key);
    }

    Result Erase(const Key &key, Value &value) override
    {
        return ShardOf(key).Erase(key, value);
    }

    Result EraseAll(std::function<void(const Key &, const Value &)> removeFunc) override
    {
        for (uint64_t i = 0; i < kShardCount; ++i) {
            shards_[i]->EraseAll(removeFunc);
        }
        return MMC_OK;
    }

    void EraseIf(std::function<bool(const Key &, const Value &)> matchFunc) override
    {
        for (uint64_t i = 0; i < kShardCount; ++i) {
            shards_[i]->EraseIf(matchFunc);
        }
    }

    void IterateIf(std::function<bool(const Key &, const Value &)> matchFunc,
                   std::map<Key, Value> &matchedValues) override
    {
        for (uint64_t i = 0; i < kShardCount; ++i) {
            shards_[i]->IterateIf(matchFunc, matchedValues);
        }
    }

    void GetAllKeys(std::vector<Key> &keys) override
    {
        for (uint64_t i = 0; i < kShardCount; ++i) {
            shards_[i]->GetAllKeys(keys);
        }
    }

    Result Promote(const Key &key) override
    {
        return ShardOf(key).Promote(key);
    }

    Result InsertLru(const Key &key, MediaType type) override
    {
        return ShardOf(key).InsertLru(key, type);
    }

    void MultiLevelElimination(const std::vector<std::pair<uint16_t, uint16_t>> &evictWatermarks,
                               const std::vector<MediaType> &needEvictList,
                               const std::vector<uint16_t> &nowMemoryThresholds,
                               std::function<EvictResult(const Key &, const Value &, MediaType)> moveFunc) override
    {
        for (uint64_t i = 0; i < kShardCount; ++i) {
            shards_[i]->MultiLevelElimination(evictWatermarks, needEvictList, nowMemoryThresholds, moveFunc);
        }
    }

private:
    MmcMetaContainerLRU<Key, Value> &ShardOf(const Key &key)
    {
        uint64_t hash = static_cast<uint64_t>(std::hash<Key>{}(key));
        return *shards_[hash >> kShardSelectShift];
    }

    std::array<std::unique_ptr<MmcMetaContainerLRU<Key, Value>>, kShardCount> shards_;
};

template class MmcMetaContainerShardedLRU<std::string, MmcMemObjMetaPtr>;

template<typename Key, typename Value>
MmcRef<MmcMetaContainer<Key, Value>>
MmcMetaContainer<Key, Value>::Create(std::function<MediaType(const Value &)> GetTypeFunc)
{
    return MmcMakeRef<MmcMetaContainerShardedLRU<Key, Value>>(GetTypeFunc).Get();
}

template class MmcMetaContainer<std::string, MmcMemObjMetaPtr>;

} // namespace mmc
} // namespace ock

#endif // MF_HYBRID_MMC_META_CONTAINER_SHARDED_LRU_H
