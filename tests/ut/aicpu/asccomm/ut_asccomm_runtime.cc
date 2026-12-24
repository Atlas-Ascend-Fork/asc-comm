/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// 真实 asccomm_runtime 用例：本文件直接包含（链入）真实 asccomm_runtime.cc，
// 驱动符号（drvGetLocalDevIDByHostDevID/halSqCqQuery/halSqCqConfig）、日志门控与
// GetSqeId 在本文件落地；覆盖 SharedTail 权威性与 suspend 读点（doc §7.2）两类行为。
#include "securec.h"
#include "gtest/gtest.h"

#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "asccomm_runtime.cc"

namespace {
std::string g_capturedLog;
thread_local uint32_t g_levelChecks = 0;
thread_local int32_t g_checkedModule = -1;
thread_local int32_t g_checkedLevel = -1;
uint32_t g_queryHead = 12U;
uint32_t g_queryTail = 12U;
// 查询钩子：每轮 halSqCqQuery 后回调，供用例控制 head 值与中途置挂起位
uint32_t (*g_utQueryHook)(halSqCqQueryInfo& info) = nullptr;
} // namespace

extern "C" int32_t CheckLogLevel(int32_t moduleId, int32_t level)
{
    ++g_levelChecks;
    g_checkedModule = moduleId;
    g_checkedLevel = level;
    return moduleId == ASCCOMM_LOG_MODULE_ID && level >= DLOG_WARN ? 1 : 0;
}

void DlogRecord(int32_t, int32_t, const char* fmt, ...)
{
    char buffer[1024] = {};
    va_list args;
    va_start(args, fmt);
    (void)vsnprintf_s(buffer, sizeof(buffer), sizeof(buffer) - 1, fmt, args);
    va_end(args);
    g_capturedLog += buffer;
}

drvError_t halSqCqQuery(uint32_t, struct halSqCqQueryInfo* info)
{
    info->value[0] = (info->prop == DRV_SQCQ_PROP_SQ_DEPTH) ?
                         128U :
                         (info->prop == DRV_SQCQ_PROP_SQ_TAIL ? g_queryTail : g_queryHead);
    info->value[1] = 0;
    if (g_utQueryHook != nullptr) {
        info->value[0] = g_utQueryHook(*info);
    }
    return DRV_ERROR_NONE;
}

drvError_t halSqCqConfig(uint32_t, struct halSqCqConfigInfo*) { return DRV_ERROR_NONE; }

drvError_t drvGetLocalDevIDByHostDevID(uint32_t, uint32_t* localDevId)
{
    *localDevId = 0U;
    return DRV_ERROR_NONE;
}

namespace aicpu {
// runtime 以 weak 声明引用；UT 内定义，分配连续 taskId
void GetSqeId(uint32_t batchNum, uint32_t& taskId, uint32_t& taskIdEnd)
{
    static uint32_t nextTaskId = 0x1000;
    taskId = nextTaskId;
    taskIdEnd = taskId + batchNum;
    nextTaskId = taskIdEnd;
}
} // namespace aicpu

namespace {
class AsccommRuntimeTest : public testing::Test {
protected:
    void SetUp() override
    {
        g_capturedLog.clear();
        g_queryHead = g_queryTail = 12U;
        g_utQueryHook = nullptr;
        asccomm_clear_registered_threads();
        asccomm_set_sq_full_timeout(6U);
    }
};
} // namespace

TEST_F(AsccommRuntimeTest, LogFilteringUsesAsccommModuleAndPreservesRunLogs)
{
    g_levelChecks = 0;
    ASCCOMM_INFO("filtered info");
    EXPECT_TRUE(g_capturedLog.empty());
    EXPECT_EQ(g_levelChecks, 1U);
    ASCCOMM_WARNING("visible warn");
    EXPECT_NE(g_capturedLog.find("visible warn"), std::string::npos);
    EXPECT_EQ(g_levelChecks, 2U);
    EXPECT_EQ(g_checkedModule, ASCCOMM_LOG_MODULE_ID);
    EXPECT_EQ(g_checkedLevel, DLOG_WARN);
    EXPECT_FALSE(AsccommCheckLogLevel(DLOG_WARN, ASCCOMM_LOG_MODULE_ID + 1));
    ASCCOMM_ERROR("visible error");
    EXPECT_NE(g_capturedLog.find("visible error"), std::string::npos);
    EXPECT_EQ(g_levelChecks, 4U);
    EXPECT_TRUE(AsccommCheckLogLevel(DLOG_INFO, ASCCOMM_LOG_MODULE_ID | RUN_LOG_MASK));
    EXPECT_EQ(g_levelChecks, 4U);
}

