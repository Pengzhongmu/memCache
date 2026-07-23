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

// Benchmark: meta_service metadata processing performance under multi-process
// concurrent Put/Get pressure.
//
// Put = Alloc + Update (simulating MmcClientDefault::Put, BM data copy stubbed)
// Get = GetRequest (BM data copy stubbed)
// Both support single and batch variants. Batch size is randomly picked from
// a configurable [min, max] range per operation.
//
// MMC library logs are redirected to a file; only benchmark messages appear
// on screen.
//
// Usage:
//   bench_meta_service [options]
// Options:
//   -p <processes>    Client process count                    (default: 4)
//   -t <threads>      Threads per process                     (default: 4)
//   -n <ops>          Operations per thread                    (default: 5000)
//   -k <keyspace>     Key space size                          (default: 20000)
//   -w <warmup>       Warmup key count (Put pre-fill)         (default: 5000)
//   -s <blobsize>     Blob size in bytes                      (default: 32768)
//   -r <putPercent>   Put percentage (1-99)                    (default: 50)
//   -b <min,max>      Batch size range (comma-separated)      (default: 1,32)
//   -c <capacityMB>   Mock HBM capacity per rank in MB        (default: 16384)
//   -l <logFile>      Log file for MMC library output          (default: bench_meta_service.log)
//   --perf             Enable perf profiling of meta_service     (default: off)
//   --perf-freq <hz>   perf record sample frequency                (default: 99)

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

#include "mmc_blob_allocator.h"
#include "mmc_blob_state.h"
#include "mmc_def.h"
#include "mmc_logger.h"
#include "mmc_meta_net_client.h"
#include "mmc_meta_service.h"
#include "mmc_msg_client_meta.h"
#include "mmc_net_common.h"
#include "mmc_ptracer.h"
#include "mmc_ref.h"
#include "mmc_types.h"

using namespace std;
using namespace ock::mmc;

