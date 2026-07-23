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
#include "mmc_meta_container_lru.cpp"
#include "mmc_mem_obj_meta.h"
#include "mmc_meta_container.h"
#include "gtest/gtest.h"
#include <thread>
#include <vector>
#include <atomic>
#include <algorithm>

using namespace ock::mmc;
using namespace testing;

class TestMmcMetaContainerLRU : public Test {
protected:
    using Container = MmcMetaContainerLRU<std::string, int>;
    std::unique_ptr<Container> container;

    void SetUp() override
    {
        auto GetTypeFunc = [](const int &value) -> MediaType { return MEDIA_DRAM; };
        container = std::make_unique<Container>(GetTypeFunc);
    }
};

TEST_F(TestMmcMetaContainerLRU, InsertAndGet)
{
    EXPECT_EQ(container->Insert("key1", 100), MMC_OK);
    EXPECT_EQ(container->Insert("key2", 200), MMC_OK);
    EXPECT_EQ(container->Insert("key1", 300), MMC_DUPLICATED_OBJECT);

    int value;
    EXPECT_EQ(container->Get("key1", value), MMC_OK);
    EXPECT_EQ(value, 100);
    EXPECT_EQ(container->Get("key2", value), MMC_OK);
    EXPECT_EQ(value, 200);
    EXPECT_EQ(container->Get("key3", value), MMC_UNMATCHED_KEY);
}

TEST_F(TestMmcMetaContainerLRU, Erase)
{
    container->Insert("key1", 100);
    container->Insert("key2", 200);

    EXPECT_EQ(container->Erase("key1"), MMC_OK);

    int value;
    EXPECT_EQ(container->Get("key1", value), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Erase("key3"), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Get("key2", value), MMC_OK);
    EXPECT_EQ(value, 200);
}

TEST_F(TestMmcMetaContainerLRU, EvictOneLeastRecentlyUsedRemovesOldest)
{
    constexpr int valueFirst = 1;
    constexpr int valueSecond = 2;
    constexpr int valueThird = 3;
    container->Insert("k1", valueFirst);
    container->Insert("k2", valueSecond);
    container->Insert("k3", valueThird);

    std::string evictedKey;
    auto moveFunc = [&evictedKey](const std::string &key, const int &, MediaType) {
        evictedKey = key;
        return EvictResult::REMOVE;
    };
    EXPECT_TRUE(container->EvictOneLeastRecentlyUsed(moveFunc, MEDIA_DRAM));
    EXPECT_EQ(evictedKey, "k1");

    int value = 0;
    EXPECT_EQ(container->Get("k1", value), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Get("k2", value), MMC_OK);
    EXPECT_EQ(value, valueSecond);
    EXPECT_EQ(container->Get("k3", value), MMC_OK);
    EXPECT_EQ(value, valueThird);
}

TEST_F(TestMmcMetaContainerLRU, PromoteKeepsKeyFromEviction)
{
    container->Insert("k1", 1);
    container->Insert("k2", 2);
    container->Insert("k3", 3);

    EXPECT_EQ(container->Promote("k1"), MMC_OK);

    std::string evictedKey;
    auto moveFunc = [&evictedKey](const std::string &key, const int &, MediaType) {
        evictedKey = key;
        return EvictResult::REMOVE;
    };
    EXPECT_TRUE(container->EvictOneLeastRecentlyUsed(moveFunc, MEDIA_DRAM));
    EXPECT_EQ(evictedKey, "k2");

    int value = 0;
    EXPECT_EQ(container->Get("k1", value), MMC_OK);
    EXPECT_EQ(container->Get("k2", value), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Get("k3", value), MMC_OK);
}

TEST_F(TestMmcMetaContainerLRU, InsertLruMovesKeyBetweenMedia)
{
    container->Insert("k1", 1);
    EXPECT_EQ(container->InsertLru("k1", MEDIA_HBM), MMC_OK);

    std::string evictedKey;
    auto moveFunc = [&evictedKey](const std::string &key, const int &, MediaType) {
        evictedKey = key;
        return EvictResult::REMOVE;
    };
    EXPECT_TRUE(container->EvictOneLeastRecentlyUsed(moveFunc, MEDIA_HBM));
    EXPECT_EQ(evictedKey, "k1");

    EXPECT_FALSE(container->EvictOneLeastRecentlyUsed(moveFunc, MEDIA_DRAM));
}

TEST_F(TestMmcMetaContainerLRU, EvictAllKeysInList)
{
    constexpr int keyCount = 5;
    for (int i = 0; i < keyCount; ++i) {
        container->Insert(std::string("k") + std::to_string(i), i);
    }

    int removedCount = 0;
    auto moveFunc = [&removedCount](const std::string &, const int &, MediaType) {
        ++removedCount;
        return EvictResult::REMOVE;
    };
    for (int i = 0; i < keyCount; ++i) {
        EXPECT_TRUE(container->EvictOneLeastRecentlyUsed(moveFunc, MEDIA_DRAM));
    }
    EXPECT_EQ(removedCount, keyCount);
    EXPECT_FALSE(container->EvictOneLeastRecentlyUsed(moveFunc, MEDIA_DRAM));
}

TEST_F(TestMmcMetaContainerLRU, StressInsertPromoteAndEvictAcrossRehash)
{
    constexpr int keyCount = 500;
    constexpr int promoteStride = 7;
    for (int i = 0; i < keyCount; ++i) {
        EXPECT_EQ(container->Insert(std::string("k") + std::to_string(i), i), MMC_OK);
    }
    for (int i = 0; i < keyCount; i += promoteStride) {
        EXPECT_EQ(container->Promote(std::string("k") + std::to_string(i)), MMC_OK);
    }

    int removedCount = 0;
    auto moveFunc = [&removedCount](const std::string &, const int &, MediaType) {
        ++removedCount;
        return EvictResult::REMOVE;
    };
    while (container->EvictOneLeastRecentlyUsed(moveFunc, MEDIA_DRAM)) {}
    EXPECT_EQ(removedCount, keyCount);

    std::vector<std::string> keys;
    container->GetAllKeys(keys);
    EXPECT_TRUE(keys.empty());
}
