#include "mmc_global_allocator.h"
#include "mmc_ref.h"
#include "gtest/gtest.h"

using namespace ock::mmc;

TEST(TestLocalityNodeAntiAffinity, AvoidSameNodeForReplicas)
{
    MmcGlobalAllocatorPtr allocator = MmcMakeRef<MmcGlobalAllocator>();
    const uint64_t size = SIZE_32K * 10;

    for (int rank = 0; rank < 4; ++rank) {
        MmcLocation loc{static_cast<uint32_t>(rank), MEDIA_DRAM};
        MmcLocalMemlInitInfo info{size * static_cast<uint64_t>(rank), size};
        std::map<std::string, MmcMemBlobDesc> blobMap;
        ASSERT_EQ(allocator->Mount(loc, info), MMC_OK);
        ASSERT_EQ(allocator->BuildFromBlobs(loc, blobMap), MMC_OK);
        ASSERT_EQ(allocator->Start(loc), MMC_OK);
    }

    AllocOptions req;
    req.blobSize_ = SIZE_32K;
    req.numBlobs_ = 3;
    req.mediaType_ = MEDIA_DRAM;
    req.flags_ = ALLOC_RANDOM;
    req.antiAffinityLevel_ = AA_NODE;

    std::vector<MmcMemBlobPtr> blobs;
    auto getNodeFn = [](uint32_t rank, std::string &nodeId) {
        nodeId = (rank < 2) ? "node-a" : "node-b";
        return true;
    };

    ASSERT_EQ(allocator->Alloc(req, blobs, getNodeFn, nullptr), MMC_ERROR);

    req.numBlobs_ = 2;
    blobs.clear();
    ASSERT_EQ(allocator->Alloc(req, blobs, getNodeFn, nullptr), MMC_OK);
    ASSERT_EQ(blobs.size(), 2U);
    std::string n0, n1;
    ASSERT_TRUE(getNodeFn(blobs[0]->Rank(), n0));
    ASSERT_TRUE(getNodeFn(blobs[1]->Rank(), n1));
    EXPECT_NE(n0, n1);
}
