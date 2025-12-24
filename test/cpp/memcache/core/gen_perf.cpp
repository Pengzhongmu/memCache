#include <numeric>
#include <iomanip>
#include <chrono>
#include <thread>
#include <vector>
#include <mutex>
#include <cmath>
#include "../utils/cuda_api.h"
#include "gen_perf.h"

int gen(MmcacheStore *store, std::string &rankId, uint32_t keyCount, uint32_t dummyCount, std::string &size,
        void *patternBuffer, bool useCuda)
{
    std::vector<std::string> keys;
    generate_keys(keys, size, keyCount, rankId);
    generate_keys(keys, size, dummyCount, "dummy");
    if (useCuda) {
        auto ret = CudaApi::CudaSetDevice(0);
        if (ret != 0) {
            LOG_ERROR_WORKER("set cuda device failed.");
            return -1;
        }
    }
    if (keys.empty()) {
        LOG_ERROR_WORKER("No keys provided. warmUpCountping write.");
        return -1;
    }

    uint64_t sz = parse_block_size(size);
    if (sz == 0) {
        LOG_ERROR_WORKER("Invalid size string: " << size);
        return -1;
    }

    std::vector<std::string> all_keys;
    std::vector<void *> all_buffers;
    std::vector<size_t> all_sizes;

    all_keys.reserve(keys.size());
    all_buffers.reserve(keys.size());
    all_sizes.reserve(keys.size());

    for (std::string &key : keys) {
        all_keys.push_back(key);
        void *buffer;
        if (!useCuda) {
            buffer = malloc(sz);
        } else {
            auto ret = CudaApi::CudaMalloc(&buffer, sz);
            if (ret != 0) {
                LOG_ERROR_WORKER("cuda malloc failed for key: " << key);
                return 1;
            }
        }
        if (!buffer) {
            LOG_ERROR_WORKER("malloc failed for key: " << key);
            return 1;
        }
        all_buffers.push_back(buffer);
        all_sizes.push_back(sz);

        if (useCuda) {
            auto ret = CudaApi::CudaMemcpy(buffer, patternBuffer, sz, 0);
            if (!ret) {
                LOG_ERROR_WORKER("copy pattern buffer failed for key: " << key);
            return 1;
            }
        } else {
            memcpy(buffer, patternBuffer, sz);
        }
    }

    auto start = std::chrono::high_resolution_clock::now();
    ReplicateConfig replicateConfig = {};
    std::vector<int> result = store->BatchPutFrom(all_keys, all_buffers, all_sizes, 3, replicateConfig);
    std::vector<int> results1 = store->BatchGetInto(all_keys, all_buffers, all_sizes, 2);
    for (int j = 0; j < results1.size(); ++j) {
        if (results1[j] != 0) {
            LOG_ERROR_WORKER("batch put failed, ret:" << results1[j]);
            return 1;
        }
    }

    auto end = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::microseconds>(end - start);

    size_t success_count = 0;
    size_t fail_count = 0;
    for (int res : result) {
        if (res == 0)
            success_count++;
        else
            fail_count++;
    }

    for (void *b : all_buffers) {
        if (!useCuda)
            free(b);
        else
            CudaApi::CudaFree(b);
    }
    LOG_INFO_WORKER("put finished, success count:" << success_count << " fail count:" << fail_count);
    return fail_count;
}

std::vector<std::chrono::microseconds> all_durations;
std::mutex duration_mutex;

extern std::mutex duration_mutex;
extern std::vector<std::chrono::microseconds> all_durations;