namespace {
constexpr int kDefaultProcessCount = 4;
constexpr int kDefaultThreadCount = 4;
constexpr int kDefaultOpsPerThread = 5000;
constexpr int kDefaultKeySpaceSize = 20000;
constexpr int kDefaultWarmupKeyCount = 5000;
constexpr uint64_t kDefaultBlobSize = SIZE_32K;
constexpr int kDefaultPutPercent = 50;
constexpr int kDefaultMinBatch = 1;
constexpr int kDefaultMaxBatch = 32;
constexpr uint64_t kDefaultCapacityMB = 16384;
constexpr const char *kDefaultLogFile = "bench_meta_service.log";

constexpr int kMetaServicePort = 16078;
constexpr int kConfigStorePort = 16081;
constexpr int kMetricsPort = 16080;
constexpr uint64_t kMockHbmGvaBase = 0x200000000ULL;
constexpr uint64_t kMockHbmGvaStride = 0x100000000ULL;
constexpr uint16_t kEvictThresholdHigh = 95;
constexpr uint16_t kEvictThresholdLow = 90;
constexpr int kLogRotationFileSize = 2 * 1024 * 1024;
constexpr int kLogRotationFileCount = 20;
constexpr const char *kPtracerDumpPath = "/var/log/memfabric_hybrid";
constexpr int kPtracerType = 1;
constexpr int kRpcTimeoutMs = 30000;
constexpr int kNetClientThreadCount = 2;
constexpr int kMetaServiceRankId = 0;
constexpr int kMicroSecPerSec = 1000000;
constexpr int kPercentileDivisor = 100;
constexpr int kPercentileP50 = 50;
constexpr int kPercentileP95 = 95;
constexpr int kPercentileP99 = 99;
constexpr int kTableWidth = 100;
constexpr int kMetaServiceReadyWaitSec = 3;
constexpr int kMaxProcessCount = 32;
constexpr int kPerfReadyWaitSec = 1;
constexpr int kPerfStopTimeoutSec = 10;
constexpr int kPerfExecFailCode = 127;
constexpr int kDefaultPerfFreq = 99;
constexpr const char *kDefaultPerfDataFile = "perf.data";

constexpr uint64_t kBytesPerMB = 1024 * 1024;

int gTermFd = STDERR_FILENO;

enum OpType : int { kOpPut = 0, kOpGet, kOpTypeCount };

inline const char *OpTypeName(OpType t)
{
    switch (t) {
        case kOpPut: return "Put";
        case kOpGet: return "Get";
        default: return "Unknown";
    }
}

struct BenchConfig {
    int processCount = kDefaultProcessCount;
    int threadCount = kDefaultThreadCount;
    int opsPerThread = kDefaultOpsPerThread;
    int keySpaceSize = kDefaultKeySpaceSize;
    int warmupKeyCount = kDefaultWarmupKeyCount;
    uint64_t blobSize = kDefaultBlobSize;
    int putPercent = kDefaultPutPercent;
    int minBatch = kDefaultMinBatch;
    int maxBatch = kDefaultMaxBatch;
    uint64_t capacityMB = kDefaultCapacityMB;
    std::string logFile = kDefaultLogFile;
    bool perfEnable = false;
    int perfFreq = kDefaultPerfFreq;
};

void TermLog(const char *fmt, ...)
{
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    if (len > 0) {
        write(gTermFd, buf, static_cast<size_t>(len));
    }
}

void RedirectLogsToFile(const std::string &logFile)
{
    freopen(logFile.c_str(), "a", stdout);
    freopen(logFile.c_str(), "a", stderr);
    setbuf(stdout, nullptr);
    setbuf(stderr, nullptr);
}

struct LatencySamples {
    std::vector<double> samplesUs;
    void Record(double us) { samplesUs.push_back(us); }
    void MergeFrom(const LatencySamples &o) { samplesUs.insert(samplesUs.end(), o.samplesUs.begin(), o.samplesUs.end()); }
    void ComputeStats(double &avg, double &p50, double &p95, double &p99, double &mn, double &mx) const
    {
        if (samplesUs.empty()) { avg = p50 = p95 = p99 = mn = mx = 0.0; return; }
        std::vector<double> s = samplesUs;
        std::sort(s.begin(), s.end());
        double sum = 0.0;
        for (double v : s) sum += v;
        avg = sum / static_cast<double>(s.size());
        mn = s.front(); mx = s.back();
        auto pct = [&](int p) -> double {
            size_t i = static_cast<size_t>(static_cast<int>(s.size()) * p / kPercentileDivisor);
            return s[std::min(i, s.size() - 1)];
        };
        p50 = pct(kPercentileP50); p95 = pct(kPercentileP95); p99 = pct(kPercentileP99);
    }
};

struct ThreadStats {
    uint64_t successCount[kOpTypeCount] = {0};
    uint64_t failureCount[kOpTypeCount] = {0};
    LatencySamples latency[kOpTypeCount];
};

struct PerOpResult {
    uint64_t successCount;
    uint64_t failureCount;
    double avgUs;
    double p50Us;
    double p95Us;
    double p99Us;
    double minUs;
    double maxUs;
};

struct ProcessResult {
    int rank;
    int pid;
    int valid;
    PerOpResult ops[kOpTypeCount];
    double durationSec;
    int padding[8];
};

inline std::string MakeKey(int index) { return "bench_key_" + std::to_string(index); }
inline std::string MakePutKey(uint32_t rank, int tid, uint64_t counter)
{
    return "bench_p" + std::to_string(rank) + "_t" + std::to_string(tid) + "_" + std::to_string(counter);
}
inline double NowUs()
{
    return static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::high_resolution_clock::now().time_since_epoch()).count());
}
void CopyStr(const std::string &src, char *dst, size_t sz)
{
    size_t n = std::min(src.length(), sz - 1);
    std::memcpy(dst, src.c_str(), n); dst[n] = '\0';
}

void PrintSep() { std::cout << "+" << std::string(kTableWidth - 2, '-') << "+\n"; }

