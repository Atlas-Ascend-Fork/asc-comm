/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <gtest/gtest.h>

#include <vector>

#include "ccu/ccu_host_launch.h"
#include "stub/ccu_launch_stub.h"

// 本测试覆盖已标记 deprecated 的预留/兼容入口，按预期触发 -Wdeprecated-declarations，此处屏蔽。
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"

namespace {
constexpr const char* DUMMY_KERNEL_NAME = "DummyKernel";
uint32_t g_dummyKernelCallCount = 0;
const void* g_dummyKernelObservedArg = nullptr;
HcommCcuInstanceEntity g_defaultCcuInstance{};

// 填实体 ABI 头（与 hcomm HcommCcuInstanceEntityInit 一致），实体路径头校验依赖
void InitCcuInstanceEntity(HcommCcuInstanceEntity& entity)
{
    entity.header.version = HCOMM_CCU_INSTANCE_ENTITY_ABI_VERSION;
    entity.header.magicWord = HCOMM_CCU_INSTANCE_ENTITY_MAGIC_WORD;
    entity.header.size = sizeof(HcommCcuInstanceEntity);
    entity.header.reserved = 0;
}

void DummyKernel(void* arg)
{
    ++g_dummyKernelCallCount;
    g_dummyKernelObservedArg = arg;
}

asccomm_launch_kernel_cfg MakeLaunchCfg()
{
    asccomm_launch_kernel_cfg cfg{};
    cfg.ccu_schd = {1, 0, 0x01, 0};
    InitCcuInstanceEntity(g_defaultCcuInstance);
    g_defaultCcuInstance.ccuInsKey = 0x01U;
    cfg.ccu_ins = reinterpret_cast<CcuInsHandle>(&g_defaultCcuInstance);
    cfg.stream = reinterpret_cast<aclrtStream>(0x22);
    cfg.attrs = nullptr;
    return cfg;
}
} // namespace

class TestCcuHostLaunch : public testing::Test {
protected:
    void SetUp() override
    {
        ResetCcuLaunchStub();
        SetCcuLaunchStubTaskArgsNum(3U);
        g_dummyKernelCallCount = 0;
        g_dummyKernelObservedArg = nullptr;
    }
};

TEST_F(TestCcuHostLaunch, NullArgumentsReturnPtr)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};

    EXPECT_EQ(asccomm_ccu_host_kernel_launch(nullptr, DUMMY_KERNEL_NAME, &cfg, args), ccu_result::CCU_E_PTR);
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, nullptr, args),
        ccu_result::CCU_E_PTR);
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, nullptr),
        ccu_result::CCU_E_PTR);
}

TEST_F(TestCcuHostLaunch, UnsupportedDieMaskReturnsPara)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};

    cfg.ccu_schd.phy_die_mask = 0;
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_PARA);

    cfg.ccu_schd.phy_die_mask = 0x03;
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_PARA);
}

TEST_F(TestCcuHostLaunch, UnsupportedNumBlocksReturnsPara)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};

    cfg.ccu_schd.num_blocks = 0;
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_PARA);

    cfg.ccu_schd.num_blocks = 2;
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_PARA);
}

TEST_F(TestCcuHostLaunch, NullInstanceWithBinaryCacheTagSkipsDataplane)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};
    cfg.ccu_schd.binary_cache_tag = 0x5701U;
    cfg.ccu_ins = 0; // 非法实体地址，由实体头校验拒绝

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_PARA);
    EXPECT_EQ(GetCcuLaunchStubObservations().calls.registerKernel, 0U);
}

TEST_F(TestCcuHostLaunch, LaunchHashTagReturnsStableNonZeroValue)
{
    const uint64_t tag = asccomm_ccu_get_launch_hash_tag("CcuAllGatherMesh1DMem2MemKernel");

    EXPECT_EQ(asccomm_ccu_get_launch_hash_tag(nullptr), 0U);
    EXPECT_NE(tag, 0U);
    EXPECT_EQ(tag, asccomm_ccu_get_launch_hash_tag("CcuAllGatherMesh1DMem2MemKernel"));
    EXPECT_NE(tag, asccomm_ccu_get_launch_hash_tag("CcuAllGatherMesh1DMem2MemKernel_rank_1"));
}

