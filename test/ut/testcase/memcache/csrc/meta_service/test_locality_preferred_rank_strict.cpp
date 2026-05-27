#include "mmc_global_allocator.h"
#include "mmc_ref.h"
#include "gtest/gtest.h"

using namespace ock::mmc;

TEST(TestLocalityPreferredRankStrict, StrictPreferredRankFailWhenUnavailable)
{
    MmcGlobalAllocatorPtr allocator = MmcMakeRef<MmcGlobalAllocator>();
    const uint64_t size = SIZE_32K * 10;

    for (int rank = 0; rank < 2; ++rank) {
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
    req.preferredRank_ = {0};
    req.strictPlacement_ = 1;
    req.requiredCapabilities_ = {{"tier", "gold"}};

    auto capFn = [](uint32_t rank, const std::map<std::string, std::string> &reqCaps) {
        if (reqCaps.empty()) {
            return true;
        }
        return (rank == 1); // only rank1 matches, so preferred rank0 must fail in strict mode
    };

    std::vector<MmcMemBlobPtr> blobs;
    EXPECT_EQ(allocator->Alloc(req, blobs, nullptr, capFn), MMC_ERROR);
}