void PrintAggReport(const std::vector<ProcessResult> &results, const BenchConfig &cfg)
{
    double maxDuration = 0.0;
    uint64_t totalSuccess = 0;
    uint64_t totalFailure = 0;
    for (const auto &r : results) {
        maxDuration = std::max(maxDuration, r.durationSec);
        for (int i = 0; i < kOpTypeCount; ++i) {
            totalSuccess += r.ops[i].successCount;
            totalFailure += r.ops[i].failureCount;
        }
    }
    uint64_t totalOps = totalSuccess + totalFailure;

    std::cout << "\n========== Benchmark Report ==========\n\n";
    std::cout << "Processes: " << cfg.processCount << ", Threads/proc: " << cfg.threadCount
              << ", Ops/thread: " << cfg.opsPerThread
              << ", Put%: " << cfg.putPercent << ", Batch: [" << cfg.minBatch << "," << cfg.maxBatch << "]"
              << ", Total ops: " << totalOps << "\n\n";

    PrintSep();
    std::cout << "| " << std::left << std::setw(8) << "Op" << " | " << std::right << std::setw(8)
              << "Success" << " | " << std::right << std::setw(8) << "Fail" << " | " << std::right
              << std::setw(10) << "Avg(us)" << " | " << std::right << std::setw(10) << "P50(us)"
              << " | " << std::right << std::setw(10) << "P95(us)" << " | " << std::right
              << std::setw(10) << "P99(us)" << " | " << std::right << std::setw(10) << "Min(us)"
              << " | " << std::right << std::setw(10) << "Max(us)" << " |\n";
    PrintSep();

    for (int i = 0; i < kOpTypeCount; ++i) {
        uint64_t succ = 0, fail = 0;
        double sumAvg = 0.0, sumP50 = 0.0, sumP95 = 0.0, sumP99 = 0.0;
        double globalMin = 1e18, globalMax = 0.0;
        int validProcs = 0;
        for (const auto &r : results) {
            const auto &op = r.ops[i];
            if (op.successCount + op.failureCount == 0) continue;
            succ += op.successCount; fail += op.failureCount;
            sumAvg += op.avgUs; sumP50 += op.p50Us; sumP95 += op.p95Us; sumP99 += op.p99Us;
            globalMin = std::min(globalMin, op.minUs);
            globalMax = std::max(globalMax, op.maxUs);
            validProcs++;
        }
        if (validProcs == 0) validProcs = 1;
        if (globalMin > 1e17) globalMin = 0.0;
        std::cout << "| " << std::left << std::setw(8) << OpTypeName(static_cast<OpType>(i)) << " | "
                  << std::right << std::setw(8) << succ << " | " << std::right << std::setw(8) << fail
                  << " | " << std::fixed << std::setprecision(2) << std::right << std::setw(10)
                  << sumAvg / validProcs << " | " << std::right << std::setw(10)
                  << sumP50 / validProcs << " | " << std::right << std::setw(10)
                  << sumP95 / validProcs << " | " << std::right << std::setw(10)
                  << sumP99 / validProcs << " | " << std::right << std::setw(10) << globalMin
                  << " | " << std::right << std::setw(10) << globalMax << " |\n";
    }
    PrintSep();

    double throughput = (maxDuration > 0.0) ? static_cast<double>(totalOps) / maxDuration : 0.0;
    std::cout << "\nTotal ops: " << totalOps << " (success: " << totalSuccess
              << ", failure: " << totalFailure << ")\n";
    std::cout << "Max duration (wall): " << std::fixed << std::setprecision(2) << maxDuration << " sec\n";
    std::cout << "Throughput:         " << std::fixed << std::setprecision(2) << throughput << " ops/sec\n\n";

    std::cout << "Per-process summary:\n";
    std::cout << "  " << std::left << std::setw(6) << "Rank" << " | " << std::right << std::setw(8)
              << "PID" << " | " << std::right << std::setw(8) << "Ops" << " | " << std::right
              << std::setw(8) << "Succ" << " | " << std::right << std::setw(8) << "Fail" << " | "
              << std::right << std::setw(10) << "Duration" << "\n";
    for (const auto &r : results) {
        uint64_t succ = 0, fail = 0;
        for (int i = 0; i < kOpTypeCount; ++i) { succ += r.ops[i].successCount; fail += r.ops[i].failureCount; }
        std::cout << "  " << std::left << std::setw(6) << r.rank << " | " << std::right << std::setw(8)
                  << r.pid << " | " << std::right << std::setw(8) << (succ + fail) << " | " << std::right
                  << std::setw(8) << succ << " | " << std::right << std::setw(8) << fail << " | "
                  << std::fixed << std::setprecision(2) << std::right << std::setw(10) << r.durationSec
                  << "\n";
    }
    std::cout << "\n";
}

