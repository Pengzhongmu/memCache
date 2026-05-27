#include "mmc_global_allocator.h"
#include "mmc_ref.h"
#include "gtest/gtest.h"

using namespace ock::mmc;

TEST(TestLocalityStrictNodeMetadata, StrictNodeAntiAffinityFailsWhenNodeUnknown)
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
    req.numBlobs_ = 2;
    req.mediaType_ = MEDIA_DRAM;
    req.flags_ = ALLOC_RANDOM;
    req.antiAffinityLevel_ = AA_NODE;
    req.strictPlacement_ = 1;

    auto getNodeFn = [](uint32_t rank, std::string &nodeId) {
        if (rank == 0) {
            nodeId = "node-a";
            return true;
        }
        return false; // rank1 node metadata missing
    };

    std::vector<MmcMemBlobPtr> blobs;
    EXPECT_EQ(allocator->Alloc(req, blobs, getNodeFn, nullptr), MMC_ERROR);
}
