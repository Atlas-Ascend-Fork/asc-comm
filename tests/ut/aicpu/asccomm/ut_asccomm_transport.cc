/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// transport 层单测自备 asccomm_rtsq_ub_db_send 桩（本 fixture 不建 UB 完成账本），
// 而同一可执行文件又链接了 asccomm_runtime.cc 中的真实实现；把本 TU 内的符号改名，
// 使桩与真实实现各自独立，避免重复定义导致链接失败。
#define asccomm_rtsq_ub_db_send asccomm_rtsq_ub_db_send_ut_stub

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <vector>

#include "gtest/gtest.h"

// 驱动类型先于实现 include（桩签名依赖；halSqCqQueryInfo/drvError_t 来源）
#include "ascend_hal.h"
#include "asccomm_runtime.h"
#include "asccomm_shared_tail.h"

// 方案A：跨仓回调契约不再落 asc-comm pkg_inc；测试与实现各自本地声明同一 C ABI。
// 第一参数是共享 HcommThreadEntity 地址（即 asc-comm ThreadHandle），用于选账本。
using HcommThreadPollCompletionCallback = void (*)(uint64_t threadHandle, uint32_t curHead);

// 仅暴露 UB 连接内部实现以断言 PI/detour，其余头保持标准包含。
#define private public
#include "ub_conn_lite.h"
#undef private

// ===== 接管测试基座（先于实现 include 定义桩，链接期命中桩）=====
// 假 hcomm 全局回调符号状态 + halSqCqQuery 注入序列（覆盖 rtsq_poll_takeover.cc 的 dlsym/查询链）。
namespace {
constexpr uint32_t kTakeoverSqDepth = 8;
constexpr uint32_t kTakeoverSqeSize = 64;
thread_local int32_t g_stubRegisterResult = 0;
thread_local uint32_t g_stubRegisterCalls = 0;
thread_local uint32_t g_stubUnregisterCalls = 0;
thread_local HcommThreadPollCompletionCallback g_stubCapturedCallback = nullptr;
thread_local std::unordered_map<uint64_t, HcommThreadPollCompletionCallback> g_stubCallbacks;
thread_local std::vector<uint64_t> g_stubRegisterHandles;
thread_local std::vector<uint64_t> g_stubUnregisterHandles;
thread_local std::unordered_map<uint64_t, uint32_t> g_stubUnregisterCountByHandle;
// 可选：指定句柄的注销失败次数（不摘除回调）
thread_local std::unordered_map<uint64_t, uint32_t> g_stubUnregisterFailures;
thread_local uint32_t g_injectedDepth = kTakeoverSqDepth;
thread_local uint64_t g_injectedBase = 0;
thread_local std::vector<uint32_t> g_injectedHeads;
thread_local std::vector<uint32_t> g_injectedTails;
thread_local std::atomic<uint32_t> g_injectedSharedHead{0};
thread_local bool g_useSharedHead = false;
thread_local size_t g_headQueryCount = 0;
thread_local uint64_t g_notifyOnSecondHeadQuery = 0;
thread_local size_t g_tailQueryCount = 0;
// 可选：head 查询前 N 次注入失败（场景3a 查询失败；ensure 门禁与 poll 共用）
thread_local uint32_t g_injectedHeadFailures = 0;
} // namespace

int32_t StubRegisterThreadPollCallback(uint64_t threadHandle, HcommThreadPollCompletionCallback callback)
{
    ++g_stubRegisterCalls;
    if (g_stubRegisterResult != 0) {
        return g_stubRegisterResult;
    }
    g_stubCapturedCallback = callback;
    g_stubCallbacks[threadHandle] = callback;
    g_stubRegisterHandles.push_back(threadHandle);
    return 0;
}

int32_t StubUnregisterThreadPollCallback(uint64_t threadHandle)
{
    ++g_stubUnregisterCalls;
    ++g_stubUnregisterCountByHandle[threadHandle];
    g_stubUnregisterHandles.push_back(threadHandle);
    auto failure = g_stubUnregisterFailures.find(threadHandle);
    if (failure != g_stubUnregisterFailures.end() && failure->second > 0) {
        --failure->second;
        return -1;
    }
    g_stubCallbacks.erase(threadHandle);
    return 0;
}

extern "C" drvError_t halSqCqConfig(uint32_t, struct halSqCqConfigInfo*) { return DRV_ERROR_NONE; }

drvError_t halSqCqQuery(uint32_t, struct halSqCqQueryInfo* info)
{
    if (info->prop == DRV_SQCQ_PROP_SQ_DEPTH) {
        info->value[0] = g_injectedDepth;
        return DRV_ERROR_NONE;
    }
    if (info->prop == DRV_SQCQ_PROP_SQ_BASE) {
        info->value[0] = static_cast<uint32_t>(g_injectedBase & 0xFFFFFFFFU);
        info->value[1] = static_cast<uint32_t>(g_injectedBase >> 32U);
        return DRV_ERROR_NONE;
    }
    if (info->prop == DRV_SQCQ_PROP_SQ_HEAD && g_injectedHeadFailures > 0) {
        --g_injectedHeadFailures;
        return DRV_ERROR_INNER_ERR;
    }
    // HEAD/TAIL 按属性分别注入序列（停稳门禁同时查询两者）。
    if (info->prop == DRV_SQCQ_PROP_SQ_TAIL) {
        if (g_injectedTails.empty()) {
            info->value[0] = 0;
            return DRV_ERROR_NONE;
        }
        const size_t idx = g_tailQueryCount++;
        info->value[0] = (idx < g_injectedTails.size()) ? g_injectedTails[idx] : g_injectedTails.back();
        return DRV_ERROR_NONE;
    }
    if (g_injectedHeads.empty()) {
        info->value[0] = g_useSharedHead ? g_injectedSharedHead.load(std::memory_order_acquire) : 0U;
        return DRV_ERROR_NONE;
    }
    if (g_useSharedHead) {
        info->value[0] = g_injectedSharedHead.load(std::memory_order_acquire);
        return DRV_ERROR_NONE;
    }
    const size_t idx = g_headQueryCount++;
    info->value[0] = (idx < g_injectedHeads.size()) ? g_injectedHeads[idx] : g_injectedHeads.back();
    if (idx == 1 && g_notifyOnSecondHeadQuery != 0) {
        g_stubCapturedCallback(g_notifyOnSecondHeadQuery, info->value[0]);
    }
    return DRV_ERROR_NONE;
}

drvError_t drvGetLocalDevIDByHostDevID(uint32_t, uint32_t* localDevId)
{
    *localDevId = 0U;
    return DRV_ERROR_NONE;
}

// rtsq_poll_takeover.cc 在等 RTSQ 空间时会调度待发批次（等价 hcomm
// PlfHandleDispatchAllStreams）；这里没有链接 asccomm_launch.cc。

// 接管实现（直接 include 获得匿名命名空间 thread_local 缓存访问；同 asccomm_runtime.cc UT 先例）
#include "rtsq_poll_takeover.cc"

// 直接包含实现文件以覆盖内部链接的接缝函数。
// 生产实现保持不变：TransportWorkspace 引用匿名命名空间中的 UbFlow，GCC 会报
// -Wsubobject-linkage；UT 编译经由 intf_llt_pub_basic 继承 -Werror，仅在包含生产实现时豁免
// 该诊断，避免为测试构建改生产代码。
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wsubobject-linkage"
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsubobject-linkage"
#endif
#include "asccomm_transport.cc"
#if defined(__clang__)
#pragma clang diagnostic pop
#else
#pragma GCC diagnostic pop
#endif

extern "C" int32_t CheckLogLevel(int32_t, int32_t) { return 0; }

namespace aicpu {
void GetSqeId(uint32_t batchNum, uint32_t& taskId, uint32_t& taskIdEnd)
{
    taskId = 1000U;
    taskIdEnd = taskId + batchNum;
}
} // namespace aicpu

void DlogRecord(int32_t, int32_t, const char*, ...) {}

asccomm_result asccomm_rtsq_ub_db_send(ThreadEntity&, const Asc::UbJettyLiteId&, uint16_t, AsccommUbCompletionTag)
{
    return ASCCOMM_SUCCESS;
}

namespace {
class AsccommTransportTest : public testing::Test {
protected:
    void SetUp() override
    {
        g_callbackSymbolState = Asc::RtsqPollSymbolState::MISSING;
        g_registerCallback = nullptr;
        g_unregisterCallback = nullptr;
        asccomm_rtsq_takeover_reset_for_test();
        thread_.sqContextAddr = &rtsq_;
        rtsq_.type = HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ;
        rtsq_.contextInfo.rtsqContext.sqDepth = kSqDepth;
        rtsq_.contextInfo.rtsqContext.localSqAddr = reinterpret_cast<uint64_t>(sqMemory_.data());
        channel_.protocol = COMM_PROTOCOL_UBC_CTP;
        channel_.sqNum = 1;
        channel_.sqContextAddr = &sq_;
        channel_.localBufferNum = 1;
        channel_.localBufferAddr = &localBuffer_;
        channel_.remoteBufferNum = 3;
        channel_.remoteBufferAddr = remoteBuffers_.data();
        channel_.localNotifyNum = 1;
        channel_.localNotifyAddr = &localNotify_;
        channel_.remoteNotifyNum = 1;
        channel_.remoteNotifyAddr = &remoteNotify_;

        sq_.type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sq_.contextInfo.ubJfs;
        jfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
        jfs.sqDepth = kSqDepth;
        jfs.maxReadSize = kSliceSize;
        jfs.maxWriteSize = kSliceSize;

        localBuffer_.type = HCOMM_REGED_BUFFER_RMA;
        localBuffer_.bufferInfo.rma.addr = kLocalAddr;
        localBuffer_.bufferInfo.rma.size = kSliceSize;
        localBuffer_.bufferInfo.rma.protectionInfo.type = HCOMM_PROTECTION_TYPE_URMA;

        remoteBuffers_[0].type = HCOMM_REGED_BUFFER_RMA;
        remoteBuffers_[0].bufferInfo.rma.addr = kRemoteAddr;
        remoteBuffers_[0].bufferInfo.rma.size = kSliceSize;
        remoteBuffers_[0].bufferInfo.rma.protectionInfo.type = HCOMM_PROTECTION_TYPE_URMA;
        remoteBuffers_[1] = remoteBuffers_[0];

        remoteBuffers_[2].type = HCOMM_REGED_BUFFER_RMA;
        remoteBuffers_[2].bufferInfo.rma.protectionInfo.type = HCOMM_PROTECTION_TYPE_URMA;

        localNotify_.type = HCOMM_REGED_NOTIFY_RMA_RT;
        localNotify_.notifyInfo.rmaRt.addr = kNotifyAddr;
        localNotify_.notifyInfo.rmaRt.size = NOTIFY_SIZE;
        localNotify_.notifyInfo.rmaRt.notifyId = 1;
        localNotify_.notifyInfo.rmaRt.protectionInfo.type = HCOMM_PROTECTION_TYPE_URMA;

        remoteNotify_.type = HCOMM_REGED_NOTIFY_RMA_RT;
        remoteNotify_.notifyInfo.rmaRt.addr = kNotifyAddr;
        remoteNotify_.notifyInfo.rmaRt.size = NOTIFY_SIZE;
        remoteNotify_.notifyInfo.rmaRt.notifyId = 1;
        remoteNotify_.notifyInfo.rmaRt.protectionInfo.type = HCOMM_PROTECTION_TYPE_URMA;
    }

    static constexpr uint32_t kSqDepth = 4;
    static constexpr uint32_t kSliceSize = 64;
    static constexpr uint64_t kLocalAddr = 0x100000;
    static constexpr uint64_t kRemoteAddr = 0x200000;
    static constexpr uint64_t kNotifyAddr = 0x300000;

    std::array<uint8_t, kSqDepth * kSliceSize> sqMemory_{};
    HcommThreadEntity thread_{};
    HcommThreadSqContext rtsq_{};
    ChannelEntity channel_{};
    SqContext sq_{};
    RegedBufferEntity localBuffer_{};
    std::array<RegedBufferEntity, 3> remoteBuffers_{};
    RegedNotifyEntity localNotify_{};
    RegedNotifyEntity remoteNotify_{};
};
} // namespace

// entity SQ 满时在产生 WQE/PI 更新/门铃副作用之前即拒绝。
TEST_F(AsccommTransportTest, WriteRejectsWhenEntitySqIsFull)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = kSqDepth;
    jfs.sqTail = 0;
    const auto sqBefore = sqMemory_;

    EXPECT_EQ(asccomm_write(thread_, channel_, kLocalAddr, kRemoteAddr, kSliceSize), ASCCOMM_E_AGAIN);
    EXPECT_EQ(jfs.sqHead, kSqDepth);
    EXPECT_EQ(jfs.sqTail, 0U);
    EXPECT_EQ(sqMemory_, sqBefore);
}

// PI 与 CI 独立回绕：UINT16_MAX -> 0 仍表示一个在途 WQE。
TEST_F(AsccommTransportTest, WriteAllowsWraparoundInflight)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = 0;
    jfs.sqTail = UINT16_MAX;

    EXPECT_EQ(asccomm_write(thread_, channel_, kLocalAddr, kRemoteAddr, kSliceSize), ASCCOMM_SUCCESS);
    EXPECT_EQ(jfs.sqHead, 1U);
    EXPECT_EQ(jfs.sqTail, UINT16_MAX);
}

