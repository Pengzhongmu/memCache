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
#ifndef MEM_FABRIC_MMC_LOCALITY_STRATEGY_H
#define MEM_FABRIC_MMC_LOCALITY_STRATEGY_H

#include <vector>
#include <set>
#include <random>
#include <algorithm>
#include <ostream>
#include <cstdint>
#include "mmc_mem_blob.h"
#include "mmc_types.h"
#include "mmc_blob_allocator.h"
#include "mmc_msg_base.h"
#include "mmc_msg_client_meta.h"

namespace ock {
namespace mmc {

#define ALLOC_FLAGS_GVA_MALLOC_MASK (1 << 8) // 标记 alloc 是由 malloc 接口触发
enum AllocFlags {
    ALLOC_FORCE_BY_RANK = 1 << 0, // 按照rank强制分配
    ALLOC_RANDOM = 1 << 1,
    ALLOC_ARRANGE = 1 << 2,
};

struct MmcLocalMemCurInfo {
    uint64_t capacity_;
};

using MmcMemPoolCurInfo = std::map<MmcLocation, MmcLocalMemCurInfo>;

using MmcAllocators = std::map<MmcLocation, MmcBlobAllocatorPtr>;
using GetNodeByRankFn = std::function<bool(uint32_t, std::string&)>;
using CapMatchFn = std::function<bool(uint32_t, const std::map<std::string, std::string>&)>;

enum AntiAffinityLevel : uint8_t { AA_NONE = 0, AA_RANK = 1, AA_NODE = 2 };

struct PlacementContext {
    std::unordered_set<uint32_t> usedRanks;
    std::unordered_set<std::string> usedNodes;
};

class MmcLocalityStrategy : public MmcReferable {
public:
    static Result ArrangeLocality(const MmcAllocators &allocators, const AllocOptions &allocReq,
                                  std::vector<MmcMemBlobPtr> &blobs, std::unordered_set<uint32_t> &excludeRanks,
                                  const GetNodeByRankFn &getNodeFn = nullptr, const CapMatchFn &capFn = nullptr)
    {
        if (allocators.empty()) {
            MMC_LOG_ERROR("Cannot allocate blob, allocators empty");
            return MMC_ERROR;
        }
        if (allocReq.numBlobs_ == 0) {
            MMC_LOG_ERROR("Cannot allocate blob, numBlobs is zero");
            return MMC_ERROR;
        }
        return RandomAssign(allocators, allocReq, blobs, excludeRanks, getNodeFn, capFn);
    }

    static Result ForceAssign(const MmcAllocators &allocators, const AllocOptions &allocReq,
                              std::vector<MmcMemBlobPtr> &blobs)
    {
        if (allocators.empty()) {
            MMC_LOG_ERROR("Cannot allocate blob, allocators empty");
            return MMC_ERROR;
        }
        if (allocReq.numBlobs_ != 1) {
            MMC_LOG_ERROR("force assign allocate blob numBlobs must be 1");
            return MMC_ERROR;
        }
        MmcLocation location{};
        location.mediaType_ = static_cast<MediaType>(allocReq.mediaType_);
        location.rank_ = allocReq.preferredRank_.empty() ? 0 : allocReq.preferredRank_[0];
        auto itPrefer = allocators.find(location);
        if (itPrefer == allocators.end()) {
            MMC_LOG_ERROR("Cannot force assign allocate blob, allocator rank: " << location.rank_ << " media type: "
                                                                                << location.mediaType_ << " not found");
            return MMC_ERROR;
        }
        auto it = itPrefer;

        auto allocator = it->second;
        if (allocator == nullptr) {
            MMC_LOG_ERROR("Cannot force assign allocate blob, allocator rank: "
                          << location.rank_ << " media type: " << location.mediaType_ << " is nullptr");
            return MMC_ERROR;
        }
        MmcMemBlobPtr blob = allocator->Alloc(allocReq.blobSize_);
        if (blob != nullptr) {
            blobs.push_back(blob);
        } else {
            MMC_LOG_ERROR("Cannot force assign allocate blob, allocator rank: "
                          << location.rank_ << " media type: " << location.mediaType_ << " cannot alloc space");
            return MMC_ERROR;
        }

        return MMC_OK;
    }

