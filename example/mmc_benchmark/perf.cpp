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

#include <iomanip>
#include "mmc_benchmark_common.h"

using namespace ock::mmc;

std::vector<std::chrono::microseconds> all_durations;
std::mutex duration_mutex;
constexpr uint32_t repeat_count = 2000UL;

thread_local std::vector<void*> thread_buffers;
thread_local std::vector<size_t> thread_sizes;
thread_local uint32_t skip = 100;

void generateKeys(std::vector<std::string>& keys, const std::string& size, uint32_t keyCount, uint32_t threadIdx) {
    keys.reserve(keys.size() + keyCount);
    for (uint32_t keyIdx = 0; keyIdx < keyCount; ++keyIdx) {
        keys.emplace_back(size + "_" + std::to_string(threadIdx) + "_" + std::to_string(keyIdx));
    }
}

void workerThread(
    uint32_t threadIdx,
    const std::string& size,
    uint32_t keyCount,
    ock::mmc::MmcacheStore* store
) {
    std::vector<std::string> keys;
    generateKeys(keys, size, keyCount, threadIdx);

    thread_buffers.clear();
    thread_sizes.clear();
    thread_buffers.reserve(keyCount);
    thread_sizes.reserve(keyCount);
    uint64_t sz = stringSizeToBytes(size);
    if (sz == 0) 
    {
        return;
    }
    for (size_t i = 0; i < keyCount; ++i) {
        void *buffer = malloc(sz);
        if (!buffer) {
            LOG_ERROR("Thread %d: malloc failed.", threadIdx);
            return;
        }
        memset(buffer, 0, sz);
        thread_buffers.push_back(buffer);
        thread_sizes.push_back(sz);
    }

    LOG_INFO("######################store->BatchGetInto: keys count = " << keys.size()
                    << ", buffer count = " << thread_buffers.size()
                    << "######################");
    LOG_INFO("read BEFOR ： thread_buffers[0] " << CalculateHash1024(thread_buffers[0]));
    for (uint32_t i = 0; i < repeat_count; ++i) {
        auto start = std::chrono::high_resolution_clock::now();
        std::vector<int> result = store->BatchGetInto(keys, thread_buffers, thread_sizes, 2);
        if (std::any_of(result.begin(), result.end(), [](int j) { return j != 0; })) {
            LOG_ERROR("read error.");
            for (void *buf : thread_buffers) {
                free(buf);
            }
            break;
        }
        if (std::any_of(thread_buffers.begin(), thread_buffers.end(), [](void *j) {
                char *c = (char *)j;
                return c[0] != 'A';
            })) {
            LOG_ERROR("read error.");
            for (void *buf : thread_buffers) {
                free(buf);
            }
            break;
        }
        auto end = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);
    
        // 保护共享数据
        {
            std::lock_guard<std::mutex> lock(duration_mutex);
            if (i < skip) {
                continue;
            }
            all_durations.push_back(duration);
        }
    }
    // LOG_INFO("Thread " << threadIdx << ": BatchGetInto completed. Duration: " << duration.count() << " us");
    LOG_INFO("read： thread_buffers[0] " << CalculateHash1024(thread_buffers[0]));

    for (void *buf : thread_buffers) {
        free(buf);
    }
}

void perf(MmcacheStore* store, const std::string& size, uint32_t keyCountPerThread, uint32_t numThreads)
{
    all_durations.clear();

    // 解析每次操作的数据大小（bytes）
    size_t bytesPerOp = stringSizeToBytes(size);
    if (bytesPerOp == 0) {
        LOG_ERROR("Unable to parse size string: '" << size << "', bandwidth will be inaccurate.");
        return;
    }

    // 记录 wall-clock 开始时间
    auto startWall = std::chrono::steady_clock::now();

    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < numThreads; ++i) {
        threads.emplace_back(workerThread, i, size, keyCountPerThread, store);
    }

    for (auto& t : threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    auto endWall = std::chrono::steady_clock::now();
    auto totalWallTime = std::chrono::duration_cast<std::chrono::microseconds>(endWall - startWall);

    // ================== 统计耗时：P99 和 平均 ==================
    if (all_durations.empty()) {
        LOG_ERROR("No measurements collected.");
        delete store;
        return;
    }

    std::sort(all_durations.begin(), all_durations.end());

    auto totalLatency = std::accumulate(all_durations.begin(), all_durations.end(), 
                                       std::chrono::microseconds(0));
    double avg_us = totalLatency.count() / static_cast<double>(all_durations.size());

    size_t p99_idx = static_cast<size_t>(all_durations.size() * 0.99);
    p99_idx = std::min(p99_idx, all_durations.size() - 1);
    double p99_us = all_durations[p99_idx].count();

    double avg_ms = avg_us / 1000.0;
    double p99_ms = p99_us / 1000.0;

    // ================== 计算吞吐和带宽 ==================
    uint64_t totalOps = static_cast<uint64_t>(numThreads) * keyCountPerThread * repeat_count;
    double wallSecs = totalWallTime.count() / 1e6; // microseconds -> seconds

    double throughput = (wallSecs > 0) ? (totalOps / wallSecs) : 0.0;
    double bandwidthBps = (wallSecs > 0) ? (totalOps * bytesPerOp / wallSecs) : 0.0;
    double bandwidthMBps = bandwidthBps / (1024 * 1024);
    double bandwidthGBps = (totalOps * bytesPerOp) / (wallSecs * 1024.0 * 1024.0 * 1024.0);

    LOG_INFO("Benchmark completed. case:" << size << " " << keyCountPerThread << " " << numThreads);
    LOG_INFO("Total operations: " << totalOps);
    LOG_INFO("Total wall-clock time: " << totalWallTime.count() << " us (" 
             << std::fixed << std::setprecision(3) << (totalWallTime.count()/1000.0) << " ms)");
    LOG_INFO("Average latency: " << avg_us << " us (" << avg_ms << " ms)");
    LOG_INFO("P99 latency: " << p99_us << " us (" << p99_ms << " ms)");
    LOG_INFO("Throughput: " << std::fixed << std::setprecision(2) << throughput << " ops/sec");
    if (bytesPerOp > 0) {
        LOG_INFO("Bandwidth: " << std::fixed << std::setprecision(3) << bandwidthGBps << " GB/s");
    }
}