// 硬件 PI/CI 为 uint16_t，映射到 32 位 entity 字段；跨 u16 自然回绕时 pi=2/ci=65535 表示
// 3 个在途 WQE，故 2-WQE 请求必须失败。
TEST_F(AsccommTransportTest, WriteRejectsWhenUint16WrapInflightExceedsDepth)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = 2;
    jfs.sqTail = UINT16_MAX;
    localBuffer_.bufferInfo.rma.size = 2 * kSliceSize;
    remoteBuffers_[1].bufferInfo.rma.size = 2 * kSliceSize;
    const auto sqBefore = sqMemory_;

    EXPECT_EQ(asccomm_write(thread_, channel_, kLocalAddr, kRemoteAddr, 2 * kSliceSize), ASCCOMM_E_AGAIN);
    EXPECT_EQ(jfs.sqHead, 2U);
    EXPECT_EQ(jfs.sqTail, UINT16_MAX);
    EXPECT_EQ(sqMemory_, sqBefore);
}

// 外部账本消费者停滞（CI 冻结）而 PI 继续推进时，inflight 前向距离会超过环深；uint64 可用空间
// 相减会下溢成巨大值而绕过检查，需由超卖守卫拒绝。
TEST_F(AsccommTransportTest, WriteRejectsWhenInflightForwardDistanceExceedsDepth)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = kSqDepth + 1; // u16 前向距离 = kSqDepth+1 > depth：超卖
    jfs.sqTail = 0;
    const auto sqBefore = sqMemory_;

    EXPECT_EQ(asccomm_write(thread_, channel_, kLocalAddr, kRemoteAddr, kSliceSize), ASCCOMM_E_AGAIN);
    EXPECT_EQ(jfs.sqHead, kSqDepth + 1);
    EXPECT_EQ(jfs.sqTail, 0U);
    EXPECT_EQ(sqMemory_, sqBefore);
}

TEST_F(AsccommTransportTest, SendRejectsWhenEntitySqIsFull)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = kSqDepth;
    jfs.sqTail = 0;
    const auto sqBefore = sqMemory_;

    EXPECT_EQ(asccomm_send(thread_, channel_, kLocalAddr, kSliceSize), ASCCOMM_E_AGAIN);
    EXPECT_EQ(jfs.sqHead, kSqDepth);
    EXPECT_EQ(jfs.sqTail, 0U);
    EXPECT_EQ(sqMemory_, sqBefore);
}

TEST_F(AsccommTransportTest, NotifyRecordRejectsWhenEntitySqIsFull)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = kSqDepth;
    jfs.sqTail = 0;
    const auto sqBefore = sqMemory_;

    EXPECT_EQ(asccomm_notify_record(thread_, channel_, 0), ASCCOMM_E_AGAIN);
    EXPECT_EQ(jfs.sqHead, kSqDepth);
    EXPECT_EQ(jfs.sqTail, 0U);
    EXPECT_EQ(sqMemory_, sqBefore);
}

TEST_F(AsccommTransportTest, DrainRejectsWhenEntitySqIsFull)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = kSqDepth;
    jfs.sqTail = 0;
    const auto sqBefore = sqMemory_;

    EXPECT_EQ(asccomm_drain(thread_, channel_), ASCCOMM_E_AGAIN);
    EXPECT_EQ(jfs.sqHead, kSqDepth);
    EXPECT_EQ(jfs.sqTail, 0U);
    EXPECT_EQ(sqMemory_, sqBefore);
}

// 整批在写入首个描述符之前统一预检。
TEST_F(AsccommTransportTest, BatchRejectsWhenTotalWqesExceedAvailable)
{
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = 3;
    jfs.sqTail = 0;
    const auto sqBefore = sqMemory_;
    std::array<asccomm_batch_transfer_desc, 2> descs{};
    descs[0].transType = ASCCOMM_TRANSFER_TYPE_WRITE;
    descs[0].transferInfo.write.src = reinterpret_cast<void*>(kLocalAddr);
    descs[0].transferInfo.write.dst = reinterpret_cast<void*>(kRemoteAddr);
    descs[0].transferInfo.write.len = kSliceSize;
    descs[1] = descs[0];

    EXPECT_EQ(asccomm_batch_transfer(thread_, channel_, descs.data(), descs.size()), ASCCOMM_E_AGAIN);
    EXPECT_EQ(jfs.sqHead, 3U);
    EXPECT_EQ(jfs.sqTail, 0U);
    EXPECT_EQ(sqMemory_, sqBefore);
}

TEST_F(AsccommTransportTest, ImportQueueStateIgnoresEntitySqTail)
{
    Asc::UbConnLite connection;
    connection.import_context(Asc::UbConnLiteParam{});
    HcommJfsContext jfs{};
    jfs.sqHead = 100U;
    jfs.sqTail = 37U;

    import_ub_state(jfs, connection);

    EXPECT_EQ(connection.pi, 100U);
}

TEST_F(AsccommTransportTest, FillCommSqeOwnerUsesRingSlotAcrossWrap)
{
    constexpr uint32_t kSqeSize = 64;
    constexpr uint32_t kSqDepth = 8;
    alignas(64) uint8_t sqBuf[kSqDepth * kSqeSize]{};

    Asc::UbConnLite connection;
    Asc::UbConnLiteParam param{};
    param.sqVa = reinterpret_cast<uint64_t>(sqBuf);
    param.sqDepth = kSqDepth;
    param.maxWriteSize = kSqeSize;
    connection.import_context(param);

    Asc::RmaBufSliceLite local(0x1000U, kSqeSize, 0U, 0U);
    Asc::RmtRmaBufSliceLite remote(0x2000U, kSqeSize, 0U, 0U, 0U, UINT32_MAX);
    Asc::SqeConfigLite cfg{};
    Asc::ConnLiteOperationOut out{};

    // pi=15 已在第二圈，环末槽 7 的 owner 必须仍为 1（裸 pi 比较会漏掉）
    connection.import_queue_state(15U);
    connection.write(local, remote, cfg, out);
    EXPECT_EQ(reinterpret_cast<const Asc::UdmaSqeCommon*>(sqBuf + 7U * kSqeSize)->owner, 1U);
    EXPECT_EQ(out.pi, 16U);

    // 紧随其后写入槽 0，owner 应为 0
    connection.write(local, remote, cfg, out);
    EXPECT_EQ(reinterpret_cast<const Asc::UdmaSqeCommon*>(sqBuf + 0U * kSqeSize)->owner, 0U);
    EXPECT_EQ(out.pi, 17U);
}

TEST_F(AsccommTransportTest, FillCommSqeWithNotifyOwnerUsesStartSlotNotPhase)
{
    constexpr uint32_t kSqeSize = 64;
    constexpr uint32_t kSqDepth = 8;
    alignas(64) uint8_t sqBuf[kSqDepth * kSqeSize]{};

    Asc::UbConnLite connection;
    Asc::UbConnLiteParam param{};
    param.sqVa = reinterpret_cast<uint64_t>(sqBuf);
    param.sqDepth = kSqDepth;
    param.maxWriteSize = kSqeSize;
    connection.import_context(param);

    Asc::RmaBufSliceLite local(0x1000U, kSqeSize, 0U, 0U);
    Asc::RmtRmaBufSliceLite remote(0x2000U, kSqeSize, 0U, 0U, 0U, UINT32_MAX);
    Asc::RmtRmaBufSliceLite notify(0x3000U, 4U, 0U, 0U, 0U, 0U);
    Asc::SqeConfigLite cfg{};
    Asc::ConnLiteOperationOut out{};

    // 起始槽 5：旧实现按 pi+2(=7=depth-1) 会误置 owner=1，按起始槽应为 0
    connection.import_queue_state(5U);
    connection.write_with_notify(local, remote, cfg, out, notify, 1U);
    EXPECT_EQ(reinterpret_cast<const Asc::UdmaSqeCommon*>(sqBuf + 5U * kSqeSize)->owner, 0U);
    EXPECT_EQ(out.pi, 7U);

    // 起始槽 7（环末，2 槽 WQE 跨环）：owner 必须为 1
    connection.write_with_notify(local, remote, cfg, out, notify, 1U);
    EXPECT_EQ(reinterpret_cast<const Asc::UdmaSqeCommon*>(sqBuf + 7U * kSqeSize)->owner, 1U);
    EXPECT_EQ(out.pi, 9U);
}

// export 不再输出 detour；export_ub_state 不回写 entity sqTail
TEST_F(AsccommTransportTest, ExportUbStateKeepsEntitySqTail)
{
    Asc::UbConnLite connection;
    connection.import_context(Asc::UbConnLiteParam{});
    connection.import_queue_state(100U);

    HcommJfsContext jfs{};
    jfs.sqHead = 100U;
    jfs.sqTail = 37U;

    export_ub_state(connection, jfs);

    EXPECT_EQ(jfs.sqHead, 100U);
    EXPECT_EQ(jfs.sqTail, 37U); // entity CI 未被回写
}

// 快照 PI 落后于 entity（批处理中已有写者推进）时拒绝回写
TEST_F(AsccommTransportTest, ExportUbStateRefusesBackwardWrite)
{
    Asc::UbConnLite connection;
    connection.import_context(Asc::UbConnLiteParam{});
    connection.import_queue_state(90U); // 快照 PI=90

    HcommJfsContext jfs{};
    jfs.sqHead = 100U; // entity 已推进到 100
    jfs.sqTail = 37U;

    export_ub_state(connection, jfs);

    EXPECT_EQ(jfs.sqHead, 100U); // 保留 entity 值，不回退
}

// 快照前向时正常回写
TEST_F(AsccommTransportTest, ExportUbStateWritesForwardSnapshot)
{
    Asc::UbConnLite connection;
    connection.import_context(Asc::UbConnLiteParam{});
    connection.import_queue_state(105U);

    HcommJfsContext jfs{};
    jfs.sqHead = 100U;
    jfs.sqTail = 37U;

    export_ub_state(connection, jfs);

    EXPECT_EQ(jfs.sqHead, 105U);
}

// sqDepth=0/1 边界：不发生除零；depth=1 时唯一槽位即末槽
TEST_F(AsccommTransportTest, FillCommSqeOwnerBoundaryDepth)
{
    Asc::RmtRmaBufSliceLite remote(0x2000U, 64U, 0U, 0U, 0U, UINT32_MAX);
    Asc::SqeConfigLite cfg{};

    Asc::UbConnLite zeroDepth;
    zeroDepth.import_context(Asc::UbConnLiteParam{});
    Asc::UdmaSqeWrite sqeZero{};
    zeroDepth.fill_comm_sqe(&sqeZero.comm, remote, cfg, Asc::UdmaSqOpcode::UDMA_OPC_WRITE, 0U);
    EXPECT_EQ(sqeZero.comm.owner, 0U);

    Asc::UbConnLite oneDepth;
    Asc::UbConnLiteParam param{};
    param.sqDepth = 1U;
    oneDepth.import_context(param);
    Asc::UdmaSqeWrite sqeOne{};
    oneDepth.fill_comm_sqe(&sqeOne.comm, remote, cfg, Asc::UdmaSqOpcode::UDMA_OPC_WRITE, 0U);
    EXPECT_EQ(sqeOne.comm.owner, 1U);
}

/* ===================== RTSQ 线程完成回调（curHead 消费）=====================
 * hcomm 完成轮询后把展开绝对 head 作为通知参数传入；asc-comm 仅维护自有 AscDbSendSlot 账本，
 * 按增量映射推进 ascHeadCursor、跳过共享 SQ 上的他方槽位、按 seqIdx 前向刷新 Entity CI。
 * mock：注入 dlsym 解析产物、halSqCqQuery 序列与 SQE 内存；桩在实现 include 之前定义。
 */

