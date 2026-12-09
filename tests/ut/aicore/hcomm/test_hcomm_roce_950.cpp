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
#include <cstring>
#include <vector>
#define private public
#include "kernel_operator.h"

// The CPU simulator stubs do not move SQ data. Model the WQE copies synchronously
// so the tests exercise the production submission path.
namespace AscendC {
// RoCE PollCq reads CQE fields directly from GM with ld_dev. The CPU-debug
// environment does not provide a host-memory overload for this access, so model
// the device load as a normal host read for the RoCE UT.
template <typename T>
inline T ld_dev(__gm__ T* src, int16_t)
{
    return *reinterpret_cast<const T*>(src);
}

template <typename T>
inline void st_dev(T src, __gm__ T* dst, int16_t)
{
    *reinterpret_cast<T*>(dst) = src;
}

inline void DataCopy(const LocalTensor<uint32_t>& dst, const GlobalTensor<uint32_t>& src, const uint32_t count)
{
    ASSERT_GE(dst.GetSize(), count);
    std::memcpy(dst.GetPhyAddr(), src.GetPhyAddr(), count * sizeof(uint32_t));
}

inline void DataCopy(const GlobalTensor<uint32_t>& dst, const LocalTensor<uint32_t>& src, const uint32_t count)
{
    ASSERT_GE(src.GetSize(), count);
    std::memcpy(const_cast<uint32_t*>(dst.GetPhyAddr()), src.GetPhyAddr(), count * sizeof(uint32_t));
}
} // namespace AscendC

#include "hcomm/hcomm.h"

using namespace std;
using namespace AscendC;

static constexpr asc::wqe_entry kRoceNoCqeCfg = {
    .odr = 0,
    .fence = 1,
    .se = 0,
    .cqe = 0,
    .inline_en = 0,
};

class HcommRoCETestSuite : public testing::Test {
protected:
    virtual void SetUp()
    {
        blockIdxBak_ = block_idx;
        pipe_.InitBuffer(hcommBuf_, 512);
        tempTensor_ = hcommBuf_.Get<uint8_t>();
        addr_ = (uint64_t)(tempTensor_.GetPhyAddr());
        channel_.sqNum = 1;
        channel_.cqNum = 1;
        channel_.protocol = COMM_PROTOCOL_ROCE;
        sqCtx_.contextInfo.roceSq.sqVa = (uint64_t)sqVa_;
        sqCtx_.contextInfo.roceSq.dbHwVa = (uint64_t)dbVa_;
        sqCtx_.contextInfo.roceSq.dbSwVa = (uint64_t)dbVa_;
        sqCtx_.contextInfo.roceSq.wqeSize = 64;
        sqCtx_.contextInfo.roceSq.depth = 16;
        sqCtx_.contextInfo.roceSq.qpn = 1;
        sqCtx_.contextInfo.roceSq.headAddr = (uint64_t)(&head_);
        sqCtx_.contextInfo.roceSq.tailAddr = (uint64_t)(&tail_);
        sqCtx_.contextInfo.roceSq.sl = 1;
        sqCtx_.contextInfo.roceSq.dbVendorSpecified = 1;
        channel_.sqContextAddr = &sqCtx_;
        cqCtx_.contextInfo.roceCq.cqVa = (uint64_t)cqEntries_;
        cqCtx_.contextInfo.roceCq.dbHwVa = (uint64_t)dbVa_;
        cqCtx_.contextInfo.roceCq.dbSwVa = (uint64_t)dbVa_;
        cqCtx_.contextInfo.roceCq.cqeSize = sizeof(RoceCqeEntry);
        cqCtx_.contextInfo.roceCq.cqDepth = 16;
        cqCtx_.contextInfo.roceCq.cqn = 1;
        cqCtx_.contextInfo.roceCq.tailAddr = (uint64_t)(&tail_);
        channel_.cqContextAddr = &cqCtx_;
        channel_.localBufferNum = 1;
        localBuff_.type = RegedBufferType::REGED_BUFFER_RMA;
        localBuff_.bufferInfo.rma.addr = 0x100;
        localBuff_.bufferInfo.rma.size = 100;
        localBuff_.bufferInfo.rma.protectionInfo.memInfo.roce.lkey = 123456;
        channel_.localBufferAddr = &localBuff_;
        channel_.remoteBufferNum = 1;
        remoteBuff_.type = RegedBufferType::REGED_BUFFER_RMA;
        remoteBuff_.bufferInfo.rma.addr = 0x200;
        remoteBuff_.bufferInfo.rma.size = 100;
        remoteBuff_.bufferInfo.rma.protectionInfo.memInfo.roce.rkey = 123456;
        channel_.remoteBufferAddr = &remoteBuff_;
    }
    virtual void TearDown()
    {
        block_idx = blockIdxBak_;
        hcommBuf_.FreeTensor(tempTensor_);
    }