Result RegisterMockBm(MetaNetClient &client, uint32_t rank, uint64_t gva, uint64_t capacity)
{
    BmRegisterRequest req;
    req.rank_ = rank;
    req.mediaType_ = {MEDIA_HBM};
    req.addr_ = {gva};
    req.capacity_ = {capacity};
    req.storageEnabled_ = false;
    Response resp;
    return client.SyncCall(req, resp, kRpcTimeoutMs);
}

Result DoPut(MetaNetClient &client, const std::string &key, uint32_t rank, uint64_t blobSize)
{
    uint64_t operateId = GenerateOperateId(rank);
    AllocRequest allocReq;
    allocReq.key_ = key;
    allocReq.options_ = AllocOptions(blobSize, 1, MEDIA_HBM, {rank}, 0);
    allocReq.operateId_ = operateId;
    AllocResponse allocResp;
    if (client.SyncCall(allocReq, allocResp, kRpcTimeoutMs) != MMC_OK) return MMC_ERROR;
    if (allocResp.result_ != MMC_OK || allocResp.blobs_.empty()) return allocResp.result_;
    auto &blob = allocResp.blobs_[0];
    UpdateRequest updateReq(MMC_WRITE_OK, key, blob.rank_, blob.mediaType_, operateId);
    Response updateResp;
    return client.SyncCall(updateReq, updateResp, kRpcTimeoutMs);
}

Result DoBatchPut(MetaNetClient &client, const std::vector<std::string> &keys, uint32_t rank,
                  uint64_t blobSize)
{
    uint64_t operateId = GenerateOperateId(rank);
    std::vector<AllocOptions> options;
    options.reserve(keys.size());
    for (size_t i = 0; i < keys.size(); ++i) {
        options.push_back(AllocOptions(blobSize, 1, MEDIA_HBM, {rank}, 0));
    }
    BatchAllocRequest allocReq(keys, options, 0, operateId);
    BatchAllocResponse allocResp;
    if (client.SyncCall(allocReq, allocResp, kRpcTimeoutMs) != MMC_OK) return MMC_ERROR;
    BatchUpdateRequest updateReq{};
    updateReq.operateId_ = operateId;
    for (size_t i = 0; i < keys.size(); ++i) {
        if (i >= allocResp.results_.size() || allocResp.results_[i] != MMC_OK) continue;
        if (i >= allocResp.blobs_.size()) continue;
        for (const auto &blob : allocResp.blobs_[i]) {
            updateReq.keys_.push_back(keys[i]);
            updateReq.ranks_.push_back(blob.rank_);
            updateReq.mediaTypes_.push_back(blob.mediaType_);
            updateReq.actionResults_.push_back(MMC_WRITE_OK);
        }
    }
    if (updateReq.keys_.empty()) return MMC_ERROR;
    BatchUpdateResponse updateResp;
    return client.SyncCall(updateReq, updateResp, kRpcTimeoutMs);
}

Result DoGet(MetaNetClient &client, const std::string &key, uint32_t rank)
{
    GetRequest req(key, rank, GenerateOperateId(rank), true);
    AllocResponse resp;
    return client.SyncCall(req, resp, kRpcTimeoutMs);
}

Result DoBatchGet(MetaNetClient &client, const std::vector<std::string> &keys, uint32_t rank)
{
    BatchGetRequest req(keys, rank, GenerateOperateId(rank));
    BatchAllocResponse resp;
    return client.SyncCall(req, resp, kRpcTimeoutMs);
}

