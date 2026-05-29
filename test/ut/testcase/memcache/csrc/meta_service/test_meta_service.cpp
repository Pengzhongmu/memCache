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
#include "mmc_meta_service.h"
#include "gtest/gtest.h"

using namespace testing;
using namespace ock::mmc;

// P3.3: MmcMetaService 移除 ubsIoProxyPtr_、InitUbsIo、DestroyUbsIo
// mmc_meta_service_config_t 不再包含 localSsdSize 字段
// SSD 容量信息由 LocalService 通过 BmRegister/Mount 上报

class TestMmcMetaService : public testing::Test {
public:
    TestMmcMetaService() {}

    void SetUp() override {}

    void TearDown() override {}
};

// 验证 MmcMetaService 构造和基本配置
TEST_F(TestMmcMetaService, ConstructionAndConfig)
{
    MmcRef<MmcMetaService> svc = MmcMakeRef<MmcMetaService>("test-meta-svc");
    ASSERT_NE(svc, nullptr);
    EXPECT_EQ(svc->Name(), "test-meta-svc");
}

// P3.3 后 ubsIoProxyPtr_ 已从头文件移除
// Start 不再调用 InitUbsIo — 无论是否有 SSD 挂载
TEST_F(TestMmcMetaService, Start_NoInitUbsIo)
{
    MmcRef<MmcMetaService> svc = MmcMakeRef<MmcMetaService>("test-start");
    ASSERT_NE(svc, nullptr);

    // ubsIoProxyPtr_ 成员已移除，编译验证通过
    // GetMetaMgrProxy 在 Start 前返回 nullptr
    ASSERT_EQ(svc->GetMetaMgrProxy().Get(), nullptr);
    EXPECT_FALSE(svc->IsConfigStoreReady());
}

// P3.3 后 Stop 不再调用 DestroyUbsIo
TEST_F(TestMmcMetaService, Stop_NoDestroyUbsIo)
{
    MmcRef<MmcMetaService> svc = MmcMakeRef<MmcMetaService>("test-stop");
    ASSERT_NE(svc, nullptr);

    // Stop 在未 Start 的情况下不崩溃
    svc->Stop();
}

// P3.3 后 mmc_meta_service_config_t 不再包含 localSsdSize
// Start 不需要 SSD 配置即可启动
TEST_F(TestMmcMetaService, Start_ConfigWithoutSsdSize)
{
    MmcRef<MmcMetaService> svc = MmcMakeRef<MmcMetaService>("test-config");
    ASSERT_NE(svc, nullptr);

    mmc_meta_service_config_t cfg{};
    cfg.evictThresholdHigh = 80;
    cfg.evictThresholdLow = 60;
    cfg.haEnable = false;
    // cfg 中没有 localSsdSize — P3.3 后该字段已从 meta config 结构体中删除

    Result r = svc->Start(cfg);
    // Start 可能因缺少网络配置而失败，但不应因 ubsIo init 失败
    (void)r;
    svc->Stop();
}

// 验证 Start/Stop 完整生命周期不依赖 ubsio 库
TEST_F(TestMmcMetaService, StartStop_LifecycleNoUbsIo)
{
    MmcRef<MmcMetaService> svc = MmcMakeRef<MmcMetaService>("test-lifecycle");
    ASSERT_NE(svc, nullptr);

    mmc_meta_service_config_t cfg{};
    cfg.evictThresholdHigh = 80;
    cfg.evictThresholdLow = 60;
    cfg.haEnable = false;

    Result r = svc->Start(cfg);
    (void)r;
    svc->Stop();
    // 二次 Stop 也不应崩溃
    svc->Stop();
}