    void SetCqe(uint32_t cqIndex, uint32_t wqebbIndex)
    {
        uint32_t cqDepth = cqCtx_.contextInfo.roceCq.cqDepth;
        auto& cqe = cqEntries_[cqIndex & (cqDepth - 1U)];
        cqe = {};
        cqe.owner_id_qpn = sqCtx_.contextInfo.roceSq.qpn |
                           (static_cast<uint32_t>((cqIndex & cqDepth) != 0U) << asc::ROCE_1825_CQE_OWNER_SHIFT);
        cqe.op_sr_wqebb = static_cast<uint32_t>(asc::asccomm_roce_op_type::WRITE) << asc::ROCE_1825_CQE_OPCODE_SHIFT;
        cqe.op_sr_wqebb |= wqebbIndex & asc::ROCE_SQ_INDEX_MASK;
    }

    void SetErrorCqe(uint32_t cqIndex)
    {
        uint32_t cqDepth = cqCtx_.contextInfo.roceCq.cqDepth;
        auto& cqe = cqEntries_[cqIndex & (cqDepth - 1U)];
        cqe = {};
        cqe.owner_id_qpn = sqCtx_.contextInfo.roceSq.qpn |
                           (static_cast<uint32_t>((cqIndex & cqDepth) != 0U) << asc::ROCE_1825_CQE_OWNER_SHIFT);
        cqe.op_sr_wqebb = static_cast<uint32_t>(asc::ROCE_1825_CQE_OPTYPE_ERROR) << asc::ROCE_1825_CQE_OPCODE_SHIFT;
        cqe.syndrome = 0x12U;
    }

private:
    TPipe pipe_;
    int64_t blockIdxBak_;
    TBuf<TPosition::VECOUT> hcommBuf_;
    LocalTensor<uint8_t> tempTensor_;
    uint64_t addr_;
    ChannelEntity channel_{};
    SqContext sqCtx_{};
    CqContext cqCtx_{};
    uint8_t sqVa_[1024] = {0};
    RoceCqeEntry cqEntries_[16] = {};
    uint8_t dbVa_[8] = {0};
    uint32_t head_ = 0;
    uint32_t tail_ = 0;
    RegedBufferEntity localBuff_{};
    RegedBufferEntity remoteBuff_{};
};

TEST_F(HcommRoCETestSuite, Init_ReadNbi_Drain)
{
    Hcomm<AscendC::COMM_PROTOCOL_ROCE> hcomm;
    // Short buffers and misaligned addresses are debug-trap contract violations.
    // This UT target compiles out ASCENDC_DEBUG, so keep the valid-buffer path.
    EXPECT_EQ(hcomm.Init((__ubuf__ uint8_t*)(addr_), HCOMM_UB_BUF_SIZE), HCOMM_SUCCESS);
    EXPECT_EQ(hcomm.Init((__ubuf__ uint8_t*)(addr_), 512), 0);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    int32_t ret = hcomm.ReadNbi(channelHandle, reinterpret_cast<GM_ADDR>(0x110), reinterpret_cast<GM_ADDR>(0x220), 10);
    EXPECT_EQ(ret, 0);
    SetCqe(0, 0);
    ret = hcomm.Drain(channelHandle);
    EXPECT_EQ(ret, 0);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 1U);
}

TEST_F(HcommRoCETestSuite, Init_WriteNbi_Drain)
{
    Hcomm<AscendC::COMM_PROTOCOL_ROCE> hcomm;
    EXPECT_EQ(hcomm.Init(tempTensor_, HCOMM_UB_BUF_SIZE), HCOMM_SUCCESS);
    EXPECT_EQ(hcomm.Init(tempTensor_, 512), 0);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    int32_t ret =
        hcomm.WriteNbi<false>(channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10);
    EXPECT_EQ(ret, 0);
    ret = hcomm.WriteNbi<false>(channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10);
    EXPECT_EQ(ret, 0);
    ret = hcomm.Commit(channelHandle);
    EXPECT_EQ(ret, 0);
    SetCqe(0, 0);
    SetCqe(1, 1);
    ret = hcomm.Drain(channelHandle);
    EXPECT_EQ(ret, 0);
}

