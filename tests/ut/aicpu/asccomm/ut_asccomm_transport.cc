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
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "gtest/gtest.h"

// 驱动类型先于实现 include（桩签名依赖；halSqCqQueryInfo/drvError_t 来源）
#include "ascend_hal.h"
#include "asccomm_runtime.h"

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
thread_local uint32_t g_injectedDepth = kTakeoverSqDepth;
thread_local uint64_t g_injectedBase = 0;
thread_local std::vector<uint32_t> g_injectedHeads;
thread_local std::vector<uint32_t> g_injectedTails;
thread_local std::atomic<uint32_t> g_injectedSharedHead{0};
thread_local bool g_useSharedHead = false;
thread_local size_t g_headQueryCount = 0;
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
    g_stubCallbacks.erase(threadHandle);
    g_stubUnregisterHandles.push_back(threadHandle);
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

bool HcclCheckLogLevel(int, int) { return false; }

bool IsErrorToWarn() { return false; }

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
    g_injectedHeads.clear();
    g_injectedTails.clear();
    g_injectedSharedHead.store(0, std::memory_order_release);
    g_useSharedHead = false;
    g_headQueryCount = 0;
    g_tailQueryCount = 0;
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
    asccomm_rtsq_takeover_reset_for_test();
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

    // 让账本跳过 PRIMING（模拟 hcomm 已送过首回调），保持 anchor 在 headBaseSeq=0。
    Asc::RtsqTakeoverLedger& PrepareDomain()
    {
        auto* ledger = ledger_for_test(thread_);
        EXPECT_NE(ledger, nullptr);
        ledger->firstHcommHead = 0;
        ledger->headDomainReady.store(true, std::memory_order_release);
        return *ledger;
    }

    // takeover 默认启用；ASCCOMM_RTSQ_TAKEOVER_DISABLE=1 时回退 LEGACY（与实现读取同一开关）。
    static bool BackpressureEnabled()
    {
        const char* env = getenv("ASCCOMM_RTSQ_TAKEOVER_DISABLE");
        return env == nullptr || env[0] != '1';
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

// RAII：作用域内设置回退开关，退出时恢复原值（可能原本未设置）。
class TakeoverDisableGuard {
public:
    explicit TakeoverDisableGuard(const char* value)
    {
        const char* previous = getenv("ASCCOMM_RTSQ_TAKEOVER_DISABLE");
        hadPrevious_ = previous != nullptr;
        if (hadPrevious_) {
            previous_ = previous;
        }
        setenv("ASCCOMM_RTSQ_TAKEOVER_DISABLE", value, 1);
    }

    ~TakeoverDisableGuard()
    {
        if (hadPrevious_) {
            setenv("ASCCOMM_RTSQ_TAKEOVER_DISABLE", previous_.c_str(), 1);
        } else {
            unsetenv("ASCCOMM_RTSQ_TAKEOVER_DISABLE");
        }
    }

    TakeoverDisableGuard(const TakeoverDisableGuard&) = delete;
    TakeoverDisableGuard& operator=(const TakeoverDisableGuard&) = delete;

private:
    bool hadPrevious_{false};
    std::string previous_;
};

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

// 开关关闭时：ensure 固定返回 LEGACY，且不注册回调、不建账本。
TEST_F(AsccommTakeoverTest, DisabledReturnsLegacyWithoutRegistration)
{
    TakeoverDisableGuard disable("1");
    ASSERT_FALSE(BackpressureEnabled());
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::LEGACY);
    EXPECT_EQ(g_stubRegisterCalls, 0U);
    EXPECT_EQ(ledger_for_test(thread_), nullptr);

    // 关闭态下提交侧不记账、不接管，由旧路径流控。
    auto& jfs = sq_.contextInfo.ubJfs;
    EXPECT_EQ(asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 1), ASCCOMM_SUCCESS);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
}

// 开关打开（默认）时 takeover 正常启用，不受关闭态残留影响。
TEST_F(AsccommTakeoverTest, EnabledByDefaultRegistersNormally)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "takeover disabled by ASCCOMM_RTSQ_TAKEOVER_DISABLE";
    }
    ASSERT_TRUE(BackpressureEnabled());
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
    ledger2->headDomainReady.store(true, std::memory_order_release);
    ledger2->firstHcommHead = 0;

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