namespace {

using Asc::AscDbSendSlot;

// 测试访问器：按 thread handle 取接管账本（实现 TU 匿名命名空间，同 TU 可见）
Asc::RtsqTakeoverLedger* ledger_for_test(const ThreadEntity& thread)
{
    return find_ledger_by_handle(reinterpret_cast<uint64_t>(&thread));
}

uint64_t ThreadHandleOf(const ThreadEntity& thread) { return reinterpret_cast<uint64_t>(&thread); }

// 触发“已注册 handle”的虚拟回调（模拟 hcomm daemon 按 handle 通知）
bool InvokeStubCallback(uint64_t threadHandle, uint32_t curHead)
{
    auto it = g_stubCallbacks.find(threadHandle);
    if (it == g_stubCallbacks.end() || it->second == nullptr) {
        return false;
    }
    it->second(threadHandle, curHead);
    return true;
}

// 恢复/重置符号缓存到"假 hcomm 在场"状态
void InjectTakeoverSymbols()
{
    g_callbackSymbolState = Asc::RtsqPollSymbolState::AVAILABLE;
    g_registerCallback = &StubRegisterThreadPollCallback;
    g_unregisterCallback = &StubUnregisterThreadPollCallback;
    // 先 reset 清理上一用例遗留的接管状态（可能触发一次注销回调），再清零计数，
    // 否则遗留的注销会串入当前用例。
    asccomm_rtsq_takeover_reset_for_test();
    g_stubRegisterCalls = 0;
    g_stubUnregisterCalls = 0;
    g_stubRegisterResult = 0;
    g_stubCapturedCallback = nullptr;
    g_stubCallbacks.clear();
    g_stubRegisterHandles.clear();
    g_stubUnregisterHandles.clear();
    g_stubUnregisterCountByHandle.clear();
    g_stubUnregisterFailures.clear();
    g_injectedHeads.clear();
    g_injectedTails.clear();
    g_injectedSharedHead.store(0, std::memory_order_release);
    g_useSharedHead = false;
    g_headQueryCount = 0;
    g_tailQueryCount = 0;
    g_notifyOnSecondHeadQuery = 0;
    g_injectedHeadFailures = 0;
}

void InjectMissingSymbols()
{
    g_callbackSymbolState = Asc::RtsqPollSymbolState::MISSING;
    g_registerCallback = nullptr;
    g_unregisterCallback = nullptr;
    g_stubRegisterCalls = 0;
    g_stubCallbacks.clear();
    g_stubRegisterHandles.clear();
    g_stubUnregisterHandles.clear();
    g_stubUnregisterCountByHandle.clear();
    g_stubUnregisterFailures.clear();
    asccomm_rtsq_takeover_reset_for_test();
}

// 并发用例停点：回调停在此处，直到用例放行
std::atomic<bool> g_checkpointReached{false};
std::atomic<bool> g_checkpointRelease{false};

void PollCheckpointHook()
{
    g_checkpointReached.store(true, std::memory_order_release);
    while (!g_checkpointRelease.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
}

// 让一次回调停在停点处，返回回调线程；用例负责放行并 join
std::thread ParkCallbackAtCheckpoint(uint64_t handle, uint32_t curHead)
{
    g_checkpointReached.store(false, std::memory_order_release);
    g_checkpointRelease.store(false, std::memory_order_release);
    g_pollCheckpointForTest = &PollCheckpointHook;
    std::thread callbackThread([handle, curHead]() { asccomm_rtsq_takeover_poll_callback(handle, curHead); });
    while (!g_checkpointReached.load(std::memory_order_acquire)) {
        std::this_thread::yield();
    }
    return callbackThread;
}

// 构造 64B UBDMA doorbell SQE（仅注册门禁在途检查需要）
void BuildUbDoorbellSqe(uint8_t* sqe, uint32_t jettyId, uint16_t piValue, uint32_t dieId, uint32_t funcId)
{
    memset(sqe, 0, kTakeoverSqeSize);
    auto* db = reinterpret_cast<Asc::Rt91095StarsUbdmaDBmodeSqe*>(sqe);
    db->header.type = static_cast<uint8_t>(Asc::Rt91095StarsSqeType::RT_91095_SQE_TYPE_UBDMA);
    db->mode = Asc::Rt91095UbDmaSqeMode::RT_91095_SQE_DOORBELL_MODE;
    db->doorbellNum = 1U;
    db->jettyId1 = jettyId & 0xFFFFU;
    db->funcId1 = funcId & 0x7FU;
    db->piValue1 = piValue;
    db->dieId1 = dieId & 0x1U;
}

// 直接向账本追加一条自有门铃记录（回调消费用例用，等价提交侧落位预测）
void AppendRecord(
    Asc::RtsqTakeoverLedger& ledger, uint32_t slotAbs, uint16_t seqIdx, uint16_t piValue, HcommJfsContext& jfs)
{
    AscDbSendSlot slot{};
    slot.wrapSlotIdx = slotAbs;
    slot.seqIdx = seqIdx;
    slot.piValue = piValue;
    slot.jfs = &jfs;
    // 与真实提交路径一致：export_ub_state 在门铃前已把 jetty PI 镜像推进到该 PI。
    const uint16_t curPi = static_cast<uint16_t>(jfs.sqHead);
    const uint16_t toPi = static_cast<uint16_t>(piValue - curPi);
    if (toPi != 0 && toPi < 0x8000U) {
        jfs.sqHead = piValue;
    }
    uint32_t tail = ledger.dbSendTail.load(std::memory_order_acquire);
    ledger.dbSendSlots[tail] = slot;
    const uint32_t nextTail = (tail + 1U == ledger.dbSendDepth) ? 0U : (tail + 1U);
    ledger.dbSendTail.store(nextTail, std::memory_order_release);
    ledger.phaseSubmittedSeq.store(Asc::WrapAdd(slotAbs, 1U, ledger.wrapMax), std::memory_order_release);
}

// 第二套独立 thread/channel，供多 handle 隔离与复用用例使用
struct TakeoverPeer {
    HcommThreadEntity thread{};
    HcommThreadSqContext rtsq{};
    ChannelEntity channel{};
    SqContext sq{};

    TakeoverPeer(uint64_t sqeBase, uint32_t sqId, uint32_t jfsId)
    {
        thread.sqContextAddr = &rtsq;
        rtsq.type = HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ;
        auto& rtsqCtx = rtsq.contextInfo.rtsqContext;
        rtsqCtx.streamId = 7;
        rtsqCtx.sqId = sqId;
        rtsqCtx.sqDepth = kTakeoverSqDepth;
        rtsqCtx.sqBaseAddr = sqeBase;

        channel.protocol = COMM_PROTOCOL_UBC_CTP;
        channel.sqNum = 1;
        channel.sqContextAddr = &sq;
        sq.type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sq.contextInfo.ubJfs;
        jfs.jfsID = jfsId;
        jfs.sqDepth = 4;
        jfs.sqHead = 0;
        jfs.sqTail = 0;
    }
};

class AsccommTakeoverTest : public testing::Test {
protected:
    void SetUp() override
    {
        InjectTakeoverSymbols();
        // thread 实体 + RTSQ 上下文（depth=8，base 指向本地 SQE 内存）
        thread_ = HcommThreadEntity{};
        rtsq_ = HcommThreadSqContext{};
        thread_.sqContextAddr = &rtsq_;
        rtsq_.type = HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ;
        rtsq_.contextInfo.rtsqContext.sqDepth = kSqDepth;
        rtsq_.contextInfo.rtsqContext.localSqAddr = reinterpret_cast<uint64_t>(sqMemory_.data());
        rtsq_.type = HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ;
        auto& rtsqCtx = rtsq_.contextInfo.rtsqContext;
        rtsqCtx.streamId = 5;
        rtsqCtx.sqId = 66;
        rtsqCtx.sqDepth = kTakeoverSqDepth;
        rtsqCtx.sqHead = 0;
        rtsqCtx.sqTail = 0;
        g_injectedBase = reinterpret_cast<uint64_t>(sqeMemory_.data());
        rtsqCtx.sqBaseAddr = g_injectedBase;

        // channel 实体（UB JFS）
        channel_ = ChannelEntity{};
        channel_.protocol = COMM_PROTOCOL_UBC_CTP;
        channel_.sqNum = 1;
        channel_.sqContextAddr = &sq_;
        sq_ = SqContext{};
        sq_.type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sq_.contextInfo.ubJfs;
        jfs.jfsID = 0x1234;
        jfs.sqDepth = kSqDepth;
        jfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
        jfs.maxReadSize = kSliceSize;
        jfs.maxWriteSize = kSliceSize;
        jfs.sqHead = 0;
        jfs.sqTail = 0;
    }

    // 使用共享绝对 head 域 0。
    Asc::RtsqTakeoverLedger& PrepareDomain()
    {
        auto* ledger = ledger_for_test(thread_);
        EXPECT_NE(ledger, nullptr);
        ledger->ascHeadCursor.store(0, std::memory_order_release);
        return *ledger;
    }

    static constexpr uint32_t kSqDepth = 4;
    static constexpr uint32_t kSliceSize = 64;

    std::array<uint8_t, kTakeoverSqDepth * kTakeoverSqeSize> sqeMemory_{};
    std::array<uint8_t, kSqDepth * kSliceSize> sqMemory_{};
    HcommThreadEntity thread_{};
    HcommThreadSqContext rtsq_{};
    ChannelEntity channel_{};
    SqContext sq_{};
};

} // namespace

// RAII：保存并在作用域结束时恢复 sq_full_timeout，避免用例异常退出时把超时值泄漏给后续用例。
class SqFullTimeoutGuard {
public:
    explicit SqFullTimeoutGuard(uint32_t value) : previous_(asccomm_get_sq_full_timeout())
    {
        asccomm_set_sq_full_timeout(value);
    }

    ~SqFullTimeoutGuard() { asccomm_set_sq_full_timeout(previous_); }

    SqFullTimeoutGuard(const SqFullTimeoutGuard&) = delete;
    SqFullTimeoutGuard& operator=(const SqFullTimeoutGuard&) = delete;

private:
    uint32_t previous_;
};

// 默认启用 takeover：ensure 正常注册回调并建立账本。
TEST_F(AsccommTakeoverTest, EnabledByDefaultRegistersNormally)
{
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    EXPECT_NE(ledger_for_test(thread_), nullptr);
}

// ===== T1. 同一 ThreadEntity/RTSQ 上依次 preflight 5 个 UB Channel：只注册一次、账本复用、jetty 增量追加 =====
TEST_F(AsccommTakeoverTest, EnsureRegistersOnceAcrossFiveChannelsOnSameThread)
{
    constexpr uint32_t channelNum = 5;
    std::array<SqContext, channelNum> sqs{};
    std::array<ChannelEntity, channelNum> channels{};
    for (uint32_t index = 0; index < channelNum; ++index) {
        sqs[index].type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sqs[index].contextInfo.ubJfs;
        jfs.jfsID = static_cast<uint32_t>(0x600U + index);
        jfs.sqDepth = kSqDepth;
        jfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
        jfs.sqHead = 0;
        jfs.sqTail = 0;
        channels[index].protocol = COMM_PROTOCOL_UBC_CTP;
        channels[index].sqNum = 1;
        channels[index].sqContextAddr = &sqs[index];
    }

    for (uint32_t index = 0; index < channelNum; ++index) {
        ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[index]), Asc::RtsqTakeoverMode::ACTIVE) << index;
    }

    EXPECT_EQ(g_stubRegisterCalls, 1U);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->jettyLedgers.size(), channelNum);
    EXPECT_EQ(g_stubRegisterHandles.size(), 1U);
    // 每次复用都返回同一本账本。
    for (uint32_t index = 0; index < channelNum; ++index) {
        ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[index]), Asc::RtsqTakeoverMode::ACTIVE);
        EXPECT_EQ(ledger_for_test(thread_), ledger);
    }
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    EXPECT_EQ(ledger->jettyLedgers.size(), channelNum);
}

// ===== T2. Channel A 留下在途门铃后切到 Channel B：不得因“RTSQ not settled”拒绝，A 的记录保留 =====
TEST_F(AsccommTakeoverTest, ChannelSwitchKeepsInflightDoorbellAndAllowsSubmit)
{
    // 两个独立 Channel，各自一个 UB JFS。
    std::array<SqContext, 2> sqs{};
    std::array<ChannelEntity, 2> channels{};
    for (uint32_t index = 0; index < 2; ++index) {
        sqs[index].type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sqs[index].contextInfo.ubJfs;
        jfs.jfsID = static_cast<uint32_t>(0x700U + index);
        jfs.sqDepth = kSqDepth;
        jfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
        channels[index].protocol = COMM_PROTOCOL_UBC_CTP;
        channels[index].sqNum = 1;
        channels[index].sqContextAddr = &sqs[index];
    }
    auto& jfsA = sqs[0].contextInfo.ubJfs;
    auto& jfsB = sqs[1].contextInfo.ubJfs;

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[0]), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    (void)PrepareDomain();

    // Channel A 提交一条门铃并留在在途：记录环预测槽位 0，硬件区间 [0, 1) 内是对应 doorbell SQE。
    ASSERT_EQ(asccomm_rtsq_takeover_submitted(thread_, channels[0], jfsA, 3), ASCCOMM_SUCCESS);
    BuildUbDoorbellSqe(sqeMemory_.data(), 0x700U, 3, 0, 0); // slot 0
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 1;
    g_injectedHeads = {0};
    g_injectedTails = {1};

    // 切到 Channel B：门禁应把 slot 0 识别为已登记的自有在途，直接 ACTIVE。
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[1]), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    EXPECT_EQ(ledger_for_test(thread_), ledger);
    // A 的门铃记录与账本游标全部保留。
    EXPECT_EQ(ledger->dbSendTail.load(), 1U);
    EXPECT_EQ(ledger->dbSendSlots[0].jfs, &jfsA);
    EXPECT_EQ(ledger->dbSendSlots[0].wrapSlotIdx, 0U);

    // B 的提交仍可成功记账（槽位 1），且 A 的记录未被覆盖。
    ASSERT_EQ(asccomm_rtsq_takeover_submitted(thread_, channels[1], jfsB, 5), ASCCOMM_SUCCESS);
    EXPECT_EQ(ledger->dbSendSlots[1].jfs, &jfsB);
    EXPECT_EQ(ledger->dbSendSlots[0].jfs, &jfsA);
}