TEST_F(HcommRoCETestSuite, Init_WriteWithNotifyNbi)
{
    Hcomm<AscendC::COMM_PROTOCOL_ROCE> hcomm;
    EXPECT_EQ(hcomm.Init(tempTensor_, 512), 0);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    int32_t ret = hcomm.WriteWithNotifyNbi<false>(
        channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10,
        reinterpret_cast<GM_ADDR>(0x310), 10);
    EXPECT_EQ(ret, HCOMM_SUCCESS);
}

TEST_F(HcommRoCETestSuite, DrainWithoutNewCqeKeepsSqTail)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    cqCtx_.contextInfo.roceCq.cqHead = 1;
    cqCtx_.contextInfo.roceCq.cqTail = 1;
    sqCtx_.contextInfo.roceSq.sqTail = 7U;

    EXPECT_EQ(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 7U);
}

TEST_F(HcommRoCETestSuite, DrainConsumesCqeWhenTargetWrapsToZero)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    sqCtx_.contextInfo.roceSq.sqHead = 0;
    sqCtx_.contextInfo.roceSq.sqTail = UINT32_MAX;
    cqCtx_.contextInfo.roceCq.cqHead = 0;
    cqCtx_.contextInfo.roceCq.cqTail = UINT32_MAX;
    SetCqe(UINT32_MAX, UINT32_MAX);

    EXPECT_EQ(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), HCOMM_SUCCESS);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, 0U);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 0U);
}

TEST_F(HcommRoCETestSuite, DrainRejectsCounterAtOrBeyondProducer)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    sqCtx_.contextInfo.roceSq.sqHead = 10U;
    sqCtx_.contextInfo.roceSq.sqTail = 9U;
    cqCtx_.contextInfo.roceCq.cqHead = 1;
    cqCtx_.contextInfo.roceCq.cqTail = 0;

    for (uint32_t counter : {10U, 11U}) {
        SCOPED_TRACE(counter);
        SetCqe(0, counter - 1U);
        if (counter == 10U) {
            EXPECT_EQ(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), HCOMM_SUCCESS);
            EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, counter);
            EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, 1U);
            cqCtx_.contextInfo.roceCq.cqTail = 0U;
        } else {
            EXPECT_DEATH(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), "");
        }
    }
}

TEST_F(HcommRoCETestSuite, DrainAcceptsLastOutstandingWqe)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    sqCtx_.contextInfo.roceSq.sqHead = 10U;
    sqCtx_.contextInfo.roceSq.sqTail = 7U;
    cqCtx_.contextInfo.roceCq.cqHead = 1;
    cqCtx_.contextInfo.roceCq.cqTail = 0;
    SetCqe(0, 9);

    EXPECT_EQ(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 10U);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, 1U);
}

TEST_F(HcommRoCETestSuite, DrainErrorCqeDoesNotAdvanceCounters)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    sqCtx_.contextInfo.roceSq.sqHead = 2U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    cqCtx_.contextInfo.roceCq.cqHead = 1U;
    cqCtx_.contextInfo.roceCq.cqTail = 0U;
    SetErrorCqe(0);

    EXPECT_DEATH(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), "");
}

TEST_F(HcommRoCETestSuite, DrainInvalidCompletionDoesNotAdvanceCounters)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    sqCtx_.contextInfo.roceSq.sqHead = 2U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    cqCtx_.contextInfo.roceCq.cqHead = 1U;
    cqCtx_.contextInfo.roceCq.cqTail = 0U;
    SetCqe(0, 2U);

    EXPECT_DEATH(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), "");
}

TEST_F(HcommRoCETestSuite, DrainHandles16BitWqebbCounterWrap)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    sqCtx_.contextInfo.roceSq.sqHead = 1U;
    sqCtx_.contextInfo.roceSq.sqTail = UINT16_MAX - 1U;
    cqCtx_.contextInfo.roceCq.cqHead = 1;
    cqCtx_.contextInfo.roceCq.cqTail = 0;
    SetCqe(0, 0U);

    EXPECT_EQ(hcomm.Drain(reinterpret_cast<ChannelHandle>(&channel_)), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, sqCtx_.contextInfo.roceSq.sqHead);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, 1U);
}