    static Result RandomAssign(const MmcAllocators &allocators, const AllocOptions &allocReq,
                               std::vector<MmcMemBlobPtr> &blobs, std::unordered_set<uint32_t> &excludeRanks,
                               const GetNodeByRankFn &getNodeFn = nullptr, const CapMatchFn &capFn = nullptr)
    {
        if (allocators.empty()) {
            MMC_LOG_ERROR("Cannot allocate blob, allocators empty");
            return MMC_ERROR;
        }
        MmcLocation lowerBound;
        MmcLocation upperBound;
        lowerBound.mediaType_ = static_cast<MediaType>(allocReq.mediaType_);
        lowerBound.rank_ = std::numeric_limits<uint32_t>::min();
        upperBound.mediaType_ = static_cast<MediaType>(allocReq.mediaType_);
        upperBound.rank_ = std::numeric_limits<uint32_t>::max();
        auto first = allocators.lower_bound(lowerBound);
        auto last = allocators.upper_bound(upperBound);

        std::vector<decltype(first)> candidates;
        for (auto it = first; it != last; ++it) {
            candidates.push_back(it);
        }
        if (candidates.empty()) {
            MMC_LOG_ERROR("No allocators found for media type: " << allocReq.mediaType_);
            return MMC_ERROR;
        }

        std::random_device rd;
        std::mt19937 rng(rd());
        std::unordered_set<uint32_t> forbiddenRanks(allocReq.forbiddenRank_.begin(), allocReq.forbiddenRank_.end());
        std::unordered_set<std::string> forbiddenNodes(allocReq.forbiddenNode_.begin(), allocReq.forbiddenNode_.end());

        PlacementContext ctx;
        const uint8_t aaLevel = allocReq.antiAffinityLevel_;

        for (uint32_t i = 0; i < allocReq.numBlobs_; ++i) {
            std::shuffle(candidates.begin(), candidates.end(), rng);
            bool allocated = false;

            auto tryAllocRank = [&](uint32_t rank) -> bool {
                MmcLocation location{};
                location.mediaType_ = static_cast<MediaType>(allocReq.mediaType_);
                location.rank_ = rank;
                auto itPrefer = allocators.find(location);
                if (itPrefer == allocators.end() || itPrefer->second == nullptr) {
                    return false;
                }
                if (excludeRanks.find(rank) != excludeRanks.end() || forbiddenRanks.find(rank) != forbiddenRanks.end()) {
                    return false;
                }
                if (capFn != nullptr && !capFn(rank, allocReq.requiredCapabilities_)) {
                    return false;
                }
                std::string nodeId;
                bool hasNode = (getNodeFn != nullptr) && getNodeFn(rank, nodeId);
                if (hasNode && forbiddenNodes.find(nodeId) != forbiddenNodes.end()) {
                    return false;
                }
                if (aaLevel == AA_RANK && ctx.usedRanks.find(rank) != ctx.usedRanks.end()) {
                    return false;
                }
                if (aaLevel == AA_NODE) {
                    if (!hasNode) {
                        if (allocReq.strictPlacement_ != 0) {
                            return false;
                        }
                    } else if (ctx.usedNodes.find(nodeId) != ctx.usedNodes.end()) {
                        return false;
                    }
                }
                MmcMemBlobPtr blob = itPrefer->second->Alloc(allocReq.blobSize_);
                if (blob == nullptr) {
                    return false;
                }
                blobs.push_back(blob);
                excludeRanks.insert(rank);
                ctx.usedRanks.insert(rank);
                if (hasNode) {
                    ctx.usedNodes.insert(nodeId);
                }
                return true;
            };

            if (i < allocReq.preferredRank_.size()) {
                if (tryAllocRank(allocReq.preferredRank_[i])) {
                    allocated = true;
                } else if (allocReq.strictPlacement_ != 0) {
                    MMC_LOG_ERROR("Strict preferred rank allocation failed at index: " << i);
                    return MMC_ERROR;
                }
            }

            if (!allocated) {
                for (const auto &it : candidates) {
                    if (tryAllocRank(it->first.rank_)) {
                        allocated = true;
                        break;
                    }
                }
            }

            if (!allocated) {
                if (allocReq.strictPlacement_ != 0 && aaLevel == AA_NODE) {
                    MMC_LOG_ERROR("RandomAssign failed: strict node anti-affinity unsatisfied or node metadata missing");
                } else {
                    MMC_LOG_ERROR("RandomAssign failed to allocate all blobs. Requested: " << allocReq.numBlobs_);
                }
                return MMC_ERROR;
            }
        }
        return MMC_OK;
    }
};

} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MMC_LOCALITY_STRATEGY_H