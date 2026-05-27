#include "mmc_global_allocator.h"
#include "mmc_ref.h"
#include "gtest/gtest.h"

using namespace ock::mmc;

TEST(TestLocalityForbiddenNodeRank, RespectForbiddenRankAndNode)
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

    auto getNodeFn = [](uint32_t rank, std::string &nodeId) {
        if (rank == 2) {
            nodeId = "node-c";
        } else {
            nodeId = "node-ab";
        }
        return true;
    };

    AllocOptions req;
    req.blobSize_ = SIZE_32K;
    req.numBlobs_ = 1;
    req.mediaType_ = MEDIA_DRAM;
    req.flags_ = ALLOC_RANDOM;
    req.forbiddenRank_ = {0};
    req.forbiddenNode_ = {"node-ab"};

    std::vector<MmcMemBlobPtr> blobs;
    ASSERT_EQ(allocator->Alloc(req, blobs, getNodeFn, nullptr), MMC_OK);
    ASSERT_EQ(blobs.size(), 1U);
    EXPECT_EQ(blobs[0]->Rank(), 2U);
}