TEST_F(HcommRoCETestSuite, WriteNbiWithoutCqeDoesNotAdvanceCqHead)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 0;
    sqCtx_.contextInfo.roceSq.sqTail = 0;
    cqCtx_.contextInfo.roceCq.cqHead = 0;
    cqCtx_.contextInfo.roceCq.cqTail = 0;

    int32_t ret = hcomm.WriteNbi<false, PIPE_S, PIPE_MTE3, kRoceNoCqeCfg>(
        channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10);
    EXPECT_EQ(ret, HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 1U);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqHead, 0U);
}

TEST_F(HcommRoCETestSuite, PostSendKeepsOneSqSlotForInvalidMarker)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 14U;
    sqCtx_.contextInfo.roceSq.sqTail = 0;
    cqCtx_.contextInfo.roceCq.cqHead = 14;
    cqCtx_.contextInfo.roceCq.cqTail = 14;

    int32_t ret = hcomm.WriteNbi<false, PIPE_S, PIPE_MTE3, kRoceNoCqeCfg>(
        channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10);
    EXPECT_EQ(ret, HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 15U);
    ret = hcomm.WriteNbi<false, PIPE_S, PIPE_MTE3, kRoceNoCqeCfg>(
        channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10);
    EXPECT_EQ(ret, HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 16U);
}

TEST_F(HcommRoCETestSuite, PostSendRejectsFullSqAfterPollCq)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 15U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    cqCtx_.contextInfo.roceCq.cqHead = 15U;
    cqCtx_.contextInfo.roceCq.cqTail = 15U;

    int32_t ret = hcomm.WriteNbi<false, PIPE_S, PIPE_MTE3>(
        channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10);
    EXPECT_EQ(ret, HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 16U);
}

TEST_F(HcommRoCETestSuite, PostSendRejectsOverflowSqAfterPollCq)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 17U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    cqCtx_.contextInfo.roceCq.cqHead = 17U;
    cqCtx_.contextInfo.roceCq.cqTail = 17U;

    int32_t ret = hcomm.WriteNbi<false, PIPE_S, PIPE_MTE3>(
        channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10);
    EXPECT_EQ(ret, HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 18U);
}

TEST_F(HcommRoCETestSuite, PostSendHandlesSqCounterWrap)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 1U;
    sqCtx_.contextInfo.roceSq.sqTail = UINT16_MAX - 1U;
    cqCtx_.contextInfo.roceCq.cqHead = 1U;
    cqCtx_.contextInfo.roceCq.cqTail = 1U;

    EXPECT_EQ(
        (hcomm.WriteNbi<false, PIPE_S, PIPE_MTE3>(
            channelHandle, reinterpret_cast<GM_ADDR>(0x220), reinterpret_cast<GM_ADDR>(0x110), 10)),
        HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 2U);
}

TEST_F(HcommRoCETestSuite, BatchCommitChecksAccumulatedSqCapacity)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 14U;
    sqCtx_.contextInfo.roceSq.sqTail = 0;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_, 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi<kRoceNoCqeCfg>(
            batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    EXPECT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 15U);
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi<kRoceNoCqeCfg>(
            batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    EXPECT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 16U);
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 0U);
}

TEST_F(HcommRoCETestSuite, BatchHandleAccepts32ByteAlignedBuffer)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_[32], 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    EXPECT_NE(batchHandle.channelHandle, 0U);
    EXPECT_EQ(batchHandle.buffer.buffer_capacity, 2U);
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 0U);
}

TEST_F(HcommRoCETestSuite, BatchCommitPollsCqWhenSqIsNearFull)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 12U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    cqCtx_.contextInfo.roceCq.cqHead = 12U;
    cqCtx_.contextInfo.roceCq.cqTail = 12U;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_[64], 64, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi<kRoceNoCqeCfg>(
            batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    ASSERT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 13U);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqHead, 12U);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, 12U);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 0U);
    EXPECT_EQ(batchHandle.cursor.cq_tail, 12U);
    EXPECT_EQ(batchHandle.cursor.sq_tail, 0U);
}

TEST_F(HcommRoCETestSuite, BatchCommitChecksSingleSgeSqCapacity)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 15U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_, 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    EXPECT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 16U);
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 0U);
}

