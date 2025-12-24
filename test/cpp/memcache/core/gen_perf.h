//
// Created by l30026942 on 25-12-9.
//

#ifndef MEMFABRIC_HYBRID_GEN_PERF_H
#define MEMFABRIC_HYBRID_GEN_PERF_H
#include <iostream>
#include <sstream>
#include <vector>
#include <string>
#include <memory>
#include <chrono>
#include <atomic>
#include <cstring>
#include "mmcache_store.h"
#include "../utils/helper.h"
#include "../utils/helper.h"
#include <thread>
#include <vector>
#include "mmcache_store.h"
using namespace ock::mmc;
int gen(MmcacheStore *store, std::string &rankId, uint32_t keyCount, uint32_t dummyCount, std::string &size, void *patternBuffer, bool useCuda);
int perf(MmcacheStore *store, std::string &size, uint32_t keyCount, uint32_t dummyCount, uint32_t numThreads,
         std::vector<std::string> &ranks, uint32_t qps, uint32_t duration, std::vector<uint64_t> &durations_us,
         std::vector<uint32_t> ranksCrc32,
         bool &crcVerifyResult,
         bool useCuda);
#endif //MEMFABRIC_HYBRID_GEN_PERF_H