// ===== 1. 首回调只建域：记录 firstHcommHead，不消费、不写 CI；下一轮回调才推进 =====
TEST_F(AsccommTakeoverTest, FirstCallbackBuildsDomainWithoutConsuming)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    ASSERT_NE(g_stubCapturedCallback, nullptr);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    AppendRecord(*ledger, 0, 0, 3, jfs);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 建域
    EXPECT_TRUE(ledger->headDomainReady.load());
    EXPECT_EQ(ledger->firstHcommHead, 100U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 0U);
    EXPECT_EQ(ledger->dbSendHead.load(), 0U);
    EXPECT_EQ(jfs.sqTail, 0U); // 未消费

    g_stubCapturedCallback(ThreadHandleOf(thread_), 101); // 增量推进 1
    EXPECT_EQ(ledger->ascHeadCursor.load(), 1U);
    EXPECT_EQ(ledger->dbSendHead.load(), 1U);
    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(rtsq_.contextInfo.rtsqContext.sqHead, 1U);
}

// ===== 2. 增量映射 + 跳过他方槽位：只消费 wrapSlotIdx == ascHeadCursor 的自有记录 =====
TEST_F(AsccommTakeoverTest, IncrementalAdvanceSkipsForeignSlots)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    AppendRecord(*ledger, 2, 0, 3, jfs); // 槽 0/1 属于共享 SQ 上的他方 SQE
    AppendRecord(*ledger, 4, 1, 5, jfs);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 200); // 建域
    g_stubCapturedCallback(ThreadHandleOf(thread_), 203); // 推进到槽 3
    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(ledger->dbSendHead.load(), 1U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 3U);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 205); // 推进到槽 5
    EXPECT_EQ(jfs.sqTail, 5U);
    EXPECT_EQ(ledger->dbSendHead.load(), 2U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 5U);
}

// ===== 3. 一整圈推进不可安全消费：置 sticky error 并停止提交 =====
TEST_F(AsccommTakeoverTest, FullLapSetsStickyError)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100);                    // 建域
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100 + kTakeoverSqDepth); // 单轮增量 == depth
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->errorState.load(), -1);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
}

// ===== 4. CI 只前进：候选 PI 落后或越过 PI 都不得回退/越界写 sqTail =====
TEST_F(AsccommTakeoverTest, CallbackRefusesBackwardEntityCi)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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

// ===== 5. PRIMING（首回调前）有界等待：首回调一到即放行，不把 E_AGAIN 抛给不重试的调用方 =====
TEST_F(AsccommTakeoverTest, PrimingWaitsForFirstCallback)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_FALSE(ledger->headDomainReady.load());
    ASSERT_NE(g_stubCapturedCallback, nullptr);

    const auto callback = g_stubCapturedCallback;
    const uint64_t handle = ThreadHandleOf(thread_);
    std::thread primer([callback, handle]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        callback(handle, 0); // 首回调只建域，不消费
    });
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_SUCCESS);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    primer.join();
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 50);
    EXPECT_TRUE(ledger->headDomainReady.load());
    EXPECT_EQ(ledger->errorState.load(), 0);
}

// ===== 5b. PRIMING 等不到首回调 → 1s 有界超时：置毒(-3)、返回 E_TIMEOUT，后续 ensure 不得复活 =====
TEST_F(AsccommTakeoverTest, PrimingWaitTimesOutAndPoisons)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_TIMEOUT);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 1000);
    EXPECT_EQ(ledger->errorState.load(), -3);
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
}

// ===== 6. Jetty 层满等待：PI-CI + wqeCount > jfs.sqDepth 时提交侧等待，回调推进 CI 后放行 =====
TEST_F(AsccommTakeoverTest, WaitSpaceBlocksUntilCursorAdvances)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    // 硬件刷新仍返回旧槽 1，确保本用例只由 hcomm 回调推进到 2。
    g_injectedHeads.clear();
    g_headQueryCount = 0;
    g_injectedHeads.push_back(1);

    const auto callback = g_stubCapturedCallback;
    const uint64_t handle = ThreadHandleOf(thread_);
    std::thread advancer([callback, handle]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        callback(handle, 2); // 空账本游标跳到 2，镜像 RTSQ head=2 → available=2>pending
    });
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_SUCCESS);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    advancer.join();
    EXPECT_GE(std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(), 50);
    EXPECT_EQ(rtsq.sqHead, 2U);
}