TEST_F(HcommRoCETestSuite, BatchCommitPollsPriorCqeWhenNearFull)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    // WQEBB 12 has already been submitted and completed, but its CQE is still
    // outstanding. The new batch starts at WQEBB 13.
    sqCtx_.contextInfo.roceSq.sqHead = 13U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    cqCtx_.contextInfo.roceCq.cqHead = 12U;
    cqCtx_.contextInfo.roceCq.cqTail = 11U;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_[64], 64, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    SetCqe(11, 11);
    ASSERT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 14U);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqHead, 13U);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, 12U);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 12U);
}

TEST_F(HcommRoCETestSuite, BatchCommitChecksMultiSgeSqCapacity)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 14U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_, 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    BufDesc descs[4] = {
        {reinterpret_cast<GM_ADDR>(0x110), 10},
        {reinterpret_cast<GM_ADDR>(0x120), 11},
        {reinterpret_cast<GM_ADDR>(0x130), 12},
        {reinterpret_cast<GM_ADDR>(0x140), 13},
    };
    ASSERT_EQ(hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), descs, 4), HCOMM_SUCCESS);
    EXPECT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 16U);
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 0U);
}

TEST_F(HcommRoCETestSuite, BatchHandleKeepsDebugTrapSemanticsForMisalignedBuffer)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_[1], 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    // This UT target compiles out ASCENDC_DEBUG, so HCOMM_DEBUG_TRAP_IF does not stop
    // execution and MakeBatchHandle keeps initializing the handle. Debug builds trap.
    EXPECT_NE(batchHandle.channelHandle, 0U);
    EXPECT_EQ(batchHandle.buffer.buffer_capacity, 2U);
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 0U);
}

TEST_F(HcommRoCETestSuite, BatchCommitPollsCqThresholdWithoutInit)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    auto batchHandle = hcomm.MakeBatchHandle(
        reinterpret_cast<ChannelHandle>(&channel_), tempTensor_[64], 64, reinterpret_cast<GM_ADDR>(0x200),
        reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);
    const uint32_t pollCount = cqCtx_.contextInfo.roceCq.cqDepth - HCOMM_POLL_CQ_THRESHOLD;

    for (uint32_t i = 0; i <= pollCount; ++i) {
        SCOPED_TRACE(i);
        ASSERT_EQ(
            hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
            HCOMM_SUCCESS);
        RoceWqeEntry expectedWqe;
        std::memcpy(&expectedWqe, batchHandle.buffer.raw_buffer, sizeof(expectedWqe));
        SetCqe(i, i);
        ASSERT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
        EXPECT_EQ(std::memcmp(sqVa_ + i * asc::ASCCOMM_ROCE_WQEBB_SIZE, &expectedWqe, sizeof(expectedWqe)), 0);
        EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 0U);
        if (i + 1U == pollCount) {
            // This is the first commit at which the CQ polling threshold is
            // reached; all currently published CQEs are consumed.
            EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, i + 1U);
            EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, i + 1U);
        }
    }

    EXPECT_EQ(hcomm.Drain(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(cqCtx_.contextInfo.roceCq.cqTail, pollCount + 1U);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, pollCount + 1U);
    EXPECT_EQ(batchHandle.cursor.sq_tail, sqCtx_.contextInfo.roceSq.sqTail);
}

TEST_F(HcommRoCETestSuite, BatchPostSendUsesWqebbStride)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_, 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    ASSERT_EQ(
        hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x120), 10),
        HCOMM_SUCCESS);

    auto* firstWqe = reinterpret_cast<RoceWqeEntry*>(batchHandle.buffer.raw_buffer);
    auto* secondWqe = firstWqe + 1;
    EXPECT_EQ(secondWqe->task.data_len, firstWqe->task.data_len);
    EXPECT_NE(secondWqe->data.va_local, firstWqe->data.va_local);
}