// ===== T3. Channel A 的乱序完成在切到 B 后到达：outOfOrderCis 不丢失，缺口补齐后 CI 正确前向 =====
TEST_F(AsccommTakeoverTest, ChannelSwitchKeepsOutOfOrderCiAndAppliesAfterGapFill)
{
    std::array<SqContext, 2> sqs{};
    std::array<ChannelEntity, 2> channels{};
    for (uint32_t index = 0; index < 2; ++index) {
        sqs[index].type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sqs[index].contextInfo.ubJfs;
        jfs.jfsID = static_cast<uint32_t>(0x710U + index);
        jfs.sqDepth = kSqDepth;
        jfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
        channels[index].protocol = COMM_PROTOCOL_UBC_CTP;
        channels[index].sqNum = 1;
        channels[index].sqContextAddr = &sqs[index];
    }
    auto& jfsA = sqs[0].contextInfo.ubJfs;

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[0]), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto* jettyA = find_jetty_ledger(*ledger, &jfsA);
    ASSERT_NE(jettyA, nullptr);
    // 本用例的乱序完成覆盖到 seq1(pi=7)，jetty PI 需已推进到 7。
    jfsA.sqHead = 7;

    // Channel A 的乱序完成先到：seq1 入 outOfOrderCis，CI 不动。
    AscDbSendSlot seq1{};
    seq1.seqIdx = 1;
    seq1.piValue = 7;
    seq1.jfs = &jfsA;
    apply_completed_ci(*ledger, seq1);
    ASSERT_EQ(jettyA->outOfOrderCis.size(), 1U);
    EXPECT_EQ(jfsA.sqTail, 0U);

    // 切到 Channel B 再切回 A：per-jetty 状态必须保留。
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[1]), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[0]), Asc::RtsqTakeoverMode::ACTIVE);
    auto* jettyAAfter = find_jetty_ledger(*ledger, &jfsA);
    ASSERT_NE(jettyAAfter, nullptr);
    EXPECT_EQ(jettyAAfter, jettyA);
    EXPECT_EQ(jettyAAfter->outOfOrderCis.size(), 1U);
    EXPECT_EQ(jettyAAfter->dbDoneSeq, 0U);

    // 缺口 seq0 补齐：3 后紧跟 7，CI 前向到 7。
    AscDbSendSlot seq0{};
    seq0.seqIdx = 0;
    seq0.piValue = 3;
    seq0.jfs = &jfsA;
    apply_completed_ci(*ledger, seq0);
    EXPECT_EQ(jfsA.sqTail, 7U);
    EXPECT_EQ(jettyAAfter->outOfOrderCis.size(), 0U);
    EXPECT_EQ(jettyAAfter->dbDoneSeq, 2U);
}

// ===== T4. 未登记 doorbell 长期不前进：有界等待后 NOT_RESOLVED 并置毒，不无限阻塞 =====
TEST_F(AsccommTakeoverTest, UnregisteredDoorbellTimesOutAndPoisons)
{
    // 硬件区间 [0, 1) 内是一个未登记的 UBDMA doorbell SQE，且 head 永不前进。
    memset(sqeMemory_.data(), 0, sqeMemory_.size());
    BuildUbDoorbellSqe(sqeMemory_.data(), 0x1234, 3, 0, 0);
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 1;
    g_injectedHeads = {0};
    g_injectedTails = {1};
    // 作用域结束自动恢复原超时，避免 1s 泄漏到后续用例。
    SqFullTimeoutGuard timeoutGuard(1);

    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    // 有界等待：不早于 1s 的等待下限语义，也不应长时间阻塞。
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 1000);
    EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 5000);

    // 置毒后拒绝后续提交，且不留下账本。
    EXPECT_EQ(g_stubRegisterCalls, 0U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
    // 重复 ensure 不应重新注册。
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(g_stubRegisterCalls, 0U);

    // 快恢复位后退役：清掉建账前的毒标记，ensure 可重新建账。
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    g_injectedHeads = {0};
    g_injectedTails = {0};
    ThreadHandle handles[] = {ThreadHandleOf(thread_)};
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 1U), static_cast<int32_t>(ASCCOMM_SUCCESS));
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
}

// ===== T4b. per-jetty 表达到上限（64）后：增量登记失败，ensure 返回 NOT_RESOLVED =====
// ===== T4d. timeout==0 表示无限等待：门铃在 1s 之后才被消费，仍必须等到并成功注册 =====
TEST_F(AsccommTakeoverTest, ZeroTimeoutWaitsForeverForSettle)
{
    memset(sqeMemory_.data(), 0, sqeMemory_.size());
    BuildUbDoorbellSqe(sqeMemory_.data(), 0x1234, 3, 0, 0);
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 1;
    // head 走共享原子量，便于后台线程推进；tail 恒为 1。
    g_injectedHeads.clear();
    g_injectedTails = {1};
    g_injectedSharedHead.store(0, std::memory_order_release);
    g_useSharedHead = true;
    SqFullTimeoutGuard timeoutGuard(0); // 0 = 无限等待，作用域结束自动恢复

    // 1.5s 后硬件 head 前进到 tail，在途区间清空；若误把 0 当作 0ms 则会提前 NOT_RESOLVED。
    // g_injectedSharedHead 是 thread_local，必须把主线程实例的地址带进后台线程。
    std::thread settler(
        [](std::atomic<uint32_t>* sharedHead) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
            sharedHead->store(1, std::memory_order_release);
        },
        &g_injectedSharedHead);
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    settler.join();
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 1000);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    g_useSharedHead = false;
}

TEST_F(AsccommTakeoverTest, JettyLedgerCapRejectsFurtherChannels)
{
    // 先用满 64 个 jetty 表项（1 个来自首次 ensure，63 个来自后续 Channel 切换）。
    std::array<SqContext, Asc::RTSQ_TAKEOVER_MAX_JETTIES> sqs{};
    std::array<ChannelEntity, Asc::RTSQ_TAKEOVER_MAX_JETTIES> channels{};
    for (uint32_t index = 0; index < Asc::RTSQ_TAKEOVER_MAX_JETTIES; ++index) {
        sqs[index].type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sqs[index].contextInfo.ubJfs;
        jfs.jfsID = static_cast<uint32_t>(0x800U + index);
        jfs.sqDepth = kSqDepth;
        jfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
        channels[index].protocol = COMM_PROTOCOL_UBC_CTP;
        channels[index].sqNum = 1;
        channels[index].sqContextAddr = &sqs[index];
    }

    for (uint32_t index = 0; index < Asc::RTSQ_TAKEOVER_MAX_JETTIES; ++index) {
        ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channels[index]), Asc::RtsqTakeoverMode::ACTIVE) << index;
    }
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->jettyLedgers.size(), Asc::RTSQ_TAKEOVER_MAX_JETTIES);

    // 第 65 个 Channel 无法登记，必须显式失败而不是静默丢表项。
    SqContext overflowSq{};
    ChannelEntity overflowChannel{};
    overflowSq.type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
    overflowSq.contextInfo.ubJfs.jfsID = 0x900U;
    overflowSq.contextInfo.ubJfs.sqDepth = kSqDepth;
    overflowChannel.protocol = COMM_PROTOCOL_UBC_CTP;
    overflowChannel.sqNum = 1;
    overflowChannel.sqContextAddr = &overflowSq;
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, overflowChannel), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    // 表项数不增长，已登记的 jetty 不受影响。
    EXPECT_EQ(ledger->jettyLedgers.size(), Asc::RTSQ_TAKEOVER_MAX_JETTIES);
    EXPECT_EQ(find_jetty_ledger(*ledger, &sqs[0].contextInfo.ubJfs) != nullptr, true);
    EXPECT_EQ(find_jetty_ledger(*ledger, &overflowSq.contextInfo.ubJfs), nullptr);
}

// ===== T4c. 共享同一硬件 SQ 的兄弟账本：其已登记门铃不得被误判为未知在途 =====
TEST_F(AsccommTakeoverTest, SiblingLedgerDoorbellOnSharedSqIsOwned)
{
    // 两个 ThreadEntity 指向同一条硬件 SQ（sqBaseAddr 相同），但 sqId 不同，各自持独立账本。
    TakeoverPeer sibling(g_injectedBase, 67, 0x4444);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(sibling.thread, sibling.channel), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger1 = ledger_for_test(thread_);
    auto* ledger2 = ledger_for_test(sibling.thread);
    ASSERT_NE(ledger1, nullptr);
    ASSERT_NE(ledger2, nullptr);
    ASSERT_NE(ledger1, ledger2);
    (void)PrepareDomain();
    ledger2->ascHeadCursor.store(0, std::memory_order_release);

    // 兄弟账本（ledger2）登记一条门铃，落在共享 SQ 的槽 0；主账本（ledger1）槽位表为空。
    auto& jfs2 = sibling.sq.contextInfo.ubJfs;
    ASSERT_EQ(asccomm_rtsq_takeover_submitted(sibling.thread, sibling.channel, jfs2, 3), ASCCOMM_SUCCESS);
    ASSERT_EQ(ledger2->dbSendTail.load(), 1U);
    EXPECT_EQ(ledger2->dbSendSlots[0].wrapSlotIdx, 0U);
    BuildUbDoorbellSqe(sqeMemory_.data(), 0x4444, 3, 0, 0); // 硬件槽 0 上是该门铃

    // 直接验证分类逻辑：共享 SQ 上的该门铃应归属 ledger2，而不是 unknown。
    std::vector<Asc::RtsqTakeoverLedger*> ledgers{ledger1, ledger2};
    const InflightDoorbellClass cls = classify_inflight_doorbells(ledgers, g_injectedBase, kTakeoverSqDepth, 0, 1);
    EXPECT_EQ(cls.owned, 1U);
    EXPECT_EQ(cls.unknown, 0U);

    // 仅用主账本分类时才算 unknown，证明归属判定确实依赖兄弟账本。
    const InflightDoorbellClass alone = classify_inflight_doorbells({ledger1}, g_injectedBase, kTakeoverSqDepth, 0, 1);
    EXPECT_EQ(alone.owned, 0U);
    EXPECT_EQ(alone.unknown, 1U);
}

// ===== 1. 首回调直接消费共享绝对 head：注册后、回调前提交的门铃不会被丢弃 =====
TEST_F(AsccommTakeoverTest, FirstCallbackConsumesAbsoluteHead)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_NE(g_stubCapturedCallback, nullptr);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    // 注册后、首回调前记录一条已完成门铃（落位 99，head=100 时已消费）。
    AppendRecord(*ledger, 99, 0, 3, jfs);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 0U);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 首次回调直接消费 [0,100)
    EXPECT_EQ(ledger->ascHeadCursor.load(), 100U);
    EXPECT_EQ(ledger->dbSendHead.load(), 1U);
    EXPECT_EQ(jfs.sqTail, 3U);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 101); // 后续回调继续前向推进
    EXPECT_EQ(ledger->ascHeadCursor.load(), 101U);
    EXPECT_EQ(ledger->dbSendHead.load(), 1U);
    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqHead, 101U % kTakeoverSqDepth);
}

// ===== 2. 增量映射 + 跳过他方槽位：只消费 wrapSlotIdx == ascHeadCursor 的自有记录 =====
TEST_F(AsccommTakeoverTest, IncrementalAdvanceSkipsForeignSlots)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    AppendRecord(*ledger, 2, 0, 3, jfs); // 槽 0/1 属于共享 SQ 上的他方 SQE
    AppendRecord(*ledger, 4, 1, 5, jfs);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 0); // 建域，使用共享绝对 head
    g_stubCapturedCallback(ThreadHandleOf(thread_), 3); // 直接推进到绝对槽 3
    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(ledger->dbSendHead.load(), 1U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 3U);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 5); // 直接推进到绝对槽 5
    EXPECT_EQ(jfs.sqTail, 5U);
    EXPECT_EQ(ledger->dbSendHead.load(), 2U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 5U);
}

// ===== 3. 一次推进一整圈合法：不置毒，head mirror 更新 =====
TEST_F(AsccommTakeoverTest, FullLapAdvanceIsLegal)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 100 + kTakeoverSqDepth);
    EXPECT_EQ(ledger->errorState.load(), 0);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 100U + kTakeoverSqDepth);
    EXPECT_EQ(ledger->rtsqHeadSeq.load(), 100U + kTakeoverSqDepth);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqHead, 4U);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_SUCCESS);
}

// ===== 3a. 多圈一次性推进仍低于半展开域：合法且不置毒 =====
TEST_F(AsccommTakeoverTest, MultipleLapsAdvanceIsLegal)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100);
    const uint32_t laps = 3U;
    const uint32_t target = 100U + laps * kTakeoverSqDepth;

    g_stubCapturedCallback(ThreadHandleOf(thread_), target);
    EXPECT_EQ(ledger->errorState.load(), 0);
    EXPECT_EQ(ledger->ascHeadCursor.load(), target);
    EXPECT_EQ(ledger->rtsqHeadSeq.load(), target);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqHead, target % kTakeoverSqDepth);
}

// ===== 3z. 超过半展开域的单轮前向距离仍置毒 =====
TEST_F(AsccommTakeoverTest, HalfDomainAdvanceSetsStickyError)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100);
    const uint32_t target = Asc::WrapAdd(100U, ledger->wrapMax / 2U, ledger->wrapMax);

    g_stubCapturedCallback(ThreadHandleOf(thread_), target);
    EXPECT_EQ(ledger->errorState.load(), -1);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
}

