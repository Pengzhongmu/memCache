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
#include "mmc_meta_container_pq.cpp"
#include "mmc_mem_obj_meta.h"
#include "mmc_meta_container.h"
#include "gtest/gtest.h"
#include <thread>
#include <vector>
#include <atomic>
#include <algorithm>

using namespace ock::mmc;
using namespace testing;

class TestMmcMetaContainerPq : public Test {
protected:
    using Container = MmcMetaContainerPq<std::string, int>;
    std::unique_ptr<Container> container;

    void SetUp() override
    {
        auto GetTypeFunc = [](const int &value) -> MediaType { return MEDIA_DRAM; };
        container = std::make_unique<Container>(GetTypeFunc);
    }
};

TEST_F(TestMmcMetaContainerPq, InsertAndGet)
{
    EXPECT_EQ(container->Insert("key1", 100, 1), MMC_OK);
    EXPECT_EQ(container->Insert("key2", 200, 2), MMC_OK);
    EXPECT_EQ(container->Insert("key1", 300, 3), MMC_DUPLICATED_OBJECT);

    int value;
    EXPECT_EQ(container->Get("key1", value), MMC_OK);
    EXPECT_EQ(value, 100);
    EXPECT_EQ(container->Get("key2", value), MMC_OK);
    EXPECT_EQ(value, 200);
    EXPECT_EQ(container->Get("key3", value), MMC_UNMATCHED_KEY);
}

TEST_F(TestMmcMetaContainerPq, Erase)
{
    container->Insert("key1", 100, 1);
    container->Insert("key2", 200, 2);

    EXPECT_EQ(container->Erase("key1"), MMC_OK);

    int value;
    EXPECT_EQ(container->Get("key1", value), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Erase("key3"), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Get("key2", value), MMC_OK);
    EXPECT_EQ(value, 200);
}

TEST_F(TestMmcMetaContainerPq, EraseWithOutputValue)
{
    container->Insert("key1", 100, 1);

    int value;
    EXPECT_EQ(container->Erase("key1", value), MMC_OK);
    EXPECT_EQ(value, 100);
    EXPECT_EQ(container->Get("key1", value), MMC_UNMATCHED_KEY);
}

TEST_F(TestMmcMetaContainerPq, EraseAll)
{
    container->Insert("key1", 100, 1);
    container->Insert("key2", 200, 2);

    std::vector<std::pair<std::string, int>> removed;
    auto removeFunc = [&removed](const std::string &key, const int &value) { removed.emplace_back(key, value); };

    EXPECT_EQ(container->EraseAll(removeFunc), MMC_OK);
    EXPECT_EQ(removed.size(), 2u);

    int value;
    EXPECT_EQ(container->Get("key1", value), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Get("key2", value), MMC_UNMATCHED_KEY);
}

TEST_F(TestMmcMetaContainerPq, EraseIf)
{
    container->Insert("key1", 100, 1);
    container->Insert("key2", 200, 2);
    container->Insert("key3", 300, 3);

    container->EraseIf([](const std::string &key, const int &value) { return value > 150; });

    int value;
    EXPECT_EQ(container->Get("key1", value), MMC_OK);
    EXPECT_EQ(value, 100);
    EXPECT_EQ(container->Get("key2", value), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Get("key3", value), MMC_UNMATCHED_KEY);
}

TEST_F(TestMmcMetaContainerPq, IterateIf)
{
    container->Insert("key1", 100, 1);
    container->Insert("key2", 200, 2);
    container->Insert("key3", 300, 3);

    std::map<std::string, int> matched;
    container->IterateIf([](const std::string &key, const int &value) { return value > 150; }, matched);

    EXPECT_EQ(matched.size(), 2u);
    EXPECT_EQ(matched["key2"], 200);
    EXPECT_EQ(matched["key3"], 300);
}

TEST_F(TestMmcMetaContainerPq, GetAllKeys)
{
    container->Insert("key1", 100, 1);
    container->Insert("key2", 200, 2);
    container->Insert("key3", 300, 3);

    std::vector<std::string> keys;
    container->GetAllKeys(keys);
    EXPECT_EQ(keys.size(), 3u);
}