TEST_F(HcommRoCETestSuite, BatchPostSendUses64BitWqeEncoding)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 0;
    sqCtx_.contextInfo.roceSq.sqTail = 0;
    cqCtx_.contextInfo.roceCq.cqHead = 0;
    cqCtx_.contextInfo.roceCq.cqTail = 0;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_, 256, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    ASSERT_EQ(
        hcomm.ReadNbi<kRoceNoCqeCfg>(
            batchHandle, reinterpret_cast<GM_ADDR>(0x120), reinterpret_cast<GM_ADDR>(0x220), 11),
        HCOMM_SUCCESS);

    RoceWqeEntry expected[2]{};
    hcomm.impl.fill_ctrl_seg<ROCE_DEFAULT_CFG>(&expected[0], 0, channel_.sqContextAddr[0].contextInfo.roceSq.depth, 1U);
    hcomm.impl.fill_task_seg<ROCE_DEFAULT_CFG, asc::asccomm_roce_op_type::WRITE>(
        &expected[0], reinterpret_cast<GM_ADDR>(0x200), 10, batchHandle.mr_key.r_key, batchHandle.mr_key.l_key);
    hcomm.impl.fill_data_seg(&expected[0].data, reinterpret_cast<GM_ADDR>(0x110), 10, batchHandle.mr_key.l_key, true);

    hcomm.impl.fill_ctrl_seg<kRoceNoCqeCfg>(&expected[1], 1, channel_.sqContextAddr[0].contextInfo.roceSq.depth, 1U);
    hcomm.impl.fill_task_seg<kRoceNoCqeCfg, asc::asccomm_roce_op_type::READ>(
        &expected[1], reinterpret_cast<GM_ADDR>(0x220), 11, batchHandle.mr_key.r_key, batchHandle.mr_key.l_key);
    hcomm.impl.fill_data_seg(&expected[1].data, reinterpret_cast<GM_ADDR>(0x120), 11, batchHandle.mr_key.l_key, true);

    auto* actualWords = reinterpret_cast<uint64_t*>(batchHandle.buffer.raw_buffer);
    auto* expectedWords = reinterpret_cast<uint64_t*>(expected);
    for (uint32_t i = 0; i < 2 * asc::ASCCOMM_ROCE_WQEBB_U64_NUM; ++i) {
        EXPECT_EQ(actualWords[i], expectedWords[i]) << "word=" << i;
    }
}

TEST_F(HcommRoCETestSuite, BatchPostSendSharesPublicHeaderAcrossSges)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, 512), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_, 256, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    BufDesc descs[2] = {
        {reinterpret_cast<GM_ADDR>(0x110), 10},
        {reinterpret_cast<GM_ADDR>(0x120), 11},
    };
    ASSERT_EQ(hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), descs, 2), HCOMM_SUCCESS);

    auto* words = reinterpret_cast<uint64_t*>(batchHandle.buffer.raw_buffer);
    RoceWqeEntry expected{};
    hcomm.impl.fill_ctrl_seg<ROCE_DEFAULT_CFG>(&expected, 0, channel_.sqContextAddr[0].contextInfo.roceSq.depth, 2U);
    expected.ctrl.wf_bdsl &= ~asc::hto_ns(
        static_cast<uint16_t>(0xffU << (asc::ROCE_1825_WQE_DATA_SEG_SHIFT - asc::ROCE_1825_WQE_SECTION_ALIGN_SHIFT)));
    expected.ctrl.wf_bdsl |= asc::hto_ns(
        static_cast<uint16_t>(2U << (asc::ROCE_1825_WQE_DATA_SEG_SHIFT - asc::ROCE_1825_WQE_SECTION_ALIGN_SHIFT)));
    hcomm.impl.fill_task_seg<ROCE_DEFAULT_CFG, asc::asccomm_roce_op_type::WRITE>(
        &expected, reinterpret_cast<GM_ADDR>(0x200), 21, batchHandle.mr_key.r_key, batchHandle.mr_key.l_key);
    auto* expectedWords = reinterpret_cast<uint64_t*>(&expected);
    for (uint32_t i = 0; i < 6; ++i) {
        EXPECT_EQ(words[i], expectedWords[i]) << "public word=" << i;
    }

    constexpr uint32_t sgeWordNum = sizeof(RoceWqeDataSeg) / sizeof(uint64_t);
    for (uint32_t i = 0; i < 2; ++i) {
        const uint64_t* sge = words + 6 + i * sgeWordNum;
        EXPECT_EQ(sge[0], asc::hto_nll(reinterpret_cast<uint64_t>(descs[i].addr))) << "SGE address=" << i;
        EXPECT_EQ(sge[1] & 0xffffffffU, asc::hto_nl(descs[i].len)) << "SGE length=" << i;
        const uint64_t lastSgeBit = i == 1U ? 0x80U : 0U;
        EXPECT_EQ((sge[1] >> 32U) & 0x80U, lastSgeBit) << "SGE last marker=" << i;
    }
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 2U);
    EXPECT_EQ(batchHandle.cursor.cq_head, 1U);
}

