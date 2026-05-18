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

#ifndef MEM_FABRIC_MMC_META_GVA_INDEX_H
#define MEM_FABRIC_MMC_META_GVA_INDEX_H

#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "mmc_mem_obj_meta.h"
#include "mmc_types.h"

namespace ock {
namespace mmc {

constexpr uint64_t GVA_INDEX_PAGE_SIZE = 4096ULL;

class MmcMetaGvaIndex {
public:
    struct PendingWriteInfo {
        std::string key_;
        uint64_t operateId_ = 0;
        MmcMemObjMetaPtr objMeta_;
        MmcMemBlobPtr blob_;
        std::map<size_t, size_t> ranges_;

        bool Fill(size_t start, size_t fillSize);

        bool operator==(const PendingWriteInfo &other) const
        {
            return key_ == other.key_ && operateId_ == other.operateId_;
        }
    };

    struct ReadableInfo {
        std::string key_;
        MmcMemObjMetaPtr objMeta_;
        MmcMemBlobPtr blob_;

        bool operator==(const ReadableInfo &other) const
        {
            return key_ == other.key_ && objMeta_ == other.objMeta_ && blob_ == other.blob_;
        }
    };

    Result RegisterSegment(const MmcLocation &loc, const MmcLocalMemlInitInfo &localMemInitInfo);

    void UnregisterSegment(const MmcLocation &loc);

    Result RegisterReadable(const std::string &key, const MmcMemObjMetaPtr &objMeta, const MmcMemBlobPtr &blob);

    void UnregisterReadable(const MmcMemBlobPtr &blob);

    Result RegisterPendingWrite(const std::string &key, uint64_t operateId, const MmcMemObjMetaPtr &objMeta,
                                const MmcMemBlobPtr &blob);

    void UnregisterPendingWrite(const MmcMemBlobPtr &blob);

    bool QueryReadable(uint64_t gva, uint64_t size, ReadableInfo &info);

    bool UpdatePendingWrite(uint64_t gva, uint64_t size, bool removeDirectly, PendingWriteInfo &info, bool &filled);

private:
    template<typename T>
    struct SegmentNamespaceIndex {
        std::unordered_map<uint64_t, T> entriesByStart_;
        std::unordered_map<uint64_t, uint64_t> pageToStart_;
    };

    struct SegmentReverseIndex {
        MmcLocation loc_{};
        uint64_t startGva_{0};
        uint64_t endGva_{0};
        std::mutex mutex_;
        SegmentNamespaceIndex<PendingWriteInfo> pendingWrite_;
        SegmentNamespaceIndex<ReadableInfo> readable_;

        bool Contains(uint64_t gva) const
        {
            return startGva_ <= gva && gva < endGva_;
        }
    };

    static const MmcMemBlobPtr &GetBlob(const PendingWriteInfo &info)
    {
        return info.blob_;
    }

    static const MmcMemBlobPtr &GetBlob(const ReadableInfo &info)
    {
        return info.blob_;
    }

    uint64_t PageId(const SegmentReverseIndex &segment, uint64_t gva) const
    {
        return (gva - segment.startGva_) / GVA_INDEX_PAGE_SIZE;
    }

    uint64_t CoveredPageCount(uint64_t size) const
    {
        return size == 0 ? 0 : ((size + GVA_INDEX_PAGE_SIZE - 1ULL) / GVA_INDEX_PAGE_SIZE);
    }

    std::shared_ptr<SegmentReverseIndex> FindSegmentByGvaLocked(uint64_t gva);

    std::shared_ptr<SegmentReverseIndex> FindSegmentByLocationLocked(const MmcLocation &loc);

    template<typename T>
    Result AddBlobToNamespace(SegmentNamespaceIndex<T> &nameSpace, SegmentReverseIndex &segment, uint64_t gva,
                              uint64_t size, const T &info)
    {
        if (size == 0 || gva < segment.startGva_ || gva > segment.endGva_ || size > (segment.endGva_ - gva)) {
            return MMC_INVALID_PARAM;
        }

        auto existing = nameSpace.entriesByStart_.find(gva);
        if (existing != nameSpace.entriesByStart_.end()) {
            return existing->second == info ? MMC_OK : MMC_ERROR;
        }

        const uint64_t pageCount = CoveredPageCount(size);
        const uint64_t firstPage = PageId(segment, gva);
        for (uint64_t i = 0; i < pageCount; ++i) {
            auto pageIt = nameSpace.pageToStart_.find(firstPage + i);
            if (pageIt != nameSpace.pageToStart_.end() && pageIt->second != gva) {
                return MMC_ERROR;
            }
        }

        nameSpace.entriesByStart_.emplace(gva, info);
        for (uint64_t i = 0; i < pageCount; ++i) {
            nameSpace.pageToStart_[firstPage + i] = gva;
        }
        return MMC_OK;
    }

    template<typename T>
    T *QueryBlobInNamespace(SegmentNamespaceIndex<T> &nameSpace, SegmentReverseIndex &segment, uint64_t gva, uint64_t size)
    {
        if (size == 0 || !segment.Contains(gva)) {
            return nullptr;
        }

        auto pageIt = nameSpace.pageToStart_.find(PageId(segment, gva));
        if (pageIt == nameSpace.pageToStart_.end()) {
            return nullptr;
        }

        auto entryIt = nameSpace.entriesByStart_.find(pageIt->second);
        if (entryIt == nameSpace.entriesByStart_.end()) {
            return nullptr;
        }

        const auto &blob = GetBlob(entryIt->second);
        if (blob == nullptr) {
            return nullptr;
        }

        const uint64_t blobStart = blob->Gva();
        const uint64_t blobSize = blob->Size();
        if (gva < blobStart || gva > std::numeric_limits<uint64_t>::max() - size) {
            return nullptr;
        }
        if ((gva + size) > (blobStart + blobSize)) {
            return nullptr;
        }
        return &(entryIt->second);
    }

    template<typename T>
    void RemoveBlobFromNamespace(SegmentNamespaceIndex<T> &nameSpace, SegmentReverseIndex &segment, uint64_t gva)
    {
        auto entryIt = nameSpace.entriesByStart_.find(gva);
        if (entryIt == nameSpace.entriesByStart_.end()) {
            return;
        }

        const auto &blob = GetBlob(entryIt->second);
        if (blob != nullptr) {
            const uint64_t pageCount = CoveredPageCount(blob->Size());
            const uint64_t firstPage = PageId(segment, gva);
            for (uint64_t i = 0; i < pageCount; ++i) {
                auto pageIt = nameSpace.pageToStart_.find(firstPage + i);
                if (pageIt != nameSpace.pageToStart_.end() && pageIt->second == gva) {
                    nameSpace.pageToStart_.erase(pageIt);
                }
            }
        }

        nameSpace.entriesByStart_.erase(entryIt);
    }

private:
    std::mutex segmentsMutex_;
    std::vector<std::shared_ptr<SegmentReverseIndex>> segmentIndexes_;
};

} // namespace mmc
} // namespace ock

#endif // MEM_FABRIC_MMC_META_GVA_INDEX_H