void Worker(MetaNetClient &client, const BenchConfig &cfg, ThreadStats &stats, int tid, uint32_t rank)
{
    std::mt19937 rng(static_cast<unsigned int>(
        std::hash<std::thread::id>()(std::this_thread::get_id()) ^ static_cast<size_t>(tid)));
    int getKeyMax = std::max(0, cfg.warmupKeyCount - 1);
    std::uniform_int_distribution<int> getDist(0, getKeyMax);
    std::uniform_int_distribution<int> bd(cfg.minBatch, cfg.maxBatch);
    std::uniform_int_distribution<int> rd(1, 100);
    uint64_t putCounter = 0;

    for (int i = 0; i < cfg.opsPerThread; ++i) {
        bool isPut = rd(rng) <= cfg.putPercent;
        int batchSize = bd(rng);
        OpType op = isPut ? kOpPut : kOpGet;

        double s = NowUs();
        Result ret = MMC_ERROR;
        if (batchSize <= 1) {
            if (isPut) {
                std::string key = MakePutKey(rank, tid, putCounter++);
                ret = DoPut(client, key, rank, cfg.blobSize);
            } else {
                std::string key = MakeKey(getDist(rng));
                ret = DoGet(client, key, rank);
            }
        } else {
            std::vector<std::string> keys;
            keys.reserve(static_cast<size_t>(batchSize));
            if (isPut) {
                for (int j = 0; j < batchSize; ++j) {
                    keys.push_back(MakePutKey(rank, tid, putCounter++));
                }
                ret = DoBatchPut(client, keys, rank, cfg.blobSize);
            } else {
                for (int j = 0; j < batchSize; ++j) {
                    keys.push_back(MakeKey(getDist(rng)));
                }
                ret = DoBatchGet(client, keys, rank);
            }
        }
        double e = NowUs();
        if (ret == MMC_OK) stats.successCount[op]++; else stats.failureCount[op]++;
        stats.latency[op].Record(e - s);
    }
}

void WriteResult(ProcessResult &out, const ThreadStats &stats, double durationSec, int rank, int pid)
{
    out.rank = rank;
    out.pid = pid;
    out.durationSec = durationSec;
    for (int i = 0; i < kOpTypeCount; ++i) {
        out.ops[i].successCount = stats.successCount[i];
        out.ops[i].failureCount = stats.failureCount[i];
        stats.latency[i].ComputeStats(out.ops[i].avgUs, out.ops[i].p50Us, out.ops[i].p95Us,
                                       out.ops[i].p99Us, out.ops[i].minUs, out.ops[i].maxUs);
    }
    out.valid = 1;
}

pid_t StartPerfOnMetaService(int metaPid, const BenchConfig &cfg)
{
    std::string metaPidStr = std::to_string(metaPid);
    std::string freqStr = std::to_string(cfg.perfFreq);
    pid_t pid = fork();
    if (pid != 0) {
        return pid;
    }
    execlp("perf", "perf", "record", "-F", freqStr.c_str(), "-g", "-p", metaPidStr.c_str(), "-o", kDefaultPerfDataFile,
           nullptr);
    TermLog("[perf] failed to launch perf: %s\n", strerror(errno));
    _exit(kPerfExecFailCode);
}

void StopPerf(pid_t perfPid)
{
    if (perfPid <= 0) {
        return;
    }
    kill(perfPid, SIGINT);
    for (int i = 0; i < kPerfStopTimeoutSec; ++i) {
        int status = 0;
        pid_t r = waitpid(perfPid, &status, WNOHANG);
        if (r == perfPid || r == -1) {
            return;
        }
        sleep(1);
    }
    kill(perfPid, SIGKILL);
    int status = 0;
    waitpid(perfPid, &status, 0);
}

int RunMetaService(const std::string &metaUrl, const std::string &bmUrl,
                   const std::string &metricsUrl, const std::string &logFile,
                   uint64_t capacityMB)
{
    RedirectLogsToFile(logFile);

    mmc_meta_service_config_t cfg{};
    CopyStr(metaUrl, cfg.discoveryURL, sizeof(cfg.discoveryURL));
    CopyStr(bmUrl, cfg.configStoreURL, sizeof(cfg.configStoreURL));
    CopyStr(metricsUrl, cfg.httpURL, sizeof(cfg.httpURL));
    cfg.haEnable = false;
    cfg.logLevel = WARN_LEVEL;
    cfg.evictThresholdHigh = kEvictThresholdHigh;
    cfg.evictThresholdLow = kEvictThresholdLow;
    cfg.logRotationFileSize = kLogRotationFileSize;
    cfg.logRotationFileCount = kLogRotationFileCount;
    cfg.accTlsConfig.tlsEnable = false;

    ptracer_config_t ptraceConfig{.tracerType = kPtracerType, .dumpFilePath = kPtracerDumpPath};
    const auto ptraceResult = ptracer_init(&ptraceConfig);
    if (ptraceResult != MMC_OK) {
        TermLog("[meta_service] Warning, init ptracer failed, result: %d, msg: %s\n",
                ptraceResult, ptracer_get_last_err_msg());
    }

    auto svc = MmcMakeRef<MmcMetaService>("benchMetaService");
    if (svc->Start(cfg) != MMC_OK) {
        TermLog("[meta_service] Failed to start!\n");
        ptracer_uninit();
        return 1;
    }
    TermLog("[meta_service] Started at %s\n", metaUrl.c_str());

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    pthread_sigmask(SIG_BLOCK, &mask, nullptr);
    int sig = 0;
    sigwait(&mask, &sig);
    svc->Stop();
    ptracer_uninit();
    TermLog("[meta_service] Stopped (signal %d)\n", sig);
    return 0;
}

