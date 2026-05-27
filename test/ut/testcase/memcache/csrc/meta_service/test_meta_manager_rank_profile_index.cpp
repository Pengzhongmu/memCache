#include "mmc_meta_manager.h"
#include "mmc_ref.h"
#include "gtest/gtest.h"

using namespace ock::mmc;

TEST(TestMetaManagerRankProfileIndex, UpsertUpdateAndRemoveIndex)
{
    MmcRef<MmcMetaManager> mgr = MmcMakeRef<MmcMetaManager>(2000, 70, 60, false);

    RankRuntimeProfile p1;
    p1.nodeId = "node-a";
    p1.capabilities = {{"device_class", "ascend.a2"}};
    ASSERT_EQ(mgr->UpsertRankProfile(10, p1), MMC_OK);

    std::string nodeId;
    ASSERT_TRUE(mgr->GetNodeIdByRank(10, nodeId));
    EXPECT_EQ(nodeId, "node-a");
    EXPECT_TRUE(mgr->IsRankCapabilityMatched(10, {{"device_class", "ascend.a2"}}));
    EXPECT_FALSE(mgr->IsRankCapabilityMatched(10, {{"device_class", "ascend.a3"}}));

    RankRuntimeProfile p2;
    p2.nodeId = "node-b";
    p2.capabilities = {{"device_class", "ascend.a3"}, {"rdma", "true"}};
    ASSERT_EQ(mgr->UpsertRankProfile(10, p2), MMC_OK);

    ASSERT_TRUE(mgr->GetNodeIdByRank(10, nodeId));
    EXPECT_EQ(nodeId, "node-b");
    EXPECT_TRUE(mgr->IsRankCapabilityMatched(10, {{"device_class", "ascend.a3"}}));
    EXPECT_TRUE(mgr->IsRankCapabilityMatched(10, {{"device_class", "ascend.a3"}, {"rdma", "true"}}));

    ASSERT_EQ(mgr->RemoveRankProfile(10), MMC_OK);
    EXPECT_FALSE(mgr->GetNodeIdByRank(10, nodeId));
}
