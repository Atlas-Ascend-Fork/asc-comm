/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software: you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "gtest/gtest.h"

#include <cstdint>
#include <limits>

#include "ascend_hal.h"
#include "asccomm_transport.h"
#include "asccomm_runtime_stub.h"
#include "asccomm_ut_fixture.h"

class AsccommTransportTest : public testing::Test {
protected:
    void SetUp() override { g_runtimeStubState = {}; }

    ChannelEntity MakePcieChannel(HcommRegedBufferEntity& remoteBuffer, HcommRegedNotifyEntity* notifies)
    {
        ChannelEntity channel = asccomm_ut::MakeChannel();
        channel.protocol = COMM_PROTOCOL_PCIE;
        remoteBuffer.type = REGED_BUFFER_IPC;
        remoteBuffer.bufferInfo.ipc.addr = 0x5000;
        remoteBuffer.bufferInfo.ipc.size = std::numeric_limits<uint32_t>::max();
        channel.remoteBufferAddr = &remoteBuffer;
        channel.remoteBufferNum = 1;

        notifies[0].type = HCOMM_REGED_NOTIFY_IPC_RT;
        notifies[0].notifyInfo.ipcRt = {0x9000, sizeof(uint32_t), 77};
        notifies[1].type = HCOMM_REGED_NOTIFY_IPC_RT;
        notifies[1].notifyInfo.ipcRt = {0, 0, 88};
        channel.remoteNotifyAddr = notifies;
        channel.remoteNotifyNum = 1;
        channel.localNotifyAddr = notifies + 1;
        channel.localNotifyNum = 1;
        return channel;
    }

    HcommThreadEntity thread_{asccomm_ut::MakeThread()};
};

drvError_t halSqCqQuery(uint32_t, struct halSqCqQueryInfo*) { return DRV_ERROR_INNER_ERR; }

drvError_t halSqCqConfig(uint32_t, struct halSqCqConfigInfo*) { return DRV_ERROR_INNER_ERR; }

drvError_t drvGetLocalDevIDByHostDevID(uint32_t, uint32_t*) { return DRV_ERROR_INNER_ERR; }

TEST_F(AsccommTransportTest, PcieReadUsesRemoteIpcBufferAndThreadRtsq)
{
    HcommRegedBufferEntity remoteBuffer{};
    HcommRegedNotifyEntity notifies[2]{};
    ChannelEntity channel = MakePcieChannel(remoteBuffer, notifies);

    EXPECT_EQ(asccomm_read(thread_, channel, 0x1000, 0x6000, 0x2000), ASCCOMM_SUCCESS);
    ASSERT_EQ(g_runtimeStubState.copyCalls.size(), 1U);
    EXPECT_EQ(g_runtimeStubState.copyCalls[0].context, &thread_);
    EXPECT_EQ(g_runtimeStubState.copyCalls[0].dst, 0x1000U);
    EXPECT_EQ(g_runtimeStubState.copyCalls[0].src, 0x6000U);
    EXPECT_EQ(g_runtimeStubState.copyCalls[0].size, 0x2000U);
}

TEST_F(AsccommTransportTest, PcieReadReduceUsesSdmaReduce)
{
    HcommRegedBufferEntity remoteBuffer{};
    HcommRegedNotifyEntity notifies[2]{};
    ChannelEntity channel = MakePcieChannel(remoteBuffer, notifies);
    const Asc::ReduceIn reduceIn{Asc::DataType::INT32, Asc::ReduceOp::SUM};

    EXPECT_EQ(asccomm_read_reduce(thread_, channel, 0x1000, 0x6000, 0x20, reduceIn), ASCCOMM_SUCCESS);
    ASSERT_EQ(g_runtimeStubState.reduceCalls.size(), 1U);
    EXPECT_EQ(g_runtimeStubState.reduceCalls[0].dst, 0x1000U);
    EXPECT_EQ(g_runtimeStubState.reduceCalls[0].src, 0x6000U);
    EXPECT_EQ(g_runtimeStubState.reduceCalls[0].size, 0x20U);
    EXPECT_EQ(g_runtimeStubState.reduceCalls[0].dataType, Asc::DataType::INT32);
    EXPECT_EQ(g_runtimeStubState.reduceCalls[0].reduceOp, Asc::ReduceOp::SUM);
}