TEST_F(TestCcuHostLaunch, LaunchSuccessForwardsRegisterAndLaunchParameters)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    cfg.ccu_schd.binary_cache_tag = 0x5101U;
    uint64_t args[] = {1, 2, 3};

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_SUCCESS);

    const CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerStart, 1U);
    EXPECT_EQ(observed.calls.registerKernel, 1U);
    EXPECT_EQ(observed.calls.registerEnd, 1U);
    EXPECT_EQ(observed.calls.getTaskArgsNum, 1U);
    EXPECT_EQ(observed.calls.kernelLaunch, 1U);
    EXPECT_EQ(observed.lastInsHandle, cfg.ccu_ins);
    EXPECT_EQ(observed.lastDieId, 0U);
    EXPECT_EQ(observed.lastKernelName, DUMMY_KERNEL_NAME);
    EXPECT_NE(observed.lastKernelHandle, 0U);
    EXPECT_EQ(observed.lastTaskArgsNum, 3U);
    EXPECT_EQ(observed.lastStream, cfg.stream);
    EXPECT_EQ(observed.lastTaskArgs, args);
    EXPECT_EQ(observed.lastLaunchArgNum, 3U);
    EXPECT_EQ(g_dummyKernelCallCount, 1U);
    EXPECT_EQ(g_dummyKernelObservedArg, args);
}

TEST_F(TestCcuHostLaunch, NullKernelNameIsForwardedToRegister)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), nullptr, &cfg, args),
        ccu_result::CCU_SUCCESS);

    const CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.lastKernelName, nullptr);
    EXPECT_EQ(observed.calls.kernelLaunch, 1U);
}

TEST_F(TestCcuHostLaunch, RegisterFailureClosesRegisterRound)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};
    SetCcuLaunchStubResults(
        ccu_result::CCU_SUCCESS, ccu_result::CCU_E_INTERNAL, ccu_result::CCU_SUCCESS, ccu_result::CCU_SUCCESS,
        ccu_result::CCU_SUCCESS);

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_INTERNAL);

    const CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerStart, 1U);
    EXPECT_EQ(observed.calls.registerKernel, 1U);
    EXPECT_EQ(observed.calls.registerEnd, 1U);
    EXPECT_EQ(observed.calls.getTaskArgsNum, 0U);
    EXPECT_EQ(observed.calls.kernelLaunch, 0U);
}

TEST_F(TestCcuHostLaunch, LaunchFailureIsPropagatedAndCachedHandleIsReused)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    cfg.ccu_schd.binary_cache_tag = 0x5301U;
    uint64_t args[] = {1, 2, 3};
    SetCcuLaunchStubResults(
        ccu_result::CCU_SUCCESS, ccu_result::CCU_SUCCESS, ccu_result::CCU_SUCCESS, ccu_result::CCU_SUCCESS,
        ccu_result::CCU_E_INTERNAL);

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_INTERNAL);

    SetCcuLaunchStubResults(
        ccu_result::CCU_SUCCESS, ccu_result::CCU_SUCCESS, ccu_result::CCU_SUCCESS, ccu_result::CCU_SUCCESS,
        ccu_result::CCU_SUCCESS);
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_SUCCESS);

    const CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerStart, 1U);
    EXPECT_EQ(observed.calls.registerKernel, 1U);
    EXPECT_EQ(observed.calls.registerEnd, 1U);
    EXPECT_EQ(observed.calls.getTaskArgsNum, 2U);
    EXPECT_EQ(observed.calls.kernelLaunch, 2U);
}

TEST_F(TestCcuHostLaunch, SameCacheTagRegistersOnceAndLaunchesEachTime)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    cfg.ccu_schd.binary_cache_tag = 0x5401U;
    uint64_t args[] = {1, 2, 3};

    for (uint32_t idx = 0; idx < 2; idx++) {
        EXPECT_EQ(
            asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
            ccu_result::CCU_SUCCESS);
    }

    const CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerStart, 1U);
    EXPECT_EQ(observed.calls.registerKernel, 1U);
    EXPECT_EQ(observed.calls.registerEnd, 1U);
    EXPECT_EQ(observed.calls.getTaskArgsNum, 2U);
    EXPECT_EQ(observed.calls.kernelLaunch, 2U);
}

TEST_F(TestCcuHostLaunch, ZeroCacheTagRegistersEachLaunch)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    cfg.ccu_schd.binary_cache_tag = 0U;
    uint64_t args[] = {1, 2, 3};

    for (uint32_t idx = 0; idx < 2; idx++) {
        EXPECT_EQ(
            asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
            ccu_result::CCU_SUCCESS);
    }

    const CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerStart, 2U);
    EXPECT_EQ(observed.calls.registerKernel, 2U);
    EXPECT_EQ(observed.calls.registerEnd, 2U);
    EXPECT_EQ(observed.calls.getTaskArgsNum, 2U);
    EXPECT_EQ(observed.calls.kernelLaunch, 2U);
}