int RunClient(const BenchConfig &cfg, int clientIndex, ProcessResult *resultSlot,
              const std::string &metaUrl, const std::string &logFile)
{
    RedirectLogsToFile(logFile);

    uint32_t rank = static_cast<uint32_t>(clientIndex);
    uint64_t gva = kMockHbmGvaBase + static_cast<uint64_t>(clientIndex) * kMockHbmGvaStride;
    uint64_t capacity = cfg.capacityMB * kBytesPerMB;
    std::string clientName = "BenchClient_" + std::to_string(clientIndex);

    auto client = MetaNetClientFactory::GetInstance(metaUrl, clientName);
    if (client.Get() == nullptr || !client->Status()) {
        NetEngineOptions opts;
        opts.name = clientName;
        opts.threadCount = kNetClientThreadCount;
        opts.rankId = kMetaServiceRankId;
        opts.startListener = false;
        opts.tlsOption.tlsEnable = false;
        opts.logLevel = WARN_LEVEL;
        if (client->Start(opts) != MMC_OK || client->Connect(metaUrl) != MMC_OK) {
            TermLog("[client %d] Failed to connect!\n", clientIndex);
            return 1;
        }
    }

    Result bmRet = RegisterMockBm(*client.Get(), rank, gva, capacity);
    if (bmRet != MMC_OK) {
        TermLog("[client %d] BM register failed: %d\n", clientIndex, bmRet);
        client->Stop();
        return 1;
    }
    TermLog("[client %d] Connected, rank=%u, capacity=%llu MB\n", clientIndex, rank,
            static_cast<unsigned long long>(cfg.capacityMB));

    int warmupPerClient = cfg.warmupKeyCount / cfg.processCount;
    int warmupStart = clientIndex * warmupPerClient;
    for (int i = 0; i < warmupPerClient; ++i) {
        std::string key = MakeKey(warmupStart + i);
        DoPut(*client.Get(), key, rank, cfg.blobSize);
    }

    std::vector<ThreadStats> threadStats(static_cast<size_t>(cfg.threadCount));
    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(cfg.threadCount));

    double startUs = NowUs();
    for (int t = 0; t < cfg.threadCount; ++t) {
        workers.emplace_back(Worker, std::ref(*client.Get()), std::ref(cfg),
                             std::ref(threadStats[static_cast<size_t>(t)]), t, rank);
    }
    for (auto &w : workers) w.join();
    double endUs = NowUs();
    double durationSec = (endUs - startUs) / static_cast<double>(kMicroSecPerSec);

    ThreadStats merged;
    for (const auto &ts : threadStats) {
        for (int i = 0; i < kOpTypeCount; ++i) {
            merged.successCount[i] += ts.successCount[i];
            merged.failureCount[i] += ts.failureCount[i];
            merged.latency[i].MergeFrom(ts.latency[i]);
        }
    }

    WriteResult(*resultSlot, merged, durationSec, static_cast<int>(rank), getpid());

    uint64_t totalSucc = 0, totalFail = 0;
    for (int i = 0; i < kOpTypeCount; ++i) { totalSucc += merged.successCount[i]; totalFail += merged.failureCount[i]; }
    TermLog("[client %d] Done: %llu succ, %llu fail, %.2fs\n", clientIndex,
            static_cast<unsigned long long>(totalSucc),
            static_cast<unsigned long long>(totalFail), durationSec);

    client->Stop();
    return 0;
}