// ===== 3b. 绝对 head 跨多圈（k*depth+delta）可完整消费 =====
// 前提是每次回调仍传递展开后的绝对 head：单轮增量小于 depth，累计值可以越过 depth。
TEST_F(AsccommTakeoverTest, AbsoluteHeadAcrossLapsConsumesAllDoorbellRecords)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& jfs = sq_.contextInfo.ubJfs;

    constexpr uint32_t kLaps = 2U;
    constexpr uint32_t kDelta = 3U;
    const uint32_t recordCount = kLaps * kTakeoverSqDepth + kDelta;
    for (uint32_t index = 0; index < recordCount; ++index) {
        AppendRecord(*ledger, index, static_cast<uint16_t>(index), static_cast<uint16_t>(index + 1U), jfs);
    }

    g_stubCapturedCallback(ThreadHandleOf(thread_), 0); // 建域
    for (uint32_t head = 1U; head <= recordCount; ++head) {
        g_stubCapturedCallback(ThreadHandleOf(thread_), head);
    }

    EXPECT_EQ(ledger->ascHeadCursor.load(), recordCount);
    EXPECT_EQ(ledger->dbSendHead.load(), recordCount);
    EXPECT_EQ(ledger->dbSendTail.load(), recordCount);
    EXPECT_EQ(jfs.sqTail, recordCount);
    EXPECT_EQ(ledger->rtsqHeadSeq.load(), recordCount);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqHead, kDelta);
}

// ===== 3c. hcomm 少算一圈时，asc-comm 只能消费 delta，硬件槽位也无法补足整圈 =====
// 这是根因定向复现：actual head=16（槽 0），callback curHead=8（槽 0）。
// 两者槽位相同，refresh/ensure 无法判断 head 是停在 8 还是已经前进一圈到 16。
TEST_F(AsccommTakeoverTest, UnderReportedFullLapLeavesDoorbellRecordsUnconsumed)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& jfs = sq_.contextInfo.ubJfs;

    constexpr uint32_t recordCount = 2U * kTakeoverSqDepth;
    for (uint32_t index = 0; index < recordCount; ++index) {
        AppendRecord(*ledger, index, static_cast<uint16_t>(index), static_cast<uint16_t>(index + 1U), jfs);
    }
    rtsq_.contextInfo.rtsqContext.sqTail = 0; // actual tail 已回到槽 0

    // hcomm 解包少算一圈：actual=8 时报 0；actual=9..16 时报 1..8。
    g_stubCapturedCallback(ThreadHandleOf(thread_), 0);
    for (uint32_t actual = kTakeoverSqDepth + 1U; actual <= recordCount; ++actual) {
        g_stubCapturedCallback(ThreadHandleOf(thread_), actual - kTakeoverSqDepth);
    }

    EXPECT_EQ(ledger->ascHeadCursor.load(), kTakeoverSqDepth);
    EXPECT_EQ(ledger->dbSendHead.load(), kTakeoverSqDepth);
    EXPECT_EQ(ledger->dbSendTail.load(), recordCount);
    EXPECT_EQ(ledger->rtsqHeadSeq.load(), kTakeoverSqDepth);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqHead, 0U);
    EXPECT_EQ(jfs.sqTail, kTakeoverSqDepth);

    // 硬件只提供槽 0，与当前镜像槽 0 相同；ensure 的校正路径无法补足缺失的一圈。
    g_injectedHeads.clear();
    g_headQueryCount = 0;
    g_injectedSharedHead.store(0, std::memory_order_release);
    g_useSharedHead = true;
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(ledger->ascHeadCursor.load(), kTakeoverSqDepth);
    EXPECT_EQ(ledger->dbSendHead.load(), kTakeoverSqDepth);
}

// ===== 4. CI 只前进：候选 PI 落后或越过 PI 都不得回退/越界写 sqTail =====
TEST_F(AsccommTakeoverTest, CallbackRefusesBackwardEntityCi)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqTail = 100;
    jfs.sqHead = 120;
    AppendRecord(*ledger, 0, 0, 5, jfs); // pi=5 落后于 ci=100
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 101);
    EXPECT_EQ(jfs.sqTail, 100U);
}

// ===== 4b. CI 按 seqIdx 顺序应用：先到的乱序记录入缓存，缺口补齐后再出队 =====
TEST_F(AsccommTakeoverTest, CiAppliesInSeqIndexOrder)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = 9;
    AscDbSendSlot seq1{};
    seq1.seqIdx = 1;
    seq1.piValue = 7;
    seq1.jfs = &jfs;
    AscDbSendSlot seq0{};
    seq0.seqIdx = 0;
    seq0.piValue = 3;
    seq0.jfs = &jfs;

    auto* jetty = find_jetty_ledger(*ledger, &jfs);
    ASSERT_NE(jetty, nullptr);
    apply_completed_ci(*ledger, seq1); // 乱序先到：缓存
    EXPECT_EQ(jfs.sqTail, 0U);
    EXPECT_EQ(jetty->outOfOrderCis.size(), 1U);
    apply_completed_ci(*ledger, seq0); // 缺口补齐：3 后紧跟 7
    EXPECT_EQ(jfs.sqTail, 7U);
    EXPECT_EQ(jetty->outOfOrderCis.size(), 0U);
}

// ===== 5. 首回调前也可提交：head 域在注册时已由共享 tail 建立，不需要 PRIMING 等待 =====
TEST_F(AsccommTakeoverTest, WaitSpaceDoesNotWaitForFirstCallback)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_SUCCESS);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_LT(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 1000);
    EXPECT_EQ(ledger->errorState.load(), 0);
}

// ===== 6. Jetty 层满等待：PI-CI + wqeCount > jfs.sqDepth 时提交侧等待，回调推进 CI 后放行 =====
TEST_F(AsccommTakeoverTest, WaitSpaceBlocksUntilCursorAdvances)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    (void)PrepareDomain();
    auto& jfs = sq_.contextInfo.ubJfs;
    // Jetty 层：PI=3、CI=0、depth=4；再提交 2 个 WQE → 3+2>4 需要等待。
    AppendRecord(*ledger, 0, 0, 3, jfs);
    jfs.sqHead = 3;
    jfs.sqTail = 0;
    // RTSQ 层保持空闲：head==tail=0、pending=0。

    // g_stubCapturedCallback 是 thread_local，必须把函数指针与 handle 复制到新线程再调用
    const auto callback = g_stubCapturedCallback;
    const uint64_t handle = ThreadHandleOf(thread_);
    std::thread advancer([callback, handle]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        callback(handle, 1); // 消费 slot0(pi=3) → CI=3
    });
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 2), ASCCOMM_SUCCESS);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    advancer.join();
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 50);
    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 1U);
}

// ===== 6b. RTSQ 层满等待：availableSpace <= pendingSqeCnt 时等待，head 前进后放行 =====
TEST_F(AsccommTakeoverTest, WaitSpaceBlocksUntilRtsqHeadAdvances)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    (void)PrepareDomain();
    auto& rtsq = rtsq_.contextInfo.rtsqContext;
    // Jetty 层不忙：PI=CI=0。
    // RTSQ 层：head=1、tail=0、depth=8 → available=1 <= pending=1，需要等待。
    auto* ledger = ledger_for_test(thread_);
    ledger->rtsqHeadSeq.store(1, std::memory_order_release);
    rtsq.sqHead = 1;
    rtsq.sqTail = 0;
    rtsq.pendingSqeCnt = 1;
    // The first refresh leaves the queue full. On the next refresh HCOMM reports
    // the same head as the hardware, before the submitter processes the sample.
    SqFullTimeoutGuard timeout(1);
    ASSERT_NE(g_stubCapturedCallback, nullptr);
    g_injectedHeads = {1, 2};
    g_headQueryCount = 0;
    g_notifyOnSecondHeadQuery = ThreadHandleOf(thread_);

    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_SUCCESS);
    EXPECT_EQ(g_headQueryCount, 2U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 2U);
    EXPECT_EQ(rtsq.sqHead, 2U);
}

// ===== 6c. 满队列跨 depth 边界释放：head 从槽 7 正常回绕到槽 0，等待必须放行 =====
TEST_F(AsccommTakeoverTest, WaitSpaceAcceptsRtsqHeadWrapAcrossDepth)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    (void)PrepareDomain();
    auto& rtsq = rtsq_.contextInfo.rtsqContext;
    auto& jfs = sq_.contextInfo.ubJfs;
    // 注册门禁读到 head=0/tail=0，账本 head 序列从 0 开始。
    // Jetty 层不忙；RTSQ 层 head=7、tail=0、pending=7，先进入满队列等待。
    ledger->rtsqHeadSeq.store(7, std::memory_order_release);
    ledger->ascHeadCursor.store(7, std::memory_order_release);
    rtsq.sqHead = 7;
    rtsq.sqTail = 0;
    rtsq.pendingSqeCnt = 7;
    // 硬件刷新仍返回旧槽 7，确保本用例只由 hcomm 回调跨边界推进到 8。
    g_injectedHeads.clear();
    g_headQueryCount = 0;
    g_injectedHeads.push_back(7);
    g_injectedSharedHead.store(7, std::memory_order_release);
    g_useSharedHead = true;

    const auto callback = g_stubCapturedCallback;
    const uint64_t handle = ThreadHandleOf(thread_);
    std::thread advancer([callback, handle, injectedHead = &g_injectedSharedHead]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        // hcomm 提供展开 head：8 对应硬件槽 0，跨 depth 边界是一步有效前进。
        injectedHead->store(0, std::memory_order_release);
        callback(handle, 8);
    });
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_SUCCESS);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    advancer.join();
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 50);
    EXPECT_EQ(ledger->rtsqHeadSeq.load(), 8U);
    EXPECT_EQ(rtsq.sqHead, 0U);
}

// ===== 6d. refresh 路径同样接受硬件 head 从槽 7 回绕到槽 0 =====
TEST_F(AsccommTakeoverTest, RefreshRtsqHeadAcceptsWrapAcrossDepth)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    (void)PrepareDomain();
    auto& rtsq = rtsq_.contextInfo.rtsqContext;
    auto& jfs = sq_.contextInfo.ubJfs;
    ledger->rtsqHeadSeq.store(7, std::memory_order_release);
    rtsq.sqHead = 7;
    rtsq.sqTail = 0;
    rtsq.pendingSqeCnt = 7;

    //下一次硬件查询返回槽 0；从当前展开序列 7 推导出序列 8。
    g_injectedHeads.clear();
    g_headQueryCount = 0;
    g_injectedHeads.push_back(0);
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_SUCCESS);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 0);
    EXPECT_EQ(ledger->rtsqHeadSeq.load(), 8U);
    EXPECT_EQ(rtsq.sqHead, 0U);
}

// ===== 7. 超时 → errorState 置位后拒绝 =====
TEST_F(AsccommTakeoverTest, WaitSpaceTimeoutSetsErrorAndRejects)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    (void)PrepareDomain();

    asccomm_set_sq_full_timeout(1);
    auto& jfs = sq_.contextInfo.ubJfs;
    // Jetty 层满：PI=3、CI=0、depth=4、再要 2 个 WQE。
    jfs.sqHead = 3;
    jfs.sqTail = 0;
    ledger->ascHeadCursor.store(0, std::memory_order_release);

    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 2), ASCCOMM_E_TIMEOUT);
    EXPECT_EQ(ledger->errorState.load(), -1);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
}

// ===== 7b. 提交记录环满无消费者 → 1856s 超时语义（此处注入 1s）→ poison，门铃不发送 =====
TEST_F(AsccommTakeoverTest, SubmittedRingFullTimesOutAndPoisons)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    (void)PrepareDomain();
    asccomm_set_sq_full_timeout(1);

    // 直接构造环满：head=0、tail=depth-1 → nextTail==head。
    ledger->dbSendHead.store(0, std::memory_order_release);
    ledger->dbSendTail.store(ledger->dbSendDepth - 1U, std::memory_order_release);
    auto& jfs = sq_.contextInfo.ubJfs;

    EXPECT_EQ(asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 1), ASCCOMM_E_TIMEOUT);
    EXPECT_EQ(ledger->errorState.load(), -1);
    // 失败发生在记账写入前（hcomm CheckLaunchTaskStatus 抛错语义）。
    EXPECT_EQ(ledger->dbSendTail.load(), ledger->dbSendDepth - 1U);
}

// ===== 7c. 线上形态：depth=2049，dbSendDepth=16392；head 停摆时持续提交逼近满环 =====
// 每次提交前模拟批次已发射：pending=0、tail 逐槽前进，RTSQ 层保持空。CI 因无回调
// 停在 0，PI 只要不触发 Jetty 判满即可；记录环在 depth*8-1 条后进入满等待。
TEST_F(AsccommTakeoverTest, SubmittedFillsDepthMultipleRingBeforeTimeoutWhenHeadStalls)
{
    rtsq_.contextInfo.rtsqContext.sqDepth = 2049U;
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& rtsq = rtsq_.contextInfo.rtsqContext;
    auto& jfs = sq_.contextInfo.ubJfs;
    g_stubCapturedCallback(ThreadHandleOf(thread_), 0); // 建域

    const uint32_t dbSendDepth = rtsq.sqDepth * 8U;
    ASSERT_EQ(ledger->dbSendDepth, dbSendDepth);
    SqFullTimeoutGuard timeoutGuard(1);
    const uint32_t submittedBeforeFull = dbSendDepth - 1U;
    for (uint32_t index = 0; index < submittedBeforeFull; ++index) {
        rtsq.pendingSqeCnt = 0;
        rtsq.sqTail = index % rtsq.sqDepth;
        jfs.sqHead = static_cast<uint16_t>(index);
        ASSERT_EQ(
            asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, static_cast<uint16_t>(index)), ASCCOMM_SUCCESS)
            << index;
    }
    EXPECT_EQ(ledger->dbSendTail.load(), submittedBeforeFull);
    EXPECT_EQ(ledger->dbSendHead.load(), 0U);

    rtsq.pendingSqeCnt = 0;
    rtsq.sqTail = submittedBeforeFull % rtsq.sqDepth;
    jfs.sqHead = static_cast<uint16_t>(submittedBeforeFull);
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(
        asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, static_cast<uint16_t>(submittedBeforeFull)),
        ASCCOMM_E_TIMEOUT);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 900);
    EXPECT_EQ(ledger->dbSendTail.load(), submittedBeforeFull);
    EXPECT_EQ(ledger->errorState.load(), -1);
}