TEST_F(TestMmcMetaContainerPq, SetPriority)
{
    container->Insert("key1", 100, 1);
    container->Insert("key2", 200, 5);

    EXPECT_EQ(container->SetPriority("key1", 10), MMC_OK);
    EXPECT_EQ(container->SetPriority("nonexistent", 10), MMC_UNMATCHED_KEY);

    // After SetPriority, key1 should have higher priority and not be evicted first
    std::vector<std::string> evictedOrder;
    auto moveFunc = [&evictedOrder](const std::string &key, const int &value, MediaType type) {
        evictedOrder.push_back(key);
        return EvictResult::REMOVE;
    };

    EXPECT_TRUE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));
    EXPECT_TRUE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));

    // key2 (priority=5) should be evicted first, then key1 (priority=10)
    EXPECT_EQ(evictedOrder[0], "key2");
    EXPECT_EQ(evictedOrder[1], "key1");
}

TEST_F(TestMmcMetaContainerPq, EvictOneLowestPriority)
{
    container->Insert("low", 10, 1);
    container->Insert("mid", 20, 5);
    container->Insert("high", 30, 10);

    int evictedValue = 0;
    std::string evictedKey;
    auto moveFunc = [&evictedKey, &evictedValue](const std::string &key, const int &value, MediaType type) {
        evictedKey = key;
        evictedValue = value;
        return EvictResult::REMOVE;
    };

    // Should evict the lowest priority entry (priority=1)
    EXPECT_TRUE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));
    EXPECT_EQ(evictedKey, "low");
    EXPECT_EQ(evictedValue, 10);

    int value;
    EXPECT_EQ(container->Get("low", value), MMC_UNMATCHED_KEY);
    EXPECT_EQ(container->Get("mid", value), MMC_OK);
    EXPECT_EQ(container->Get("high", value), MMC_OK);
}

TEST_F(TestMmcMetaContainerPq, EvictMoveDown)
{
    // Use a container that maps value < 50 to HBM so MOVE_DOWN from HBM goes to DRAM
    auto GetTypeFunc = [](const int &value) -> MediaType { return MEDIA_HBM; };
    Container hbmContainer(GetTypeFunc);

    hbmContainer.Insert("key1", 100, 1);
    hbmContainer.Insert("key2", 200, 5);

    std::string movedKey;
    MediaType movedFromType = MEDIA_NONE;
    auto moveFunc = [&movedKey, &movedFromType](const std::string &key, const int &value, MediaType type) {
        movedKey = key;
        movedFromType = type;
        return EvictResult::MOVE_DOWN;
    };

    EXPECT_TRUE(hbmContainer.EvictOneLowestPriority(moveFunc, MEDIA_HBM));
    EXPECT_EQ(movedKey, "key1");
    EXPECT_EQ(movedFromType, MEDIA_HBM);

    // After MOVE_DOWN from HBM, key1 should now be in DRAM PQ (priority preserved)
    // key2 should still be in HBM PQ
    EXPECT_TRUE(hbmContainer.EvictOneLowestPriority(moveFunc, MEDIA_DRAM));
    EXPECT_EQ(movedKey, "key1");

    // key2 still in HBM
    EXPECT_TRUE(hbmContainer.EvictOneLowestPriority(moveFunc, MEDIA_HBM));
    EXPECT_EQ(movedKey, "key2");
}

TEST_F(TestMmcMetaContainerPq, EvictMoveDownFromSsdToNone)
{
    // SSD → MoveDown → MEDIA_NONE (lowest level, fully removed)
    auto GetTypeFunc = [](const int &value) -> MediaType { return MEDIA_SSD; };
    Container ssdContainer(GetTypeFunc);

    ssdContainer.Insert("key1", 100, 1);

    std::string movedKey;
    auto moveFunc = [&movedKey](const std::string &key, const int &value, MediaType type) {
        movedKey = key;
        return EvictResult::MOVE_DOWN;
    };

    EXPECT_TRUE(ssdContainer.EvictOneLowestPriority(moveFunc, MEDIA_SSD));
    EXPECT_EQ(movedKey, "key1");

    // After MOVE_DOWN from SSD (lowest tier), key is fully removed
    int value;
    EXPECT_EQ(ssdContainer.Get("key1", value), MMC_UNMATCHED_KEY);
}

TEST_F(TestMmcMetaContainerPq, EvictEmptyPq)
{
    auto moveFunc = [](const std::string &key, const int &value, MediaType type) {
        return EvictResult::REMOVE;
    };

    EXPECT_FALSE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));
    EXPECT_FALSE(container->EvictOneLowestPriority(moveFunc, MEDIA_NONE));
}

