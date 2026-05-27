#include "mmc_global_allocator.h"
#include "mmc_ref.h"
#include "gtest/gtest.h"

using namespace ock::mmc;

TEST(TestLocalityCapabilityFilter, SelectRankByCapabilities)
{
    MmcGlobalAllocatorPtr allocator = MmcMakeRef<MmcGlobalAllocator>();
    const uint64_t size = SIZE_32K * 10;

    for (int rank = 0; rank < 3; ++rank) {
        MmcLocation loc{static_cast<uint32_t>(rank), MEDIA_DRAM};
        MmcLocalMemlInitInfo info{size * static_cast<uint64_t>(rank), size};
        std::map<std::string, MmcMemBlobDesc> blobMap;
        ASSERT_EQ(allocator->Mount(loc, info), MMC_OK);
        ASSERT_EQ(allocator->BuildFromBlobs(loc, blobMap), MMC_OK);
        ASSERT_EQ(allocator->Start(loc), MMC_OK);
    }

    AllocOptions req;
    req.blobSize_ = SIZE_32K;
    req.numBlobs_ = 1;
    req.mediaType_ = MEDIA_DRAM;
    req.flags_ = ALLOC_RANDOM;
    req.requiredCapabilities_ = {{"device_class", "ascend.a3"}};

    auto capFn = [](uint32_t rank, const std::map<std::string, std::string> &reqCaps) {
        auto it = reqCaps.find("device_class");
        if (it == reqCaps.end()) {
            return true;
        }
        if (it->second == "ascend.a3") {
            return rank == 1;
        }
        return false;
    };

    std::vector<MmcMemBlobPtr> blobs;
    ASSERT_EQ(allocator->Alloc(req, blobs, nullptr, capFn), MMC_OK);
    ASSERT_EQ(blobs.size(), 1U);
    EXPECT_EQ(blobs[0]->Rank(), 1U);
}