// ===== 8. 错误粘性：置错后 ensure 不得重建复活上下文 =====
TEST_F(AsccommTakeoverTest, ErrorStateIsStickyAcrossEnsure)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    g_stubCapturedCallback(
        ThreadHandleOf(thread_), Asc::WrapAdd(100U, ledger->wrapMax / 2U, ledger->wrapMax)); // 半域 → 置毒
    EXPECT_EQ(ledger->errorState.load(), -1);

    const uint32_t registerCallsBefore = g_stubRegisterCalls;
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(g_stubRegisterCalls, registerCallsBefore);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);

    auto& jfs = sq_.contextInfo.ubJfs;

    // 毒性只影响出错上下文：不同 (dev,sq) 的全新上下文仍可正常接管
    HcommThreadEntity freshThread{};
    HcommThreadSqContext freshRtsq{};
    ChannelEntity freshChannel{};
    SqContext freshSq{};
    freshThread.sqContextAddr = &freshRtsq;
    freshRtsq.type = HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ;
    auto& freshCtx = freshRtsq.contextInfo.rtsqContext;
    freshCtx.streamId = 6;
    freshCtx.sqId = 67;
    freshCtx.sqDepth = kTakeoverSqDepth;
    freshCtx.sqBaseAddr = g_injectedBase;
    freshChannel.protocol = COMM_PROTOCOL_UBC_CTP;
    freshChannel.sqNum = 1;
    freshChannel.sqContextAddr = &freshSq;
    freshSq.type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
    auto& freshJfs = freshSq.contextInfo.ubJfs;
    freshJfs.jfsID = 0x1234;
    freshJfs.sqDepth = kSqDepth;
    freshJfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
    g_injectedHeads.clear();
    g_injectedTails.clear();
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(freshThread, freshChannel), Asc::RtsqTakeoverMode::ACTIVE);
}

TEST_F(AsccommTransportTest, BinaryTemplateOwnerUsesStartingSlotAcrossLaps)
{
    constexpr uint32_t depth = 8;
    alignas(8) uint8_t queue[depth * 64] = {};
    Asc::UbConnLiteParam param{};
    param.sqVa = reinterpret_cast<uint64_t>(queue);
    param.sqDepth = depth;
    Asc::UbConnLite connection;
    connection.import_context(param);
    for (const uint32_t length : {64U, 128U}) {
        for (const uint32_t pi : {5U, 7U, 13U, 15U, 23U, 65535U}) {
            alignas(8) uint8_t bytes[128] = {};
            connection.import_queue_state(pi);
            connection.publish_template(bytes, length);
            const auto* wqe = reinterpret_cast<const Asc::UdmaSqeCommon*>(queue + (pi % depth) * 64);
            EXPECT_EQ(wqe->owner, pi % depth == depth - 1 ? 1U : 0U);
            uint32_t nextPi = 0;
            connection.export_queue_state(nextPi);
            EXPECT_EQ(nextPi, static_cast<uint16_t>(pi + length / 64));
        }
    }
}

// ===== 9. 混装回退：符号缺失 → LEGACY 模式（走旧 u16 判据路径）=====
TEST_F(AsccommTakeoverTest, MissingSymbolsFallsBackToLegacy)
{
    InjectMissingSymbols();
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::LEGACY);
    EXPECT_EQ(g_stubRegisterCalls, 0U);
    auto& jfs = sq_.contextInfo.ubJfs;
    jfs.sqHead = 0;
    jfs.sqTail = 0;
}

// ===== 10. 注册失败（未停稳 HCCL_E_UNAVAIL）→ 拒绝提交 =====
TEST_F(AsccommTakeoverTest, RegisterUnavailRejectsSubmission)
{
    g_stubRegisterResult = 7;
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
}

// ===== 11. 暂存 SQE 未发射但硬件已停稳：允许注册，anchor 对齐硬件 tail =====
TEST_F(AsccommTakeoverTest, EnsureAllowsStagedSqeWhenHardwareQuiescent)
{
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 1;
    g_injectedHeads = {0};
    g_injectedTails = {0};

    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 0U);
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 0U);
}

// ===== 12. 在途等待网格 SQE（非门铃）可安全退休：注册并 anchor 到 hwTail =====
TEST_F(AsccommTakeoverTest, EnsureAllowsInflightWaitGridSqe)
{
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 1;
    memset(sqeMemory_.data(), 0, sqeMemory_.size()); // slot 0 非 UBDMA doorbell
    g_injectedHeads = {0};
    g_injectedTails = {1};

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 0U); // 绝对 head = tail(1) - inflight(1)
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 1U);
    EXPECT_EQ(ledger->submittedTailAbs, 1U);
}

// ===== 13. 硬件空队列（hwHead==hwTail）注册，anchor 对齐 hwTail =====
TEST_F(AsccommTakeoverTest, EnsureRegistersWhenHardwareQueueEmpty)
{
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    g_injectedHeads = {1};
    g_injectedTails = {1};

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 1U);
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 1U);
}

// ===== 13b. 直接共享绝对 head：注册后的首个回调建立任意绝对域，多域互不重算 =====
TEST_F(AsccommTakeoverTest, SharedAbsoluteHeadUsesForeignDomainWithoutTranslation)
{
    TakeoverPeer peer(g_injectedBase, 79, 0x6789);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(peer.thread, peer.channel), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger1 = ledger_for_test(thread_);
    auto* ledger2 = ledger_for_test(peer.thread);
    ASSERT_NE(ledger1, nullptr);
    ASSERT_NE(ledger2, nullptr);
    auto& jfs1 = sq_.contextInfo.ubJfs;
    auto& jfs2 = peer.sq.contextInfo.ubJfs;

    // 两个进程内账本落在不同绝对域，不再映射到注册时 tail。
    const uint32_t domain1 = 12345U;
    const uint32_t domain2 = 54321U;
    ASSERT_TRUE(InvokeStubCallback(ThreadHandleOf(thread_), domain1));
    ASSERT_TRUE(InvokeStubCallback(ThreadHandleOf(peer.thread), domain2));
    AppendRecord(*ledger1, domain1 + 1, 0, 3, jfs1);
    AppendRecord(*ledger2, domain2 + 1, 0, 9, jfs2);

    ASSERT_TRUE(InvokeStubCallback(ThreadHandleOf(thread_), domain1 + 2));
    ASSERT_TRUE(InvokeStubCallback(ThreadHandleOf(peer.thread), domain2 + 2));
    EXPECT_EQ(ledger1->ascHeadCursor.load(), domain1 + 2U);
    EXPECT_EQ(ledger2->ascHeadCursor.load(), domain2 + 2U);
    EXPECT_EQ(jfs1.sqTail, 3U);
    EXPECT_EQ(jfs2.sqTail, 9U);
}

// ===== 13c. 万轮消费：跨 wrapMax 回绕仍不丢圈，CI 与本地 head 镜像保持同步 =====
TEST_F(AsccommTakeoverTest, TenThousandRoundsAcrossWrapDomain)
{
    const uint32_t depth = kTakeoverSqDepth;
    const uint32_t wrapMax = (UINT32_MAX / depth) * depth - depth;
    // 共享绝对 head 已经处于 wrapMax 附近的公共域；注册门禁只看到槽位。
    uint32_t head = wrapMax - 3U;
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& jfs = sq_.contextInfo.ubJfs;

    // 注册时已由共享 tail 建立绝对域（测试中直接置于 wrapMax 附近）；回调不再重锚。
    ledger->ascHeadCursor.store(head, std::memory_order_release);
    ledger->rtsqHeadSeq.store(head, std::memory_order_release);
    ASSERT_TRUE(InvokeStubCallback(ThreadHandleOf(thread_), head));
    uint16_t seq = 0;
    uint16_t ci = 0;
    for (uint32_t round = 0; round < 10000U; ++round) {
        const uint32_t recordHead = Asc::WrapAdd(head, 1U, wrapMax);
        jfs.sqHead = static_cast<uint16_t>(ci + 1U);
        AppendRecord(*ledger, recordHead, seq, static_cast<uint16_t>(ci + 1U), jfs);
        ++seq;
        ++ci;
        head = recordHead;
        ASSERT_TRUE(InvokeStubCallback(ThreadHandleOf(thread_), head));
        ASSERT_EQ(ledger->ascHeadCursor.load(), head);
    }
    EXPECT_EQ(jfs.sqTail, 9999U);
    EXPECT_EQ(ledger->dbSendTail.load(), 10000U % ledger->dbSendDepth);
    // dbSendDepth=64：万轮跨过记录环三次，head/tail 回到相同位置且 15 条在途。
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqHead, head % depth);
}

// ===== 14. ensure 复用现有账本：不得重建导致建域状态/在途记录丢失 =====
// ===== 13d. 注册时保留与硬件槽位一致的共享绝对 tail =====
TEST_F(AsccommTakeoverTest, EnsureKeepsConsistentSharedTotal)
{
    const uint32_t total = 1000U;
    rtsq_.contextInfo.rtsqContext.sqTotalTail = total;
    g_injectedHeads = {total % kTakeoverSqDepth};
    g_injectedTails = {total % kTakeoverSqDepth};

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqTotalTail, total);
}

// ===== 13e. 注册时共享 tail 与硬件槽位失配才做非破坏性锚定 =====
TEST_F(AsccommTakeoverTest, EnsureAnchorsInconsistentSharedTotal)
{
    rtsq_.contextInfo.rtsqContext.sqTotalTail = 1000U; // 环位 0，与硬件槽位 3 失配
    g_injectedHeads = {3U};
    g_injectedTails = {3U};

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqTotalTail, 3U);
}

TEST_F(AsccommTakeoverTest, EnsureReusesLedgerAndKeepsDomain)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 300); // 建域
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    const uint32_t registerCalls = g_stubRegisterCalls;

    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(ledger_for_test(thread_), ledger);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 300U);
    EXPECT_EQ(g_stubRegisterCalls, registerCalls);
}

// ===== 15. 提交后落位预测：门铃 slot=0，回调消费后 CI 推进到 PI =====
TEST_F(AsccommTakeoverTest, SubmitRecordsDoorbellSlot)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 建域

    // 门铃发射前记账：tail=0、pending=0 → 该门铃落位 slot 0；随后模拟发射完成。
    // 提交域必须与首个回调建立的共享绝对域一致，不能从 0 重新构造。
    rtsq_.contextInfo.rtsqContext.sqTail = 100 % kTakeoverSqDepth;
    rtsq_.contextInfo.rtsqContext.sqTotalTail = 100; // published tail owned by the publish path
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 0;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 3);
    jfs.sqHead = 3;
    rtsq_.contextInfo.rtsqContext.sqTail = 101 % kTakeoverSqDepth;

    ASSERT_EQ(ledger->dbSendTail.load(), 1U);
    EXPECT_EQ(ledger->dbSendSlots[0].wrapSlotIdx, 100U);
    EXPECT_EQ(ledger->dbSendSlots[0].seqIdx, 0U);
    EXPECT_EQ(ledger->dbSendSlots[0].piValue, 3U);
    EXPECT_EQ(ledger->dbSendSlots[0].jfs, &jfs);
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 101U);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqTotalTail, 100U);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 101); // 共享绝对 head 推进到 101
    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(ledger->dbSendHead.load(), 1U);
}

// ===== 16. 批量暂存：每条门铃按 pendingSqeCnt 预测落位，发射后重锚 =====
TEST_F(AsccommTakeoverTest, SubmitRecordsBatchedDoorbellSlots)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 建域

    // 同一批两条门铃：首个回调已建立绝对域 100，pending=0/1 预测落位 100/101。
    rtsq_.contextInfo.rtsqContext.sqTail = 100 % kTakeoverSqDepth;
    rtsq_.contextInfo.rtsqContext.sqTotalTail = 100; // published tail owned by the publish path
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 0;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 3);
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 1;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 5);
    ASSERT_EQ(ledger->dbSendTail.load(), 2U);
    EXPECT_EQ(ledger->dbSendSlots[0].wrapSlotIdx, 100U);
    EXPECT_EQ(ledger->dbSendSlots[1].wrapSlotIdx, 101U);

    // 批次发射后 tail=2（绝对 102），第三条门铃落位绝对 102。
    rtsq_.contextInfo.rtsqContext.sqTail = 102 % kTakeoverSqDepth;
    rtsq_.contextInfo.rtsqContext.sqTotalTail = 102;
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 0;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 7);
    ASSERT_EQ(ledger->dbSendTail.load(), 3U);
    EXPECT_EQ(ledger->dbSendSlots[2].wrapSlotIdx, 102U);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqTotalTail, 102U);
}