TEST_F(TestMmcMetaContainerPq, MultiLevelElimination)
{
    // Need a container that places entries in different media types
    auto GetTypeFunc = [](const int &value) -> MediaType {
        if (value < 50) return MEDIA_HBM;
        return MEDIA_DRAM;
    };
    Container multiContainer(GetTypeFunc);

    multiContainer.Insert("hbm1", 10, 1);
    multiContainer.Insert("hbm2", 20, 5);
    multiContainer.Insert("dram1", 100, 1);
    multiContainer.Insert("dram2", 200, 5);

    std::vector<std::string> evictedKeys;
    auto moveFunc = [&evictedKeys](const std::string &key, const int &value, MediaType type) {
        evictedKeys.push_back(key);
        return EvictResult::REMOVE;
    };

    std::vector<MediaType> needEvictList = {MEDIA_HBM, MEDIA_DRAM};
    std::vector<uint16_t> nowMemoryThresholds = {80, 80};

    multiContainer.MultiLevelElimination(100, 50, needEvictList, nowMemoryThresholds, moveFunc);

    // Should have evicted at least 1 from each level, starting with lowest priority
    EXPECT_GE(evictedKeys.size(), 2u);
}

TEST_F(TestMmcMetaContainerPq, EvictionOrderRespectsPriority)
{
    // Insert entries with different priorities
    container->Insert("p1", 10, 1);
    container->Insert("p5", 50, 5);
    container->Insert("p10", 100, 10);
    container->Insert("p3", 30, 3);

    std::vector<std::string> evictedOrder;
    auto moveFunc = [&evictedOrder](const std::string &key, const int &value, MediaType type) {
        evictedOrder.push_back(key);
        return EvictResult::REMOVE;
    };

    // Evict all — should come out in priority order: 1, 3, 5, 10
    EXPECT_TRUE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));
    EXPECT_TRUE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));
    EXPECT_TRUE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));
    EXPECT_TRUE(container->EvictOneLowestPriority(moveFunc, MEDIA_DRAM));

    EXPECT_EQ(evictedOrder[0], "p1");
    EXPECT_EQ(evictedOrder[1], "p3");
    EXPECT_EQ(evictedOrder[2], "p5");
    EXPECT_EQ(evictedOrder[3], "p10");
}

TEST_F(TestMmcMetaContainerPq, NoMediumRegistered)
{
    auto GetTypeFunc = [](const int &value) -> MediaType { return MEDIA_NONE; };
    Container noneContainer(GetTypeFunc);

    EXPECT_EQ(noneContainer.Insert("key1", 100, 1), MMC_ERROR);
}

TEST_F(TestMmcMetaContainerPq, GetBlobTypeFallback)
{
    auto GetTypeFunc = std::function<MediaType(const int &)>(nullptr);
    Container nullContainer(GetTypeFunc);

    EXPECT_EQ(nullContainer.Insert("key1", 100, 1), MMC_ERROR);
}

TEST_F(TestMmcMetaContainerPq, InsertSamePriorityDifferentKeys)
{
    EXPECT_EQ(container->Insert("key1", 100, 5), MMC_OK);
    EXPECT_EQ(container->Insert("key2", 200, 5), MMC_OK);
    EXPECT_EQ(container->Insert("key3", 300, 5), MMC_OK);

    // All three should exist with same priority
    int value;
    EXPECT_EQ(container->Get("key1", value), MMC_OK);
    EXPECT_EQ(container->Get("key2", value), MMC_OK);
    EXPECT_EQ(container->Get("key3", value), MMC_OK);
}

TEST_F(TestMmcMetaContainerPq, ConcurrentInsertAndGet)
{
    auto GetTypeFunc = [](const int &value) -> MediaType { return MEDIA_DRAM; };
    Container concurrentContainer(GetTypeFunc);

    const int numThreads = 4;
    const int numOps = 100;
    std::atomic<int> successCount{0};

    auto insertThread = [&concurrentContainer, &successCount](int start) {
        for (int i = 0; i < numOps; ++i) {
            std::string key = "key_" + std::to_string(start + i);
            if (concurrentContainer.Insert(key, start + i, i % 10) == MMC_OK) {
                successCount++;
            }
        }
    };

    std::vector<std::thread> threads;
    for (int t = 0; t < numThreads; ++t) {
        threads.emplace_back(insertThread, t * numOps);
    }
    for (auto &t : threads) {
        t.join();
    }

    EXPECT_EQ(successCount, numThreads * numOps);

    // Verify all entries exist
    int value;
    for (int i = 0; i < numThreads * numOps; ++i) {
        std::string key = "key_" + std::to_string(i);
        EXPECT_EQ(concurrentContainer.Get(key, value), MMC_OK);
    }
}