// ===== 6c. 满队列跨 depth 边界释放：head 从槽 7 正常回绕到槽 0，等待必须放行 =====
TEST_F(AsccommTakeoverTest, WaitSpaceAcceptsRtsqHeadWrapAcrossDepth)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    (void)PrepareDomain();
    auto& rtsq = rtsq_.contextInfo.rtsqContext;
    auto& jfs = sq_.contextInfo.ubJfs;
    // 注册门禁读到 head=0/tail=0，PRIMING 后账本 head 序列从 0 开始。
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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

// ===== 8. 错误粘性：置错后 ensure 不得重建复活上下文 =====
TEST_F(AsccommTakeoverTest, ErrorStateIsStickyAcrossEnsure)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100 + kTakeoverSqDepth); // 整圈 → 置毒
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    g_stubRegisterResult = 7;
    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::NOT_RESOLVED);
    EXPECT_EQ(asccomm_rtsq_takeover_wait_space(thread_, channel_, 1), ASCCOMM_E_UNAVAIL);
}

// ===== 11. 暂存 SQE 未发射但硬件已停稳：允许注册，anchor 对齐硬件 tail =====
TEST_F(AsccommTakeoverTest, EnsureAllowsStagedSqeWhenHardwareQuiescent)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 1;
    g_injectedHeads = {0};
    g_injectedTails = {0};

    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(g_stubRegisterCalls, 1U);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->headBaseSeq, 0U);
    EXPECT_FALSE(ledger->headDomainReady.load());
    EXPECT_EQ(ledger->ascHeadCursor.load(), 0U);
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 0U);
}

// ===== 12. 在途等待网格 SQE（非门铃）可安全退休：注册并 anchor 到 hwTail =====
TEST_F(AsccommTakeoverTest, EnsureAllowsInflightWaitGridSqe)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    EXPECT_EQ(ledger->headBaseSeq, 1U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 1U);
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 1U);
    EXPECT_EQ(ledger->submittedTailAbs, 1U);
}

// ===== 13. 硬件空队列（hwHead==hwTail）注册，anchor 对齐 hwTail =====
TEST_F(AsccommTakeoverTest, EnsureRegistersWhenHardwareQueueEmpty)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    rtsq_.contextInfo.rtsqContext.sqHead = 0;
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    g_injectedHeads = {1};
    g_injectedTails = {1};

    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    EXPECT_EQ(ledger->headBaseSeq, 1U);
    EXPECT_EQ(ledger->ascHeadCursor.load(), 1U);
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 1U);
}

// ===== 14. ensure 复用现有账本：不得重建导致建域状态/在途记录丢失 =====
TEST_F(AsccommTakeoverTest, EnsureReusesLedgerAndKeepsDomain)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 300); // 建域
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    const uint32_t registerCalls = g_stubRegisterCalls;

    EXPECT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    EXPECT_EQ(ledger_for_test(thread_), ledger);
    EXPECT_TRUE(ledger->headDomainReady.load());
    EXPECT_EQ(ledger->firstHcommHead, 300U);
    EXPECT_EQ(g_stubRegisterCalls, registerCalls);
}

// ===== 15. 提交后落位预测：门铃 slot=0，回调消费后 CI 推进到 PI =====
TEST_F(AsccommTakeoverTest, SubmitRecordsDoorbellSlot)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 建域

    // 门铃发射前记账：tail=0、pending=0 → 该门铃落位 slot 0；随后模拟发射完成
    rtsq_.contextInfo.rtsqContext.sqTail = 0;
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 0;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 3);
    jfs.sqHead = 3;
    rtsq_.contextInfo.rtsqContext.sqTail = 1;

    ASSERT_EQ(ledger->dbSendTail.load(), 1U);
    EXPECT_EQ(ledger->dbSendSlots[0].wrapSlotIdx, 0U);
    EXPECT_EQ(ledger->dbSendSlots[0].seqIdx, 0U);
    EXPECT_EQ(ledger->dbSendSlots[0].piValue, 3U);
    EXPECT_EQ(ledger->dbSendSlots[0].jfs, &jfs);
    EXPECT_EQ(ledger->phaseSubmittedSeq.load(), 1U);

    g_stubCapturedCallback(ThreadHandleOf(thread_), 101); // 增量推进到 1
    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(ledger->dbSendHead.load(), 1U);
}