// ===== 16b. direct 编译回放按已发布 tail + 槽位偏移显式记账 =====
TEST_F(AsccommTakeoverTest, RecordAtUsesPublishedTailAndOffset)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& jfs = sq_.contextInfo.ubJfs;
    auto& rtsq = rtsq_.contextInfo.rtsqContext;
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 建域
    rtsq.sqTail = 100 % kTakeoverSqDepth;
    rtsq.sqTotalTail = 100;

    ASSERT_EQ(asccomm_rtsq_takeover_record_at(thread_, channel_, jfs, 9, 3U), ASCCOMM_SUCCESS);
    ASSERT_EQ(ledger->dbSendTail.load(), 1U);
    EXPECT_EQ(ledger->dbSendSlots[0].wrapSlotIdx, 103U);
    EXPECT_EQ(ledger->dbSendSlots[0].piValue, 9U);
    EXPECT_EQ(ledger->dbSendSlots[0].jfs, &jfs);
    EXPECT_EQ(rtsq.sqTotalTail, 100U); // publish path owns the absolute tail
}

// ===== 16c. direct 回放首个回调前也可记账：head 域在注册时已建立，无需 PRIMING =====
TEST_F(AsccommTakeoverTest, RecordAtWorksBeforeFirstCallback)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& jfs = sq_.contextInfo.ubJfs;
    EXPECT_EQ(asccomm_rtsq_takeover_record_at(thread_, channel_, jfs, 1, 0U), ASCCOMM_SUCCESS);
    EXPECT_EQ(ledger->dbSendTail.load(), 1U);
    EXPECT_EQ(ledger->dbSendSlots[0].wrapSlotIdx, 0U);
}

// ===== 16d. 已完成 watermark 落后于 PI 时仍可前向推进 CI =====
TEST_F(AsccommTakeoverTest, CompletedWatermarkRecoversFullQueue)
{
    Asc::SharedUbQueueBudget budget;
    budget.depth = 32768;
    ASSERT_TRUE(budget.Refresh(32778, 12));
    EXPECT_EQ(budget.used, 32766U);
    EXPECT_FALSE(budget.HasSpace(3));

    ASSERT_TRUE(budget.AdvanceCiForward(32772));
    EXPECT_EQ(budget.ci, 32772U);
    EXPECT_EQ(budget.used, 6U);
    EXPECT_TRUE(budget.HasSpace(3));
}

// ===== 17. 反向保护：硬件在途区间存在 UBDMA doorbell SQE（他方旧路径）时拒绝注册 =====
TEST_F(AsccommTakeoverTest, EnsureStillRejectsInflightDoorbellSqe)
{
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    memset(sqeMemory_.data(), 0, sqeMemory_.size());
    BuildUbDoorbellSqe(sqeMemory_.data(), 0x1234, 3, 0, 0);
    g_injectedHeads = {0};
    g_injectedTails = {1};

    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(g_stubRegisterCalls, 0U);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
}

TEST_F(AsccommTakeoverTest, ResetUnregistersCallbackOnce)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(g_stubUnregisterCalls, 0U);

    asccomm_rtsq_takeover_reset_for_test();
    EXPECT_EQ(g_stubUnregisterCalls, 1U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);

    asccomm_rtsq_takeover_reset_for_test();
    EXPECT_EQ(g_stubUnregisterCalls, 1U);
}

TEST_F(AsccommTakeoverTest, CallbackProcessesOnlyCurrentContext)
{
    ChannelEntity staleChannel{};
    SqContext staleSq{};
    HcommThreadSqContext staleRtsq{};
    staleChannel.protocol = COMM_PROTOCOL_UBC_CTP;
    staleChannel.sqNum = 1;
    staleChannel.sqContextAddr = &staleSq;
    staleSq.type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
    auto& staleJfs = staleSq.contextInfo.ubJfs;
    staleJfs.jfsID = 0x1234;
    staleJfs.sqDepth = kSqDepth;
    staleJfs.sqTail = 0;

    ThreadEntity staleThread{};
    staleThread.sqContextAddr = &staleRtsq;
    staleRtsq.type = HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ;
    staleRtsq.contextInfo.rtsqContext.sqBaseAddr = g_injectedBase;
    staleRtsq.contextInfo.rtsqContext.sqDepth = kTakeoverSqDepth;
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(staleThread, staleChannel), Asc::RtsqTakeoverMode::ACTIVE);

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* currentLedger = ledger_for_test(thread_);
    ASSERT_NE(currentLedger, nullptr);
    ASSERT_NE(g_stubCapturedCallback, nullptr);

    auto& jfs = sq_.contextInfo.ubJfs;
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 建域
    AppendRecord(*currentLedger, 100, 0, 3, jfs);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 101); // 消费绝对槽 101

    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(staleJfs.sqTail, 0U);
    EXPECT_EQ(currentLedger->ascHeadCursor.load(), 101U);
}

// ===== 18. 未注册 handle 的回调被忽略：map 查不到，不建域、不消费 =====
TEST_F(AsccommTakeoverTest, UnregisteredHandleCallbackIgnored)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& jfs = sq_.contextInfo.ubJfs;
    AppendRecord(*ledger, 0, 0, 3, jfs);

    asccomm_rtsq_takeover_poll_callback(0xDEADBEEFULL, 100); // 从未注册的 handle
    EXPECT_EQ(ledger->ascHeadCursor.load(), 0U);
    EXPECT_EQ(ledger->dbSendHead.load(), 0U);
    EXPECT_EQ(jfs.sqTail, 0U);
}

// ===== 19. T1/T2 各自账本隔离：T1 的 curHead 不影响 T2 的游标/CI =====
TEST_F(AsccommTakeoverTest, TwoHandlesKeepIndependentLedgers)
{
    TakeoverPeer peer(g_injectedBase, 77, 0x2233);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(peer.thread, peer.channel), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 2U);

    auto* ledger1 = ledger_for_test(thread_);
    auto* ledger2 = ledger_for_test(peer.thread);
    ASSERT_NE(ledger1, nullptr);
    ASSERT_NE(ledger2, nullptr);
    EXPECT_NE(ledger1, ledger2);

    auto& jfs1 = sq_.contextInfo.ubJfs;
    auto& jfs2 = peer.sq.contextInfo.ubJfs;
    const uint64_t handle1 = ThreadHandleOf(thread_);
    const uint64_t handle2 = ThreadHandleOf(peer.thread);
    ASSERT_TRUE(InvokeStubCallback(handle1, 1000)); // 建域
    ASSERT_TRUE(InvokeStubCallback(handle2, 5000)); // 建域
    AppendRecord(*ledger1, 1000, 0, 3, jfs1);
    AppendRecord(*ledger2, 5000, 0, 9, jfs2);

    asccomm_rtsq_takeover_poll_callback(handle1, 1001); // 只推进 T1
    EXPECT_EQ(ledger1->ascHeadCursor.load(), 1001U);
    EXPECT_EQ(jfs1.sqTail, 3U);
    EXPECT_EQ(ledger2->ascHeadCursor.load(), 5000U);
    EXPECT_EQ(ledger2->ascHeadCursor.load(), 5000U);
    EXPECT_EQ(jfs2.sqTail, 0U);

    asccomm_rtsq_takeover_poll_callback(handle2, 5001); // 再推进 T2
    EXPECT_EQ(ledger2->ascHeadCursor.load(), 5001U);
    EXPECT_EQ(jfs2.sqTail, 9U);
    EXPECT_EQ(ledger1->ascHeadCursor.load(), 1001U);
    EXPECT_EQ(jfs1.sqTail, 3U);
}

// ===== 20. 按 handle 注销（reset）后不再消费，且每个 handle 各注销一次 =====
TEST_F(AsccommTakeoverTest, UnregisterByHandleStopsConsumption)
{
    TakeoverPeer peer(g_injectedBase, 78, 0x3344);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(peer.thread, peer.channel), Asc::RtsqTakeoverMode::ACTIVE);
    const uint64_t handle1 = ThreadHandleOf(thread_);
    const uint64_t handle2 = ThreadHandleOf(peer.thread);
    ASSERT_TRUE(InvokeStubCallback(handle1, 100));
    ASSERT_TRUE(InvokeStubCallback(handle2, 200));
    const auto lateCallback = g_stubCapturedCallback;

    asccomm_rtsq_takeover_reset_for_test();
    EXPECT_EQ(g_stubUnregisterCountByHandle[handle1], 1U);
    EXPECT_EQ(g_stubUnregisterCountByHandle[handle2], 1U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);
    EXPECT_EQ(ledger_for_test(peer.thread), nullptr);

    // 注销后迟到的通知必须被忽略
    auto& jfs1 = sq_.contextInfo.ubJfs;
    auto& jfs2 = peer.sq.contextInfo.ubJfs;
    lateCallback(handle1, 101);
    lateCallback(handle2, 201);
    EXPECT_EQ(jfs1.sqTail, 0U);
    EXPECT_EQ(jfs2.sqTail, 0U);
}

// ===== 21. handle 复用/代次校验：同地址换 sqId 时重建账本并重新注册 =====
TEST_F(AsccommTakeoverTest, HandleReuseRebuildsLedgerForNewSq)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* oldLedger = ledger_for_test(thread_);
    ASSERT_NE(oldLedger, nullptr);
    EXPECT_EQ(oldLedger->sqId, 66U);
    const uint32_t oldGeneration = oldLedger->generation;

    rtsq_.contextInfo.rtsqContext.sqId = 67; // 实体地址复用，换到另一条 RTSQ
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* newLedger = ledger_for_test(thread_);
    ASSERT_NE(newLedger, nullptr);
    EXPECT_GT(newLedger->generation, oldGeneration); // 新代次，不是旧账本复用
    EXPECT_EQ(newLedger->sqId, 67U);
    EXPECT_EQ(g_stubRegisterHandles.size(), 2U);
    EXPECT_EQ(g_stubUnregisterCountByHandle[ThreadHandleOf(thread_)], 1U);
}

// ===== 22. ensure 注册失败回滚 map，之后可重新注册 =====
TEST_F(AsccommTakeoverTest, RegisterFailureRollsBackLedger)
{
    g_stubRegisterResult = 7;
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);

    // 注册失败后该 handle 无账本，迟到回调被忽略
    asccomm_rtsq_takeover_poll_callback(ThreadHandleOf(thread_), 100);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);

    // 清掉失败后可重新注册（回滚没有留下脏账本/占位）
    g_stubRegisterResult = 0;
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_NE(ledger_for_test(thread_), nullptr);
    EXPECT_EQ(g_stubRegisterCalls, 2U);
}

// ===== 23. 重复 ensure 幂等：同一 handle 只注册一次 =====
TEST_F(AsccommTakeoverTest, RepeatedEnsureRegistersOnce)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(ledger_for_test(thread_), ledger);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    EXPECT_EQ(g_stubRegisterHandles.size(), 1U);
}

// ===== 24. u64 回绕域：depth=256/1024 时 wrapMax 边界不得溢出（旧 u32 偏差 2*depth） =====
TEST(AsccommSeqDomainTest, RtsqSeqDistanceUsesWideDomain)
{
    for (const uint32_t depth : {256U, 1024U}) {
        const uint32_t wrapMax = (UINT32_MAX / depth) * depth - depth;
        EXPECT_EQ(Asc::RtsqSeqDistance(wrapMax - 1U, 0U, wrapMax), wrapMax - 1U);
        EXPECT_EQ(Asc::RtsqSeqDistance(0U, wrapMax - 1U, wrapMax), 1U);
        EXPECT_EQ(Asc::RtsqSeqDistance(wrapMax / 2U, 0U, wrapMax), wrapMax / 2U);
        EXPECT_EQ(Asc::WrapAdd(wrapMax - 1U, 1U, wrapMax), 0U);
        EXPECT_EQ(Asc::WrapAdd(wrapMax - 1U, depth + 1U, wrapMax), depth);
    }
}

// ===== 25. per-jetty 乱序互不阻塞：一个 jetty 的 seq 缺口不阻塞另一 jetty 的 CI =====
TEST_F(AsccommTakeoverTest, PerJettyOutOfOrderDoesNotBlockOtherJetty)
{
    std::array<SqContext, 2> sqs{};
    ChannelEntity channel{};
    channel.protocol = COMM_PROTOCOL_UBC_CTP;
    channel.sqNum = 2;
    channel.sqContextAddr = sqs.data();
    for (uint32_t index = 0; index < 2; ++index) {
        sqs[index].type = HCOMM_SQ_CONTEXT_TYPE_UB_JFS;
        auto& jfs = sqs[index].contextInfo.ubJfs;
        jfs.jfsID = 0x500U + index;
        jfs.sqDepth = kSqDepth;
        jfs.sqVa = reinterpret_cast<uint64_t>(sqMemory_.data());
        jfs.sqHead = 9;
        jfs.sqTail = 0;
    }

    HcommThreadEntity thread{};
    HcommThreadSqContext rtsq{};
    thread.sqContextAddr = &rtsq;
    rtsq.type = HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ;
    auto& rtsqCtx = rtsq.contextInfo.rtsqContext;
    rtsqCtx.streamId = 8;
    rtsqCtx.sqId = 88;
    rtsqCtx.sqDepth = kTakeoverSqDepth;
    rtsqCtx.sqBaseAddr = g_injectedBase;
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread, channel), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread);
    ASSERT_NE(ledger, nullptr);

    auto& jfs0 = sqs[0].contextInfo.ubJfs;
    auto& jfs1 = sqs[1].contextInfo.ubJfs;
    auto* jetty0 = find_jetty_ledger(*ledger, &jfs0);
    auto* jetty1 = find_jetty_ledger(*ledger, &jfs1);
    ASSERT_NE(jetty0, nullptr);
    ASSERT_NE(jetty1, nullptr);
    EXPECT_NE(jetty0, jetty1);

    AscDbSendSlot seq1{}; // jetty0 的未来完成：seq1 先到
    seq1.seqIdx = 1;
    seq1.piValue = 7;
    seq1.jfs = &jfs0;
    AscDbSendSlot peer0{}; // jetty1 的头完成
    peer0.seqIdx = 0;
    peer0.piValue = 5;
    peer0.jfs = &jfs1;
    AscDbSendSlot seq0{}; // jetty0 的缺口
    seq0.seqIdx = 0;
    seq0.piValue = 3;
    seq0.jfs = &jfs0;

    apply_completed_ci(*ledger, seq1);
    EXPECT_EQ(jfs0.sqTail, 0U);
    EXPECT_EQ(jetty0->outOfOrderCis.size(), 1U);

    apply_completed_ci(*ledger, peer0); // 另一 jetty 不受 jetty0 缺口影响
    EXPECT_EQ(jfs1.sqTail, 5U);
    EXPECT_EQ(jetty1->dbDoneSeq, 1U);
    EXPECT_EQ(jfs0.sqTail, 0U);

    apply_completed_ci(*ledger, seq0); // 缺口补齐后 jetty0 追平
    EXPECT_EQ(jfs0.sqTail, 7U);
    EXPECT_EQ(jetty0->outOfOrderCis.size(), 0U);
    EXPECT_EQ(jetty0->dbDoneSeq, 2U);
}