bool ParseArgs(int argc, char *argv[], BenchConfig &cfg)
{
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "-h" || a == "--help") {
            std::cout
                << "Usage: bench_meta_service [options]\n"
                << "  -p <processes>    Client process count                    (default: " << kDefaultProcessCount
                << ")\n"
                << "  -t <threads>      Threads per process                     (default: " << kDefaultThreadCount
                << ")\n"
                << "  -n <ops>          Operations per thread                    (default: " << kDefaultOpsPerThread
                << ")\n"
                << "  -k <keyspace>     Key space size                          (default: " << kDefaultKeySpaceSize
                << ")\n"
                << "  -w <warmup>       Warmup key count (Put pre-fill)         (default: " << kDefaultWarmupKeyCount
                << ")\n"
                << "  -s <blobsize>     Blob size in bytes                      (default: " << kDefaultBlobSize << ")\n"
                << "  -r <putPercent>   Put percentage (1-99)                    (default: " << kDefaultPutPercent
                << ")\n"
                << "  -b <min,max>      Batch size range (comma-separated)      (default: " << kDefaultMinBatch << ","
                << kDefaultMaxBatch << ")\n"
                << "  -c <capacityMB>   Mock HBM capacity per rank in MB        (default: " << kDefaultCapacityMB
                << ")\n"
                << "  -l <logFile>      Log file for MMC library output          (default: " << kDefaultLogFile << ")\n"
                << "  --perf             Enable perf profiling of meta_service     (default: off)\n"
                << "  --perf-freq <hz>   perf record sample frequency                (default: " << kDefaultPerfFreq
                << ")\n";
            return false;
        }
        if (a == "--perf") {
            cfg.perfEnable = true;
            continue;
        }
        if (i + 1 >= argc) { std::cerr << "Missing value for " << a << "\n"; return false; }
        std::string v = argv[++i];
        if (a == "-p") cfg.processCount = std::max(1, std::min(kMaxProcessCount, std::atoi(v.c_str())));
        else if (a == "-t") cfg.threadCount = std::max(1, std::atoi(v.c_str()));
        else if (a == "-n") cfg.opsPerThread = std::max(1, std::atoi(v.c_str()));
        else if (a == "-k") cfg.keySpaceSize = std::max(1, std::atoi(v.c_str()));
        else if (a == "-w") cfg.warmupKeyCount = std::max(0, std::atoi(v.c_str()));
        else if (a == "-s") cfg.blobSize = static_cast<uint64_t>(std::max(1, std::atoi(v.c_str())));
        else if (a == "-r") cfg.putPercent = std::max(1, std::min(99, std::atoi(v.c_str())));
        else if (a == "-b") {
            size_t comma = v.find(',');
            if (comma != std::string::npos) {
                cfg.minBatch = std::max(1, std::atoi(v.substr(0, comma).c_str()));
                cfg.maxBatch = std::max(cfg.minBatch, std::atoi(v.substr(comma + 1).c_str()));
            } else {
                cfg.minBatch = 1;
                cfg.maxBatch = std::max(1, std::atoi(v.c_str()));
            }
        }
        else if (a == "-c") cfg.capacityMB = static_cast<uint64_t>(std::max(1, std::atoi(v.c_str())));
        else if (a == "-l") cfg.logFile = v;
        else if (a == "--perf-freq")
            cfg.perfFreq = std::max(1, std::atoi(v.c_str()));
        else { std::cerr << "Unknown: " << a << "\n"; return false; }
    }
    return true;
}
} // namespace