TEST_F(TestCcuHostLaunch, DifferentCacheTagsRegisterIndependently)
{
    uint64_t args[] = {1, 2, 3};
    for (uint64_t cacheTag = 0x5501U; cacheTag <= 0x5502U; cacheTag++) {
        asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
        cfg.ccu_schd.binary_cache_tag = cacheTag;
        EXPECT_EQ(
            asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
            ccu_result::CCU_SUCCESS);
    }

    const CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerStart, 2U);
    EXPECT_EQ(observed.calls.registerKernel, 2U);
    EXPECT_EQ(observed.calls.registerEnd, 2U);
    EXPECT_EQ(observed.calls.getTaskArgsNum, 2U);
    EXPECT_EQ(observed.calls.kernelLaunch, 2U);
}

TEST_F(TestCcuHostLaunch, BinaryCacheTagIsScopedToCcuInstanceAndDie)
{
    asccomm_launch_kernel_cfg firstCfg = MakeLaunchCfg();
    asccomm_launch_kernel_cfg secondCfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};
    constexpr uint64_t SHARED_BINARY_TAG = 0x5701U;
    HcommCcuInstanceEntity firstInstance{};
    HcommCcuInstanceEntity secondInstance{};
    InitCcuInstanceEntity(firstInstance);
    InitCcuInstanceEntity(secondInstance);
    firstCfg.ccu_schd.binary_cache_tag = SHARED_BINARY_TAG;
    secondCfg.ccu_schd.binary_cache_tag = SHARED_BINARY_TAG;
    firstInstance.ccuInsKey = 0x11U;
    firstCfg.ccu_ins = reinterpret_cast<CcuInsHandle>(&firstInstance);
    secondInstance.ccuInsKey = 0x22U;
    secondCfg.ccu_ins = reinterpret_cast<CcuInsHandle>(&secondInstance);

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &firstCfg, args),
        ccu_result::CCU_SUCCESS);
    EXPECT_EQ(GetCcuLaunchStubObservations().calls.registerKernel, 1U);

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &firstCfg, args),
        ccu_result::CCU_SUCCESS);
    EXPECT_EQ(GetCcuLaunchStubObservations().calls.registerKernel, 1U);

    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &secondCfg, args),
        ccu_result::CCU_SUCCESS);
    CcuLaunchStubObservations observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerKernel, 2U);
    EXPECT_EQ(observed.lastInsHandle, secondCfg.ccu_ins);
    EXPECT_EQ(observed.lastDieId, 0U);

    asccomm_launch_kernel_cfg thirdCfg = firstCfg;
    thirdCfg.ccu_schd.phy_die_mask = 0x02U;
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &thirdCfg, args),
        ccu_result::CCU_SUCCESS);
    observed = GetCcuLaunchStubObservations();
    EXPECT_EQ(observed.calls.registerKernel, 3U);
    EXPECT_EQ(observed.lastInsHandle, thirdCfg.ccu_ins);
    EXPECT_EQ(observed.lastDieId, 1U);
}

TEST_F(TestCcuHostLaunch, InvalidInstanceEntityHeaderReturnsPara)
{
    asccomm_launch_kernel_cfg cfg = MakeLaunchCfg();
    uint64_t args[] = {1, 2, 3};

    // 坏 magicWord：不应触碰数据面注册接口
    g_defaultCcuInstance.header.magicWord = 0xDEADBEEFU;
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_PARA);
    EXPECT_EQ(GetCcuLaunchStubObservations().calls.registerKernel, 0U);

    // 坏 size
    g_defaultCcuInstance.header.magicWord = HCOMM_CCU_INSTANCE_ENTITY_MAGIC_WORD;
    g_defaultCcuInstance.header.size = 0U;
    EXPECT_EQ(
        asccomm_ccu_host_kernel_launch(reinterpret_cast<const void*>(DummyKernel), DUMMY_KERNEL_NAME, &cfg, args),
        ccu_result::CCU_E_PARA);
    EXPECT_EQ(GetCcuLaunchStubObservations().calls.registerKernel, 0U);
}

int main(int argc, char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