void workerThread(std::string rankId,
                  std::string size,
                  double target_qps,   // 目标 QPS（例如 1000.0）
                  double duration_sec, // 运行时长（秒）
                  const std::vector<std::string> &keys,
                  ock::mmc::MmcacheStore *store,
                  uint32_t crc32,
                  char *crcResult,
                  bool useCuda)
{
    thread_local std::vector<void *> thread_buffers;
    thread_local std::vector<size_t> thread_sizes;
    constexpr int warmUpCount = 10;

    uint32_t keyCount = keys.size();
    thread_buffers.clear();
    thread_sizes.clear();
    thread_buffers.reserve(keyCount);
    thread_sizes.reserve(keyCount);

    auto d = defer([&]() {
        for (void *buf : thread_buffers) {
            if (!useCuda)
                free(buf);
            else
                CudaApi::CudaFree(buf);
        }
    });

    uint64_t sz = parse_block_size(size);
    if (sz == 0) {
        LOG_ERROR_WORKER("Thread %s: invalid block size.", rankId.c_str());
        return;
    }

    // 分配 buffer
    for (size_t i = 0; i < keyCount; ++i) {
        void *buffer;
        if (!useCuda) {
            buffer = malloc(sz);
        } else {
            auto ret = CudaApi::CudaMalloc(&buffer, sz);
            if (ret != 0) {
                LOG_ERROR_WORKER("cuda malloc failed for size %lu.", rankId.c_str(), sz);
                return 1;
            }
        }
        if (!buffer) {
            LOG_ERROR_WORKER("Thread %s: malloc failed for size %lu.", rankId.c_str(), sz);
            return;
        }
        thread_buffers.push_back(buffer);
        thread_sizes.push_back(sz);
    }

    if (target_qps <= 0) {
        LOG_ERROR_WORKER("Thread %s: target_qps must be > 0.", rankId.c_str());
        return;
    }
    double interval_sec = 1.0 / target_qps;

    // warmup
    for (int i = 0; i < warmUpCount; ++i) {
        std::vector<int> results = store->BatchGetInto(keys, thread_buffers, thread_sizes, 2);
        for (int j = 0; j < results.size(); ++j) {
            if (results[j] != 0) {
                LOG_ERROR_WORKER("BatchGetInto failed, ret:" << results[j]);
                return;
            }
        }
    }

    uint32_t expect_count = target_qps * duration_sec;
    uint32_t executed_count = 0;

    auto start_time = std::chrono::steady_clock::now();
    auto end_time = start_time + std::chrono::duration<double>(duration_sec);
    auto next_send_time = start_time;

    while (std::chrono::steady_clock::now() < end_time) {
        auto op_start = std::chrono::high_resolution_clock::now();
        std::vector<int> results = store->BatchGetInto(keys, thread_buffers, thread_sizes, 2);
        auto op_end = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::microseconds>(op_end - op_start);

        std::lock_guard<std::mutex> lock(duration_mutex);
        all_durations.push_back(duration);
        executed_count++;
        auto interval = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(interval_sec));
        next_send_time += interval;

        for (int j = 0; j < results.size(); ++j) {
            if (results[j] != 0) {
                LOG_ERROR_WORKER("BatchGetInto failed at round idx:" << executed_count << ", key:" << keys[j]
                                                                     << ", ret:" << results[j]);
                return;
            }
        }

        // 如果还没到结束时间，且还没超时，就 sleep 到下次发送
        auto now = std::chrono::steady_clock::now();
        if (now < end_time && now < next_send_time) {
            std::this_thread::sleep_until(next_send_time);
        }
    }

    for (size_t i = 0; i < thread_buffers.size(); i++)
    {
        auto buffer = thread_buffers[i];
        auto crc = hw_crc_32(buffer, sz);
        if (crc != crc32) {
            *crcResult = false;
            break;
        }
    }

    auto lost = expect_count - executed_count;
    auto lose_rate = ((double)lost / expect_count) * 100;
    if (expect_count > executed_count) {
        LOG_WARN_WORKER("qps not meet, expected:" << expect_count << " queries in " << duration_sec
                                                  << " seconds, executed: " << executed_count << ", dropped:"
                                                  << expect_count - executed_count << ", loss rate:" << lose_rate
                                                  << "%."
                                                     ",");
    }
}

int perf(MmcacheStore *store, std::string &size, uint32_t keyCount, uint32_t dummyCount, uint32_t numThreads,
         std::vector<std::string> &ranks, uint32_t qps, uint32_t duration, std::vector<uint64_t> &durations_us,
         std::vector<uint32_t> ranksCrc32,
         bool &crcVerifyResult,
         bool useCuda)
{
    if (useCuda) {
        auto ret = CudaApi::CudaSetDevice(0);
        if (ret != 0) {
            LOG_ERROR_WORKER("set cuda device failed.");
            return -1;
        }
    }

    all_durations.clear();
    std::vector<std::string> keys;
    for (std::string &rankId : ranks) {
        generate_keys(keys, size, keyCount, rankId);
    }
    generate_keys(keys, size, dummyCount, "dummy");
    size_t bytesPerOp = parse_block_size(size);
    if (bytesPerOp == 0) {
        LOG_ERROR_WORKER("Unable to parse size string: '" << size << "', bandwidth will be inaccurate.");
        return -1;
    }

    std::vector<std::thread> threads;
    std::vector<std::vector<char>> crcResults(ranks.size(), std::vector<char>(numThreads, 1));

    for (size_t i = 0; i < ranks.size(); i++)
    {   
        auto rankId = ranks[i];
        for (uint32_t j = 0; j < numThreads; ++j) {
            threads.emplace_back(workerThread, rankId, size, qps, duration, keys, store, ranksCrc32[i], &(crcResults[i][j]), useCuda);
        }
    }

    uint32_t thread_counter = 0;
    for (auto &t : threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    bool crcVerifyFailed = [&]() {
        for (int i = 0; i < crcResults.size(); ++i) {
            for (int j = 0; j < crcResults[i].size(); ++j) {
                if (!crcResults[i][j]) {
                    return true;
                }
            }
        }
        return false;
    }();

    crcVerifyResult = !crcVerifyFailed;

    if (all_durations.empty()) {
        LOG_ERROR_WORKER("No measurements collected.");
        return -1;
    }

    durations_us.reserve(all_durations.size());

    for (auto &dur : all_durations) {
        durations_us.push_back(static_cast<uint64_t>(dur.count()));
    }

    return 0;
}