// ===== 16. 批量暂存：每条门铃按 pendingSqeCnt 预测落位，发射后重锚 =====
TEST_F(AsccommTakeoverTest, SubmitRecordsBatchedDoorbellSlots)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    auto& jfs = sq_.contextInfo.ubJfs;
    g_stubCapturedCallback(ThreadHandleOf(thread_), 100); // 建域

    // 同一批两条门铃：记账发生在各自入批之前，pending=0/1 给出 index 0/1
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 0;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 3);
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 1;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 5);
    ASSERT_EQ(ledger->dbSendTail.load(), 2U);
    EXPECT_EQ(ledger->dbSendSlots[0].wrapSlotIdx, 0U);
    EXPECT_EQ(ledger->dbSendSlots[1].wrapSlotIdx, 1U);

    // 批次发射后 tail=2，第三条门铃记账落位 slot 2
    rtsq_.contextInfo.rtsqContext.sqTail = 2;
    rtsq_.contextInfo.rtsqContext.pendingSqeCnt = 0;
    asccomm_rtsq_takeover_submitted(thread_, channel_, jfs, 7);
    ASSERT_EQ(ledger->dbSendTail.load(), 3U);
    EXPECT_EQ(ledger->dbSendSlots[2].wrapSlotIdx, 2U);
}

// ===== 17. 反向保护：硬件在途区间存在 UBDMA doorbell SQE（他方旧路径）时拒绝注册 =====
TEST_F(AsccommTakeoverTest, EnsureStillRejectsInflightDoorbellSqe)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    AppendRecord(*currentLedger, 0, 0, 3, jfs);
    g_stubCapturedCallback(ThreadHandleOf(thread_), 101); // 消费

    EXPECT_EQ(jfs.sqTail, 3U);
    EXPECT_EQ(staleJfs.sqTail, 0U);
    EXPECT_EQ(currentLedger->ascHeadCursor.load(), 1U);
}

// ===== 18. 未注册 handle 的回调被忽略：map 查不到，不建域、不消费 =====
TEST_F(AsccommTakeoverTest, UnregisteredHandleCallbackIgnored)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
    ASSERT_EQ(asccomm_rtsq_takeover_ensure(thread_, channel_), Asc::RtsqTakeoverMode::ACTIVE);
    auto* ledger = ledger_for_test(thread_);
    ASSERT_NE(ledger, nullptr);
    auto& jfs = sq_.contextInfo.ubJfs;
    AppendRecord(*ledger, 0, 0, 3, jfs);

    asccomm_rtsq_takeover_poll_callback(0xDEADBEEFULL, 100); // 从未注册的 handle
    EXPECT_FALSE(ledger->headDomainReady.load());
    EXPECT_EQ(ledger->ascHeadCursor.load(), 0U);
    EXPECT_EQ(ledger->dbSendHead.load(), 0U);
    EXPECT_EQ(jfs.sqTail, 0U);
}

// ===== 19. T1/T2 各自账本隔离：T1 的 curHead 不影响 T2 的游标/CI =====
TEST_F(AsccommTakeoverTest, TwoHandlesKeepIndependentLedgers)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    AppendRecord(*ledger1, 0, 0, 3, jfs1);
    AppendRecord(*ledger2, 0, 0, 9, jfs2);

    asccomm_rtsq_takeover_poll_callback(handle1, 1001); // 只推进 T1
    EXPECT_EQ(ledger1->ascHeadCursor.load(), 1U);
    EXPECT_EQ(jfs1.sqTail, 3U);
    EXPECT_EQ(ledger2->ascHeadCursor.load(), 0U);
    EXPECT_EQ(ledger2->firstHcommHead, 5000U);
    EXPECT_EQ(jfs2.sqTail, 0U);

    asccomm_rtsq_takeover_poll_callback(handle2, 5001); // 再推进 T2
    EXPECT_EQ(ledger2->ascHeadCursor.load(), 1U);
    EXPECT_EQ(jfs2.sqTail, 9U);
    EXPECT_EQ(ledger1->ascHeadCursor.load(), 1U);
    EXPECT_EQ(jfs1.sqTail, 3U);
}

// ===== 20. 按 handle 注销（reset）后不再消费，且每个 handle 各注销一次 =====
TEST_F(AsccommTakeoverTest, UnregisterByHandleStopsConsumption)
{
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
    if (!BackpressureEnabled()) {
        GTEST_SKIP() << "Jetty backpressure is disabled";
    }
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
