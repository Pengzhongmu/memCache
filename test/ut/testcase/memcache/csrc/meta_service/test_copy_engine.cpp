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

#include "gtest/gtest.h"

#include <cstdint>
#include <vector>

#include "mmc_bm_proxy.h"
#include "mmc_copy_engine.h"
#include "mmc_types.h"
#include "smem.h"

extern "C" uint32_t mmc_test_get_last_smem_copy_flags();
extern "C" void mmc_test_reset_last_smem_copy_flags();

using namespace ock::mmc;

TEST(TestCopyEngine, ConfigureAndApplyFlags)
{
    MmcCopyEngine::Instance().Configure("device_sdma", "sdma");
    EXPECT_EQ(MmcCopyEngine::Instance().Apply(0), 0U);
    EXPECT_EQ(MmcCopyEngine::Instance().Apply(ASYNC_COPY_FLAG), static_cast<uint32_t>(ASYNC_COPY_FLAG));

    MmcCopyEngine::Instance().Configure("device_sdma", "mte");
    EXPECT_EQ(MmcCopyEngine::Instance().Apply(0), static_cast<uint32_t>(COPY_EXTEND_FLAG));
    EXPECT_EQ(MmcCopyEngine::Instance().Apply(ASYNC_COPY_FLAG),
              static_cast<uint32_t>(ASYNC_COPY_FLAG | COPY_EXTEND_FLAG));

    // mte only meaningful for device_sdma, should fall back to sdma on other protocol.
    MmcCopyEngine::Instance().Configure("host_rdma", "mte");
    EXPECT_EQ(MmcCopyEngine::Instance().Apply(0), 0U);
    EXPECT_EQ(MmcCopyEngine::Instance().Apply(ASYNC_COPY_FLAG), static_cast<uint32_t>(ASYNC_COPY_FLAG));
}

TEST(TestCopyEngine, MmcBmProxyPutGetFlags)
{
    MmcBmProxyPtr bmProxy = MmcBmProxyFactory::GetInstance("copy_engine_proxy");
    ASSERT_NE(bmProxy.Get(), nullptr);

    mmc_bm_init_config_t initConfig{};
    initConfig.logLevel = INFO_LEVEL;
    initConfig.ipPort = "tcp://127.0.0.1:12345";
    initConfig.worldSize = 1;
    initConfig.deviceId = 0;
    initConfig.hcomUrl = "tcp://127.0.0.1:12346";
    initConfig.flags = 0;

    mmc_bm_create_config_t createConfig{};
    createConfig.id = 1;
    createConfig.memberSize = 1;
    createConfig.dataOpType = "device_sdma";
    createConfig.localDRAMSize = 1024 * 1024;
    createConfig.localHBMSize = 0;
    createConfig.flags = 0;

    ASSERT_EQ(bmProxy->InitBm(initConfig, createConfig), MMC_OK);

    // Enable MTE.
    MmcCopyEngine::Instance().Configure("device_sdma", "mte");

    std::vector<uint8_t> payload(256, 7);
    mmc_buffer buf{};
    buf.addr = reinterpret_cast<uint64_t>(payload.data());
    buf.type = MEDIA_DRAM;
    buf.offset = 0;
    buf.len = payload.size();

    const uint64_t dst = bmProxy->GetGva(MEDIA_DRAM);
    ASSERT_NE(dst, 0U);

    mmc_test_reset_last_smem_copy_flags();
    ASSERT_EQ(bmProxy->Put(&buf, dst, payload.size()), MMC_OK);
    const uint32_t putFlags = mmc_test_get_last_smem_copy_flags();
    EXPECT_NE((putFlags & static_cast<uint32_t>(ASYNC_COPY_FLAG)), 0U);
    EXPECT_NE((putFlags & static_cast<uint32_t>(COPY_EXTEND_FLAG)), 0U);

    mmc_test_reset_last_smem_copy_flags();
    ASSERT_EQ(bmProxy->Get(&buf, dst, payload.size()), MMC_OK);
    const uint32_t getFlags = mmc_test_get_last_smem_copy_flags();
    EXPECT_NE((getFlags & static_cast<uint32_t>(ASYNC_COPY_FLAG)), 0U);
    EXPECT_NE((getFlags & static_cast<uint32_t>(COPY_EXTEND_FLAG)), 0U);

    // Switch back to SDMA.
    MmcCopyEngine::Instance().Configure("device_sdma", "sdma");
    mmc_test_reset_last_smem_copy_flags();
    ASSERT_EQ(bmProxy->Put(&buf, dst, payload.size()), MMC_OK);
    const uint32_t putFlags2 = mmc_test_get_last_smem_copy_flags();
    EXPECT_NE((putFlags2 & static_cast<uint32_t>(ASYNC_COPY_FLAG)), 0U);
    EXPECT_EQ((putFlags2 & static_cast<uint32_t>(COPY_EXTEND_FLAG)), 0U);

    bmProxy->DestroyBm();
}

TEST(TestCopyEngine, BatchCopyFlags)
{
    MmcBmProxyPtr bmProxy = MmcBmProxyFactory::GetInstance("copy_engine_batch_proxy");
    ASSERT_NE(bmProxy.Get(), nullptr);

    mmc_bm_init_config_t initConfig{};
    initConfig.logLevel = INFO_LEVEL;
    initConfig.ipPort = "tcp://127.0.0.1:12355";
    initConfig.worldSize = 1;
    initConfig.deviceId = 0;
    initConfig.hcomUrl = "tcp://127.0.0.1:12356";
    initConfig.flags = 0;

    mmc_bm_create_config_t createConfig{};
    createConfig.id = 2;
    createConfig.memberSize = 1;
    createConfig.dataOpType = "device_sdma";
    createConfig.localDRAMSize = 1024 * 1024;
    createConfig.localHBMSize = 0;
    createConfig.flags = 0;

    ASSERT_EQ(bmProxy->InitBm(initConfig, createConfig), MMC_OK);

    MmcCopyEngine::Instance().Configure("device_sdma", "mte");

    std::vector<uint8_t> payload(128, 1);
    void *src = payload.data();
    void *dst = reinterpret_cast<void *>(bmProxy->GetGva(MEDIA_DRAM));
    ASSERT_NE(dst, nullptr);

    std::vector<void *> sources{src};
    std::vector<void *> destinations{dst};
    std::vector<uint64_t> sizes{static_cast<uint64_t>(payload.size())};

    mmc_test_reset_last_smem_copy_flags();
    ASSERT_EQ(bmProxy->BatchDataPut(sources, destinations, sizes, MEDIA_DRAM), MMC_OK);
    const uint32_t batchFlags = mmc_test_get_last_smem_copy_flags();
    EXPECT_NE((batchFlags & static_cast<uint32_t>(COPY_EXTEND_FLAG)), 0U);

    bmProxy->DestroyBm();
}