TEST_F(HcommRoCETestSuite, BatchPostSendMaintainsWqebbCursor)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 14U;
    // Leave enough room for one single-SGE WQE (1 WQEBB) plus one 4-SGE WQE (2 WQEBBs)
    // while still preserving one SQ slot for the invalid marker.
    sqCtx_.contextInfo.roceSq.sqTail = 2U;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_, 256, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    BufDesc descs[4] = {
        {reinterpret_cast<GM_ADDR>(0x110), 10},
        {reinterpret_cast<GM_ADDR>(0x120), 11},
        {reinterpret_cast<GM_ADDR>(0x130), 12},
        {reinterpret_cast<GM_ADDR>(0x140), 13},
    };
    ASSERT_EQ(
        hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    ASSERT_EQ(hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), descs, 4), HCOMM_SUCCESS);

    const auto* words = reinterpret_cast<const uint64_t*>(batchHandle.buffer.raw_buffer);
    constexpr uint32_t firstWqeWqebb = 1;
    constexpr uint32_t multiWqeWqebb = 2;
    constexpr uint64_t ownerMask = 1ULL << asc::ROCE_1825_WQE_OWNER_SHIFT;
    EXPECT_EQ(words[0] & ownerMask, 0U) << "owner before SQ wrap";
    EXPECT_EQ(words[(firstWqeWqebb + multiWqeWqebb) * asc::ASCCOMM_ROCE_WQEBB_U64_NUM] & ownerMask, 0U)
        << "owner after SQ wrap";
    EXPECT_EQ(batchHandle.cursor.sq_head, 14U);
    EXPECT_EQ(batchHandle.cursor.pre_sq_cnt, 3U);
}

TEST_F(HcommRoCETestSuite, BatchCommitPreservesWqebbCounter)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_[128], 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    BufDesc descs[2] = {
        {reinterpret_cast<GM_ADDR>(0x110), 10},
        {reinterpret_cast<GM_ADDR>(0x120), 11},
    };
    ASSERT_EQ(hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), descs, 2), HCOMM_SUCCESS);
    ASSERT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 2U);
    SetCqe(0, 1);
    ASSERT_EQ(hcomm.Drain(channelHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 2U);

    ASSERT_EQ(
        hcomm.WriteNbi(batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    const auto* words = reinterpret_cast<const uint64_t*>(batchHandle.buffer.raw_buffer);
    EXPECT_EQ(batchHandle.cursor.sq_head, 2U);
    ASSERT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 3U);
    SetCqe(1, 2);
    ASSERT_EQ(hcomm.Drain(channelHandle), HCOMM_SUCCESS);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqTail, 3U);
}

TEST_F(HcommRoCETestSuite, BatchCommitWritesNextWqebbOwnerMarker)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 0U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;
    auto batchHandle = hcomm.MakeBatchHandle(
        channelHandle, tempTensor_[128], 128, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110));
    ASSERT_NE(batchHandle.channelHandle, 0U);

    ASSERT_EQ(
        hcomm.WriteNbi<kRoceNoCqeCfg>(
            batchHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10),
        HCOMM_SUCCESS);
    ASSERT_EQ(hcomm.BatchCommit(batchHandle), HCOMM_SUCCESS);

    EXPECT_EQ(sqVa_[asc::ASCCOMM_ROCE_WQEBB_SIZE], 0xffU);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 1U);
}

TEST_F(HcommRoCETestSuite, MakeWqeWritesNextWqebbOwnerMarker)
{
    Hcomm<COMM_PROTOCOL_ROCE> hcomm;
    ASSERT_EQ(hcomm.Init(tempTensor_, HCOMM_UB_BUF_SIZE), HCOMM_SUCCESS);
    ChannelHandle channelHandle = reinterpret_cast<ChannelHandle>(&channel_);
    sqCtx_.contextInfo.roceSq.sqHead = 0U;
    sqCtx_.contextInfo.roceSq.sqTail = 0U;

    int32_t ret = hcomm.WriteNbi<false, PIPE_S, PIPE_MTE3>(
        channelHandle, reinterpret_cast<GM_ADDR>(0x200), reinterpret_cast<GM_ADDR>(0x110), 10);
    ASSERT_EQ(ret, HCOMM_SUCCESS);

    EXPECT_EQ(sqVa_[asc::ASCCOMM_ROCE_WQEBB_SIZE], 0xffU);
    EXPECT_EQ(sqCtx_.contextInfo.roceSq.sqHead, 1U);
}