TEST_F(AsccommTransportTest, PcieNotifyUsesIpcResources)
{
    HcommRegedBufferEntity remoteBuffer{};
    HcommRegedNotifyEntity notifies[2]{};
    ChannelEntity channel = MakePcieChannel(remoteBuffer, notifies);

    EXPECT_EQ(asccomm_notify_record(thread_, channel, 0), ASCCOMM_SUCCESS);
    ASSERT_EQ(g_runtimeStubState.pcieWriteValueCalls.size(), 1U);
    EXPECT_EQ(g_runtimeStubState.pcieWriteValueCalls[0].context, &thread_);
    EXPECT_EQ(g_runtimeStubState.pcieWriteValueCalls[0].remoteAddr, 0x9000U);
    EXPECT_EQ(g_runtimeStubState.pcieWriteValueCalls[0].value, 1U);

    EXPECT_EQ(asccomm_notify_wait(thread_, channel, 0, 9), ASCCOMM_SUCCESS);
    ASSERT_EQ(g_runtimeStubState.notifyWaitCalls.size(), 1U);
    EXPECT_EQ(g_runtimeStubState.notifyWaitCalls[0].notifyId, 88U);
    EXPECT_EQ(g_runtimeStubState.notifyWaitCalls[0].timeout, 9U);
}

TEST_F(AsccommTransportTest, PcieRejectsAddressOutsideRemoteBuffer)
{
    HcommRegedBufferEntity remoteBuffer{};
    HcommRegedNotifyEntity notifies[2]{};
    ChannelEntity channel = MakePcieChannel(remoteBuffer, notifies);

    EXPECT_EQ(asccomm_read(thread_, channel, 0x1000, 0x5000 + remoteBuffer.bufferInfo.ipc.size, 1), ASCCOMM_E_PARA);
    EXPECT_TRUE(g_runtimeStubState.copyCalls.empty());
}

TEST_F(AsccommTransportTest, PcieSplitsReadAtMaxSdmaSize)
{
    HcommRegedBufferEntity remoteBuffer{};
    HcommRegedNotifyEntity notifies[2]{};
    ChannelEntity channel = MakePcieChannel(remoteBuffer, notifies);
    constexpr uint64_t length = static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()) + 16U;
    remoteBuffer.bufferInfo.ipc.size = length;

    EXPECT_EQ(asccomm_read(thread_, channel, 0x1000, 0x5000, length), ASCCOMM_SUCCESS);
    ASSERT_EQ(g_runtimeStubState.copyCalls.size(), 2U);
    EXPECT_EQ(g_runtimeStubState.copyCalls[0].size, std::numeric_limits<uint32_t>::max());
    EXPECT_EQ(g_runtimeStubState.copyCalls[1].size, 16U);
}

TEST_F(AsccommTransportTest, PcieRejectsWriteAndFenceUsesThreadOrder)
{
    HcommRegedBufferEntity remoteBuffer{};
    HcommRegedNotifyEntity notifies[2]{};
    ChannelEntity channel = MakePcieChannel(remoteBuffer, notifies);

    EXPECT_EQ(asccomm_write(thread_, channel, 0x1000, 0x6000, 0x20), ASCCOMM_E_NOT_SUPPORT);
    EXPECT_EQ(
        asccomm_write_reduce(thread_, channel, 0x1000, 0x6000, 0x20, {Asc::DataType::INT32, Asc::ReduceOp::SUM}),
        ASCCOMM_E_NOT_SUPPORT);
    EXPECT_EQ(asccomm_write_with_notify(thread_, channel, 0x1000, 0x6000, 0x20, 0), ASCCOMM_E_NOT_SUPPORT);
    EXPECT_EQ(
        asccomm_write_reduce_with_notify(
            thread_, channel, 0x1000, 0x6000, 0x20, {Asc::DataType::INT32, Asc::ReduceOp::SUM}, 0),
        ASCCOMM_E_NOT_SUPPORT);
    EXPECT_TRUE(g_runtimeStubState.copyCalls.empty());
    EXPECT_TRUE(g_runtimeStubState.reduceCalls.empty());

    EXPECT_EQ(asccomm_fence(channel), ASCCOMM_SUCCESS);
    EXPECT_EQ(asccomm_drain(thread_, channel), ASCCOMM_SUCCESS);
}