TEST_F(AsccommRuntimeTest, SharedTailIsAuthoritativeBeforeSubmission)
{
    ThreadEntity thread{};
    HcommRtsqContext live{};
    live.sqDepth = 128;
    live.sqTail = 10;
    live.sqHead = 0;
    live.pendingSqeCnt = 1;
    auto work = live;
    work.sqTail = 3; // binary stack snapshot predates another writer
    g_queryTail = 2; // stale hardware must not replace a valid entity tail
    g_queryHead = 0;
    bool ready = false;
    EXPECT_EQ(prepare_shared_rtsq(0, thread, work, live, false, ready), ASCCOMM_SUCCESS);
    EXPECT_TRUE(ready);
    EXPECT_EQ(work.sqTail, 10U);
    EXPECT_EQ(live.sqTail, 10U);
}

namespace {
struct UtRtsqThread; // 定义见下方测试命名空间
// 中途置位用例的当前线程实体（钩子是函数指针，经全局变量传上下文）
thread_local UtRtsqThread* g_currentMidWaitThread = nullptr;
} // namespace

namespace {

// 每用例独立的 ThreadEntity + RTSQ 上下文（含真实 SQE 缓冲）
struct UtRtsqThread {
    alignas(16) uint8_t localSqBuffer[HCOMM_RESOURCE_RTSQ_SQE_SIZE * HCOMM_RESOURCE_RTSQ_BATCH_SIZE] = {};
    uint8_t sqRing[HCOMM_RESOURCE_RTSQ_SQE_SIZE * 128U] = {}; // sqDepth=128 的硬件环镜像
    HcommThreadSqContext sq{};
    HcommThreadEntity thread{};

    UtRtsqThread()
    {
        thread.abiHeader = {HCOMM_THREAD_ENTITY_VERSION, HCOMM_THREAD_ENTITY_MAGIC_WORD, sizeof(HcommThreadEntity), 0};
        thread.sqContextAddr = &sq;
        auto& r = sq.contextInfo.rtsqContext;
        r.sqId = 1;
        r.streamId = 1;
        r.sqDepth = 128U;
        r.sqHead = 0;
        r.sqTail = 0;
        r.sqBaseAddr = reinterpret_cast<uint64_t>(sqRing);
        r.localSqAddr = reinterpret_cast<uint64_t>(localSqBuffer);
        r.localSqDepth = HCOMM_RESOURCE_RTSQ_BATCH_SIZE;
    }
};

class AsccommRuntimeSuspendTest : public testing::Test {
protected:
    void SetUp() override
    {
        asccomm_set_sq_full_timeout(1U); // 有界等待，防用例缺陷死循环
        asccomm_clear_registered_threads(nullptr);
        g_queryHead = g_queryTail = 12U;
        g_utQueryHook = nullptr;
    }
    void TearDown() override
    {
        asccomm_clear_registered_threads(nullptr);
        g_utQueryHook = nullptr;
        g_currentMidWaitThread = nullptr;
    }

    UtRtsqThread ut_;
};

// 挂起检查唯一保留在提交入口：旧代 pending 批次丢弃，返回 ASCCOMM_E_SUSPENDING。
TEST_F(AsccommRuntimeSuspendTest, LaunchEntryDiscardsPendingWhenSuspended)
{
    ut_.thread.status = HCOMM_THREAD_STATUS_SUSPENDING;
    ut_.sq.contextInfo.rtsqContext.pendingSqeCnt = 5U;
    EXPECT_EQ(asccomm_rtsq_launch(ut_.thread), ASCCOMM_E_SUSPENDING);
    EXPECT_EQ(ut_.sq.contextInfo.rtsqContext.pendingSqeCnt, 0U);
}

// 正常路径：状态为 READY 时行为不变——notify_wait 正常攒批（默认 automatic 模式随即发射），
// launch 正常提交
TEST_F(AsccommRuntimeSuspendTest, NormalPathUnchangedWhenFlagClear)
{
    EXPECT_EQ(asccomm_rtsq_notify_wait(ut_.thread, 7U, 0U), ASCCOMM_SUCCESS);
    // automatic launch 默认开启：SQE 立即发射，pending 清零、tail 前移
    EXPECT_EQ(ut_.sq.contextInfo.rtsqContext.pendingSqeCnt, 0U);
    EXPECT_EQ(ut_.sq.contextInfo.rtsqContext.sqTail, 1U);
}

// 正常路径：addr_notify_wait（合法 49-bit 地址、位为 0）行为不变
TEST_F(AsccommRuntimeSuspendTest, AddrNotifyWaitNormalPathUnchanged)
{
    EXPECT_EQ(asccomm_rtsq_addr_notify_wait(ut_.thread, 0x1000ULL, 0x2000ULL, 1U), ASCCOMM_SUCCESS);
    // addr 型立即发射：攒批清零
    EXPECT_EQ(ut_.sq.contextInfo.rtsqContext.pendingSqeCnt, 0U);
}

} // namespace