TEST(SharedTail, PublishAdvancesAbsoluteTailOnlyOnSuccess)
{
    struct Queue {
        uint32_t sqTail;
        uint32_t sqTotalTail;
        uint32_t sqDepth;
    };
    Queue ok{5, 13, 8};
    EXPECT_EQ(AsccommSharedTail::Publish(ok, 7, []() { return 0; }), 0);
    EXPECT_EQ(ok.sqTail, 7U);
    EXPECT_EQ(ok.sqTotalTail, 15U); // published tail advanced by the same forward delta

    Queue failed{5, 13, 8};
    EXPECT_EQ(AsccommSharedTail::Publish(failed, 7, []() { return -1; }), -1);
    EXPECT_EQ(failed.sqTail, 5U);
    EXPECT_EQ(failed.sqTotalTail, 13U);
}

// ===== 26. 快恢退役：注销回调、丢弃旧代账本（含未消费门铃记录）并清除毒标记，之后重新注册建域 =====
TEST_F(AsccommTakeoverTest, RetireDropsLedgerClearsPoisonAndRebuilds)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto& oldLedger = PrepareDomain();
    const uint32_t oldGeneration = oldLedger.generation;
    const uint64_t handle = ThreadHandleOf(thread_);
    for (uint32_t step = 1; step <= 14U; ++step) {
        asccomm_rtsq_takeover_poll_callback(handle, step * 7U); // 旧代正常推进到 98
    }
    EXPECT_EQ(oldLedger.ascHeadCursor.load(), 98U);
    AppendRecord(oldLedger, 99U, 0U, 3U, sq_.contextInfo.ubJfs); // 在飞门铃：已提交未完成
    EXPECT_EQ(oldLedger.dbSendTail.load(), 1U);

    // 快恢后 hcomm 的展开 head 重新锚定到小值，与旧账本的绝对 head 锚点形成半域以上的前向距离，
    // 被判为不可信并置毒
    asccomm_rtsq_takeover_poll_callback(handle, 1U);
    EXPECT_EQ(oldLedger.errorState.load(), -1);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);

    ThreadHandle handles[] = {handle, 0U, 0xDEADBEEFULL};
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 3U), static_cast<int32_t>(ASCCOMM_SUCCESS));
    EXPECT_EQ(g_stubUnregisterCountByHandle[handle], 1U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);
    asccomm_rtsq_takeover_poll_callback(handle, 2U); // 退役后的迟到通知被忽略

    // 退役后按首次注册重建：新账本无旧代残留并重新 PRIMING，毒标记已清除
    sq_.contextInfo.ubJfs.sqHead = 0; // 通道实体已刷新，PI/CI 重新开始
    sq_.contextInfo.ubJfs.sqTail = 0;
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* newLedger = ledger_for_test(thread_);
    ASSERT_NE(newLedger, nullptr);
    EXPECT_GT(newLedger->generation, oldGeneration);
    EXPECT_EQ(newLedger->dbSendHead.load(), 0U);
    EXPECT_EQ(newLedger->dbSendTail.load(), 0U);
    EXPECT_EQ(newLedger->jettyLedgers.entries[0].dbSendSeq, 0U);
    EXPECT_EQ(newLedger->phaseSubmittedSeq.load(), 0U); // 提交锚点回到硬件 tail，无旧代残留
    EXPECT_EQ(g_stubRegisterCalls, 2U);

    // 重新建域后，hcomm 新域的小幅推进被正常消费，不再触发置毒
    asccomm_rtsq_takeover_poll_callback(handle, 0U);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1U), ASCCOMM_SUCCESS);
    asccomm_rtsq_takeover_poll_callback(handle, 2U);
    EXPECT_EQ(newLedger->errorState.load(), 0);
    EXPECT_EQ(newLedger->ascHeadCursor.load(), 2U);
}

// ===== 27. 快恢退役只作用于传入的线程句柄，不影响其他线程的账本 =====
TEST_F(AsccommTakeoverTest, RetireOnlyAffectsGivenThreads)
{
    TakeoverPeer peer(g_injectedBase, 77U, 0x4444U);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(peer.thread, peer.channel), Asc::RtsqTakeoverMode::ACTIVE);
    auto* peerLedger = ledger_for_test(peer.thread);
    ASSERT_NE(peerLedger, nullptr);

    ThreadHandle handle = ThreadHandleOf(thread_);
    EXPECT_EQ(asccomm_rtsq_takeover_retire(&handle, 1U), static_cast<int32_t>(ASCCOMM_SUCCESS));
    EXPECT_EQ(ledger_for_test(thread_), nullptr);
    EXPECT_EQ(ledger_for_test(peer.thread), peerLedger);
    EXPECT_EQ(g_stubUnregisterCountByHandle[ThreadHandleOf(peer.thread)], 0U);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(peer.thread, peer.channel), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 2U);
}

// ===== 28. 退役未接管的句柄为空操作，非法入参返回参数错误 =====
TEST_F(AsccommTakeoverTest, RetireWithoutLedgerIsNoop)
{
    ThreadHandle handle = ThreadHandleOf(thread_);
    EXPECT_EQ(asccomm_rtsq_takeover_retire(&handle, 1U), static_cast<int32_t>(ASCCOMM_SUCCESS));
    EXPECT_EQ(g_stubUnregisterCalls, 0U);
    EXPECT_EQ(asccomm_rtsq_takeover_retire(nullptr, 1U), static_cast<int32_t>(ASCCOMM_E_PARA));
    EXPECT_EQ(asccomm_rtsq_takeover_retire(&handle, 0U), static_cast<int32_t>(ASCCOMM_E_PARA));
}

// ===== 29. 注销回调不可用时拒绝退役：账本与 hcomm 侧注册关系保持不变 =====
TEST_F(AsccommTakeoverTest, RetireRefusedWhenUnregisterUnavailable)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    const uint64_t handle = ThreadHandleOf(thread_);

    const auto savedUnregister = g_unregisterCallback;
    g_unregisterCallback = nullptr;
    ThreadHandle handles[] = {handle};
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 1U), static_cast<int32_t>(ASCCOMM_E_UNAVAIL));
    g_unregisterCallback = savedUnregister;

    EXPECT_EQ(ledger_for_test(thread_), ledger);
    EXPECT_EQ(g_stubUnregisterCalls, 0U);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
}

// ===== 30. 在途回调与退役并发：hcomm 注销不是回调屏障，退役清除的毒标记不能被整圈判定写回 =====
TEST_F(AsccommTakeoverTest, RetireDuringInflightCallbackDoesNotResurrectPoison)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    (void)PrepareDomain();
    const uint64_t handle = ThreadHandleOf(thread_);
    for (uint32_t step = 1; step <= 14U; ++step) {
        asccomm_rtsq_takeover_poll_callback(handle, step * 7U); // 旧代正常推进到 98
    }

    // 回调通过 errorState 门禁后停在副作用之前，期间执行退役，再放行其走到整圈判定
    std::thread callbackThread = ParkCallbackAtCheckpoint(handle, 1U);
    ThreadHandle handles[] = {handle};
    const int32_t retireRet = asccomm_rtsq_takeover_retire(handles, 1U);
    g_checkpointRelease.store(true, std::memory_order_release);
    callbackThread.join();
    g_pollCheckpointForTest = nullptr;
    ASSERT_EQ(retireRet, static_cast<int32_t>(ASCCOMM_SUCCESS));

    // 整圈回调被丢弃：毒标记未复活，账本可按首次注册重建
    sq_.contextInfo.ubJfs.sqHead = 0;
    sq_.contextInfo.ubJfs.sqTail = 0;
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 2U);
}

// ===== 31. 在途回调与退役并发（正常推进）：旧回调不得改写复位后的镜像与 CI =====
TEST_F(AsccommTakeoverTest, RetireDuringInflightNormalAdvanceKeepsResetState)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto& ledger = PrepareDomain();
    auto& rtsq = rtsq_.contextInfo.rtsqContext;
    auto& jfs = sq_.contextInfo.ubJfs;
    // 旧代门铃记录落在槽 0：正常推进到 1 时会消费它并写 head 镜像。
    AppendRecord(ledger, 0, 0, 3, jfs);
    const uint64_t handle = ThreadHandleOf(thread_);

    // 回调通过 errorState 门禁后停住，期间退役
    std::thread callbackThread = ParkCallbackAtCheckpoint(handle, 1U);
    ThreadHandle handles[] = {handle};
    const int32_t retireRet = asccomm_rtsq_takeover_retire(handles, 1U);
    // 模拟快恢后的实体现场：head 镜像归零，新一代 PI=5、CI=2。
    rtsq.sqHead = 0;
    jfs.sqHead = 5;
    jfs.sqTail = 2;
    g_checkpointRelease.store(true, std::memory_order_release);
    callbackThread.join();
    g_pollCheckpointForTest = nullptr;
    ASSERT_EQ(retireRet, static_cast<int32_t>(ASCCOMM_SUCCESS));

    // 旧回调被丢弃：镜像与 CI 保持复位值
    EXPECT_EQ(rtsq.sqHead, 0U);
    EXPECT_EQ(jfs.sqTail, 2U);
}

// ===== 32. 注销调用失败：退役报错并保留待注销状态，重试后两侧一致 =====
TEST_F(AsccommTakeoverTest, RetireReportsUnregisterFailureAndRetries)
{
    TakeoverPeer peer(g_injectedBase, 77U, 0x5555U);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(peer.thread, peer.channel), Asc::RtsqTakeoverMode::ACTIVE);
    const uint64_t handle = ThreadHandleOf(thread_);
    const uint64_t peerHandle = ThreadHandleOf(peer.thread);
    ThreadHandle handles[] = {handle, peerHandle};
    ASSERT_EQ(g_stubCallbacks.count(handle), 1U);
    ASSERT_EQ(g_stubCallbacks.count(peerHandle), 1U);

    // 首个句柄注销失败一次：其回调仍在，另一个句柄正常注销
    g_stubUnregisterFailures[handle] = 1;
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 2U), static_cast<int32_t>(ASCCOMM_E_UNAVAIL));
    EXPECT_EQ(g_stubCallbacks.count(handle), 1U);
    EXPECT_EQ(g_stubCallbacks.count(peerHandle), 0U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);
    EXPECT_EQ(ledger_for_test(peer.thread), nullptr);

    // 待注销状态下注销接口不可用，仍须拒绝退役
    const auto savedUnregister = g_unregisterCallback;
    g_unregisterCallback = nullptr;
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 2U), static_cast<int32_t>(ASCCOMM_E_UNAVAIL));
    g_unregisterCallback = savedUnregister;

    // 重试后两侧一致，可重新接管
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 2U), static_cast<int32_t>(ASCCOMM_SUCCESS));
    EXPECT_EQ(g_stubCallbacks.count(handle), 0U);
    EXPECT_EQ(g_stubUnregisterCountByHandle[handle], 2U);
    EXPECT_EQ(g_stubUnregisterCountByHandle[peerHandle], 1U);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(peer.thread, peer.channel), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 4U);
}

// ===== 33. 注销失败的待注销态阻塞重建，重试退役成功后才恢复首次注册 =====
TEST_F(AsccommTakeoverTest, RetireFailureBlocksEnsureUntilRetrySucceeds)
{
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    const uint64_t handle = ThreadHandleOf(thread_);
    ThreadHandle handles[] = {handle};

    g_stubUnregisterFailures[handle] = 1;
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 1U), static_cast<int32_t>(ASCCOMM_E_UNAVAIL));
    EXPECT_EQ(g_stubCallbacks.count(handle), 1U);

    // 待注销态下 hcomm 侧仍残留注册，不得重建账本重复 Register
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);

    // 重试注销成功后解除待注销态，ensure 按首次注册重建
    EXPECT_EQ(asccomm_rtsq_takeover_retire(handles, 1U), static_cast<int32_t>(ASCCOMM_SUCCESS));
    EXPECT_EQ(g_stubCallbacks.count(handle), 0U);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 2U);
    EXPECT_NE(ledger_for_test(thread_), nullptr);
}
