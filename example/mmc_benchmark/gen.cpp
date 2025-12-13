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

#include "mmc_benchmark_common.h"

using namespace  ock::mmc;

void gen(MmcacheStore *store, const std::string &size, const uint32_t keys_per_thread, const uint32_t num_threads)
{
    LOG_INFO("put: size=" << size
          << ", keys_per_thread=" << keys_per_thread
          << ", num_threads=" << num_threads);

    std::vector<std::vector<std::string>> all_keys(num_threads);
    std::vector<std::vector<void*>> all_buffers(num_threads);
    std::vector<std::vector<size_t>> all_sizes(num_threads);
    uint64_t sz = stringSizeToBytes(size);
    if (sz == 0) {
        return;
    }

    for (uint32_t threadIdx = 0; threadIdx < num_threads; ++threadIdx) {
        auto& keys = all_keys[threadIdx];
        auto& buffers = all_buffers[threadIdx];
        auto& sizes = all_sizes[threadIdx];

        keys.reserve(keys_per_thread);
        buffers.reserve(keys_per_thread);
        sizes.reserve(keys_per_thread);

        for (uint32_t keyIdx = 0; keyIdx < keys_per_thread; ++keyIdx) {
            std::string key = size + "_" + std::to_string(threadIdx) + "_" + std::to_string(keyIdx);
            keys.push_back(key);

            void* buffer = malloc(sz);
            if (!buffer) {
                LOG_ERROR("Thread " << threadIdx << ": malloc failed for key " << key);

                continue;
            }
            buffers.push_back(buffer);
            sizes.push_back(sz);

            auto *data = static_cast<uint8_t *>(buffer);
            std::memset(data, 'A', sz);
        }
    }
    
    std::vector<std::thread> threads;
    std::atomic<size_t> success_count{0};
    std::atomic<size_t> fail_count{0};

    threads.reserve(num_threads);
    for (uint32_t threadIdx = 0; threadIdx < num_threads; ++threadIdx) {
        threads.emplace_back([&, threadIdx]() {
            auto& keys = all_keys[threadIdx];
            auto& buffers = all_buffers[threadIdx];
            auto& sizes = all_sizes[threadIdx];

            auto start = std::chrono::high_resolution_clock::now();

            ReplicateConfig replicateConfig = {};
            LOG_INFO("######################store->BatchPutFrom: keys count = "
                     << keys.size() << ", buffer count = " << buffers.size() << "######################"
                     << CalculateHash1024(buffers[0]));
            std::vector<int> result = store->BatchPutFrom(
                keys, buffers, sizes, 3, replicateConfig
            );
            
            auto end = std::chrono::high_resolution_clock::now();
            auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);

            for (int res : result) {
                if (res == 0) success_count.fetch_add(1);
                else fail_count.fetch_add(1);
            }

            LOG_INFO("Thread " << threadIdx << ": " << keys.size() << " keys written in " 
            << duration.count() << " us, Success=" << success_count.load()
            << ", Fail=" << fail_count.load());

            for (void* b : buffers) {
                free(b);
            }
        });
    }

    for (auto& t : threads) {
        if (t.joinable()) t.join();
    }

    size_t total = success_count.load() + fail_count.load();
    LOG_INFO("gen completed: Total=" << total
          << ", Success=" << success_count.load()
          << ", Fail=" << fail_count.load());
}