int main(int argc, char *argv[])
{
    BenchConfig cfg;
    if (!ParseArgs(argc, argv, cfg)) return 1;

    gTermFd = dup(STDERR_FILENO);
    if (gTermFd < 0) gTermFd = STDERR_FILENO;

    FILE *truncateLog = fopen(cfg.logFile.c_str(), "w");
    if (truncateLog) fclose(truncateLog);

    std::cout << "============================================================\n"
              << "  MetaService Multi-Process Benchmark (Put/Get)\n"
              << "============================================================\n"
              << "Configuration:\n"
              << "  Processes:    " << cfg.processCount << "\n"
              << "  Threads/proc: " << cfg.threadCount << "\n"
              << "  Ops/thread:   " << cfg.opsPerThread << "\n"
              << "  Total ops:    " << (cfg.processCount * cfg.threadCount * cfg.opsPerThread) << "\n"
              << "  Key space:    " << cfg.keySpaceSize << "\n"
              << "  Blob size:    " << cfg.blobSize << " bytes\n"
              << "  Warmup keys:  " << cfg.warmupKeyCount << "\n"
              << "  Put percent:  " << cfg.putPercent << "%\n"
              << "  Batch range:  [" << cfg.minBatch << ", " << cfg.maxBatch << "]\n"
              << "  HBM/proc:     " << cfg.capacityMB << " MB\n"
              << "  Log file:      " << cfg.logFile << "\n"
              << "  Perf:          "
              << (cfg.perfEnable ? std::string("record -> ") + kDefaultPerfDataFile : std::string("off")) << "\n"
              << std::endl;

    std::string metaUrl = "tcp://127.0.0.1:" + std::to_string(kMetaServicePort);
    std::string bmUrl = "tcp://127.0.0.1:" + std::to_string(kConfigStorePort);
    std::string metricsUrl = "http://127.0.0.1:" + std::to_string(kMetricsPort);

    size_t shmSize = sizeof(ProcessResult) * static_cast<size_t>(cfg.processCount);
    auto *sharedResults = static_cast<ProcessResult *>(
        mmap(nullptr, shmSize, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0));
    if (sharedResults == MAP_FAILED) {
        std::cerr << "Failed to create shared memory!" << std::endl;
        return 1;
    }
    std::memset(sharedResults, 0, shmSize);

    std::cout << "[1/3] Starting meta_service process..." << std::endl;
    pid_t metaPid = fork();
    if (metaPid == 0) {
        return RunMetaService(metaUrl, bmUrl, metricsUrl, cfg.logFile, cfg.capacityMB);
    }
    if (metaPid < 0) {
        std::cerr << "Failed to fork meta_service!" << std::endl;
        munmap(sharedResults, shmSize);
        return 1;
    }
    sleep(kMetaServiceReadyWaitSec);
    std::cout << "meta_service started (pid=" << metaPid << ")" << std::endl;

    pid_t perfPid = -1;
    if (cfg.perfEnable) {
        perfPid = StartPerfOnMetaService(metaPid, cfg);
        if (perfPid > 0) {
            sleep(kPerfReadyWaitSec);
            int perfStatus = 0;
            pid_t r = waitpid(perfPid, &perfStatus, WNOHANG);
            if (r == perfPid || r == -1) {
                TermLog("[perf] perf exited early (perf installed? permissions?), profiling disabled\n");
                perfPid = -1;
            } else {
                TermLog("[perf] profiling meta_service (pid=%d) -> %s\n", metaPid, kDefaultPerfDataFile);
            }
        } else {
            TermLog("[perf] failed to fork perf process, profiling disabled\n");
            perfPid = -1;
        }
    }

    std::cout << "\n[2/3] Forking " << cfg.processCount << " client processes..." << std::endl;
    std::vector<pid_t> clientPids;
    for (int i = 0; i < cfg.processCount; ++i) {
        pid_t pid = fork();
        if (pid == 0) {
            int ret = RunClient(cfg, i, &sharedResults[i], metaUrl, cfg.logFile);
            _exit(ret);
        }
        if (pid < 0) {
            std::cerr << "Failed to fork client " << i << "!" << std::endl;
        } else {
            clientPids.push_back(pid);
        }
    }

    std::cout << "\n[3/3] Waiting for " << clientPids.size() << " clients to finish..." << std::endl;
    for (pid_t pid : clientPids) {
        int status = 0;
        waitpid(pid, &status, 0);
    }

    if (perfPid > 0) {
        StopPerf(perfPid);
        TermLog("[perf] data saved to %s (view: perf report -i %s)\n", kDefaultPerfDataFile, kDefaultPerfDataFile);
    }

    kill(metaPid, SIGTERM);
    int metaStatus = 0;
    waitpid(metaPid, &metaStatus, 0);

    std::vector<ProcessResult> results;
    for (int i = 0; i < cfg.processCount; ++i) {
        if (sharedResults[i].valid) {
            results.push_back(sharedResults[i]);
        }
    }

    if (!results.empty()) {
        PrintAggReport(results, cfg);
    } else {
        std::cerr << "No valid results collected!" << std::endl;
    }

    munmap(sharedResults, shmSize);
    std::cout << "Benchmark finished." << std::endl;
    return 0;
}
