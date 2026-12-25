/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <array>
#include <cstring>
#include <gtest/gtest.h>
#include <vector>
#define private public
#include "kernel_operator.h"
#include "asccomm_work_queue/asccomm_work_queue.h"
// Bind SIMT compiler qualifiers and intrinsics to the existing CPU simulation APIs.
#define __forceinline__ inline
#define __uni
#define __CCE__ 1
#include "simt_api/device_functions.h"
using namespace __asc_simt_vf;
// The host warp simulator reuses shuffle scratch between calls. Synchronize the
// simulated threads around the scratch read, including the two halves of a 64-bit word.
namespace asc::simt {
template <typename T>
T test_warp_shuffle(T value, int source, int width = 32)
{
    static T lanes[32];
    lanes[threadIdx.x] = value;
    asc_syncthreads();
    const T result = lanes[(threadIdx.x / width) * width + source];
    asc_syncthreads();
    return result;
}
} // namespace asc::simt
#define asc_shfl test_warp_shuffle
#include "asccomm_work_queue/asccomm_work_queue_simt.h"
#undef asc_shfl
#undef __CCE__
#undef __uni
#undef __forceinline__

using namespace asc;

namespace {

constexpr uint32_t JETTY_SQ_DEPTH = 10;
constexpr uint32_t JETTY_WQE_SIZE = 64;
constexpr uint32_t JETTY_CQE_SIZE = 64;
constexpr uint32_t JETTY_BUFFER_NUM = 2;

class jetty_channel_resource {
public:
    jetty_channel_resource()
        : sq_buffer(JETTY_SQ_DEPTH * JETTY_WQE_SIZE, 0), cq_buffer(JETTY_SQ_DEPTH * JETTY_CQE_SIZE, 0)
    {
        channel.remoteBufferNum = JETTY_BUFFER_NUM;
        channel.remoteBufferAddr = remote_buffers.data();
        channel.sqContextAddr = &sq_ctx;
        channel.cqContextAddr = &cq_ctx;
        jetty_table[0] = reinterpret_cast<uint64_t>(&channel);

        // The last registered buffer carries the shared remote token metadata.
        remote_buffers[1].type = REGED_BUFFER_RMA;
        remote_buffers[1].bufferInfo.rma.addr = 0x1000U;
        remote_buffers[1].bufferInfo.rma.size = 0x1000U;
        remote_buffers[1].bufferInfo.rma.protectionInfo.type = PROTECTION_TYPE_UB;
        remote_buffers[1].bufferInfo.rma.protectionInfo.memInfo.ub.tokenId = 0x123456U;
        remote_buffers[1].bufferInfo.rma.protectionInfo.memInfo.ub.tokenValue = 0x654321U;

        sq_ctx.type = SQ_CONTEXT_TYPE_UB_JFS;
        sq_ctx.contextInfo.ubJfs.sqVa = reinterpret_cast<uint64_t>(sq_buffer.data());
        sq_ctx.contextInfo.ubJfs.headAddr = reinterpret_cast<uint64_t>(&sq_packed_head);
        sq_ctx.contextInfo.ubJfs.tailAddr = reinterpret_cast<uint64_t>(&completion_tail);
        sq_ctx.contextInfo.ubJfs.dbVa = reinterpret_cast<uint64_t>(&sq_doorbell);
        sq_ctx.contextInfo.ubJfs.wqeSize = JETTY_WQE_SIZE;
        sq_ctx.contextInfo.ubJfs.sqDepth = JETTY_SQ_DEPTH;
        sq_ctx.contextInfo.ubJfs.tpID = 77U;
        const std::array<uint32_t, 4> remote_eid = {0x11223344U, 0x55667788U, 0x99AABBCCU, 0xDDEEFF00U};
        std::memcpy(sq_ctx.contextInfo.ubJfs.remoteEID, remote_eid.data(), remote_eid.size() * sizeof(uint32_t));

        cq_ctx.type = CQ_CONTEXT_TYPE_UB_JFC;
        cq_ctx.contextInfo.ubJfc.scqVa = reinterpret_cast<uint64_t>(cq_buffer.data());
        cq_ctx.contextInfo.ubJfc.tailAddr = reinterpret_cast<uint64_t>(&cq_tail);
        cq_ctx.contextInfo.ubJfc.dbVa = reinterpret_cast<uint64_t>(&cq_doorbell);
        cq_ctx.contextInfo.ubJfc.cqeSize = JETTY_CQE_SIZE;
        cq_ctx.contextInfo.ubJfc.cqDepth = JETTY_SQ_DEPTH;
    }

    GM_ADDR get_jetty_table() { return reinterpret_cast<GM_ADDR>(jetty_table.data()); }

    void set_packed_head(uint32_t sqHead, uint32_t expected_cqe_cnt)
    {
        sq_packed_head = static_cast<uint64_t>(sqHead) | (static_cast<uint64_t>(expected_cqe_cnt) << 32U);
    }

    uint64_t get_packed_head() const { return sq_packed_head; }

    uint32_t get_sq_doorbell() const { return sq_doorbell; }

    void set_completion_tail(uint32_t tail) { completion_tail = tail; }

    void set_cq_tail(uint32_t tail) { cq_tail = tail; }

private:
    ChannelEntity channel = {};
    SqContext sq_ctx = {};
    CqContext cq_ctx = {};
    std::array<RegedBufferEntity, JETTY_BUFFER_NUM> remote_buffers = {};
    std::vector<uint8_t> sq_buffer;
    std::vector<uint8_t> cq_buffer;
    std::array<uint64_t, 1> jetty_table = {};
    uint64_t sq_packed_head = 0;
    uint32_t completion_tail = 0;
    uint32_t cq_tail = 0;
    uint32_t sq_doorbell = 0;
    uint32_t cq_doorbell = 0;
};

class asccomm_jetty_test_suite : public testing::Test {
protected:
    jetty_channel_resource channel;
    alignas(8) std::array<uint8_t, 128U> ubuf_sqe = {};
    alignas(8) asccomm_peer_entity<asc::COMM_PROTOCOL_UB_CTP> peer_info = {};
    alignas(8) asccomm_work_queue_info<asc::COMM_PROTOCOL_UB_CTP> jetty_info = {};

    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> make_work_queue()
    {
        return asccomm_work_queue<COMM_PROTOCOL_UB_CTP>(&jetty_info, ubuf_sqe.data(), channel.get_jetty_table(), 0U);
    }
};

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_PEER_RESOLVES_REMOTE_METADATA)
{
    channel.set_packed_head(0U, 0U);
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, channel.get_jetty_table(), 0U);

    EXPECT_TRUE(peer.valid);
    // tp_id occupies bits [23:0] and remote_token_id bits [51:32] of the packed word.
    EXPECT_EQ(peer_info.tp_id_num_sges_remote_token_id & 0xFFFFFFU, 77U);
    EXPECT_EQ((peer_info.tp_id_num_sges_remote_token_id >> 32U) & 0xFFFFFU, 0x123456U & 0xFFFFFU);
    EXPECT_EQ(peer_info.remote_token_value_udf, 0x654321U);
    EXPECT_EQ(peer_info.remote_eid[0], 0x5566778811223344ULL);
    EXPECT_EQ(peer_info.remote_eid[1], 0xDDEEFF0099AABBCCULL);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_INFO_SPLITS_PACKED_HEAD)
{
    channel.set_packed_head(5U, 9U);
    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> workQueue = make_work_queue();

    EXPECT_EQ(static_cast<uint32_t>(jetty_info.packed_head), 5U);
    EXPECT_EQ(static_cast<uint32_t>(jetty_info.packed_head >> 32U), 9U);
    EXPECT_EQ(jetty_info.sq_depth, JETTY_SQ_DEPTH);
    EXPECT_EQ(jetty_info.num_wqebb_bytes, JETTY_WQE_SIZE);
    EXPECT_EQ(jetty_info.cq_depth, JETTY_SQ_DEPTH);
    EXPECT_EQ(jetty_info.num_cqe_bytes, JETTY_CQE_SIZE);
    EXPECT_NE(jetty_info.sq_base_addr, 0U);
    EXPECT_NE(jetty_info.sq_head_addr, 0U);
    EXPECT_NE(jetty_info.sq_doorbell_addr, 0U);
    EXPECT_NE(jetty_info.cq_base_addr, 0U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_ADVANCE_SQ_AND_RING_DOORBELL)
{
    channel.set_packed_head(3U, 7U);
    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> workQueue = make_work_queue();

    workQueue.impl.advance_sq(2U);
    EXPECT_EQ(static_cast<uint32_t>(jetty_info.packed_head), 5U);
    EXPECT_EQ(static_cast<uint32_t>(jetty_info.packed_head >> 32U), 8U);
    EXPECT_EQ(channel.get_packed_head(), (5U | (8ULL << 32U)));

    workQueue.ring_doorbell();
    EXPECT_EQ(channel.get_sq_doorbell(), 5U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_ADVANCE_SQ_WRAPS_HEAD)
{
    channel.set_packed_head(0xFFFFFFFFU, 1U);
    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> workQueue = make_work_queue();

    workQueue.impl.advance_sq(1U);
    EXPECT_EQ(static_cast<uint32_t>(jetty_info.packed_head), 0U);
    EXPECT_EQ(static_cast<uint32_t>(jetty_info.packed_head >> 32U), 2U);
    EXPECT_EQ(channel.get_packed_head(), (0U | (2ULL << 32U)));
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_WRITE_WITH_NOTIFY_DELAYED_COMMIT)
{
    channel.set_packed_head(3U, 7U);
    channel.set_completion_tail(7U);
    channel.set_cq_tail(7U);
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, channel.get_jetty_table(), 0U);
    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> workQueue = make_work_queue();

    int32_t ret = workQueue.template write_with_notify_nbi<false>(
        peer, reinterpret_cast<GM_ADDR>(0x1008), reinterpret_cast<GM_ADDR>(0x2008), 8U,
        reinterpret_cast<GM_ADDR>(0x1038), 1U);
    EXPECT_EQ(ret, ASCCOMM_SUCCESS);
    EXPECT_EQ(jetty_info.packed_head, (5U | (8ULL << 32U)));
    EXPECT_EQ(channel.get_sq_doorbell(), 0U);

    // Set both mock tails to the expected CQE count before the second post.
    channel.set_completion_tail(8U);
    channel.set_cq_tail(8U);

    // The omitted do_commit argument keeps the original auto-commit behavior and publishes
    // both WQEs accumulated in the SQ.
    ret = workQueue.write_with_notify_nbi(
        peer, reinterpret_cast<GM_ADDR>(0x1018), reinterpret_cast<GM_ADDR>(0x2018), 8U,
        reinterpret_cast<GM_ADDR>(0x1048), 2U);
    EXPECT_EQ(ret, ASCCOMM_SUCCESS);
    EXPECT_EQ(jetty_info.packed_head, (7U | (9ULL << 32U)));
    EXPECT_EQ(channel.get_sq_doorbell(), 7U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_DRAIN_NO_PENDING_COMPLETIONS)
{
    channel.set_packed_head(2U, 4U);
    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> workQueue = make_work_queue();
    // Set the hardware completion tail so no CQE needs to be polled.
    channel.set_cq_tail(4U);

    int32_t ret = workQueue.template drain<1000>();
    EXPECT_EQ(ret, ASCCOMM_SUCCESS);
}

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_INLINE_COMMIT_PRESERVES_HEADER)
{
    // Exercise finalization on a prebuilt inline WQE, independently of transport.
    make_work_queue();
    jetty_info.sq_depth = 8U;
    asc::simt::asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP> queue;
    queue.info_addr = reinterpret_cast<uint64_t>(&jetty_info);
    auto* words = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    for (uint32_t bytes : {1U, 2U, 4U, 8U, 16U}) {
        SCOPED_TRACE(bytes);
        const uint64_t header = (3ULL << 40U) | (1ULL << 22U) | (uint64_t(bytes) << 54U);
        words[0] = header;
        words[6] = 0x8877665544332211ULL;
        jetty_info.packed_head = 1U;
        queue.implicit_begin_head = 0U;
        queue.implicit_wqebbs = 1U;
        queue.implicit_active = true;
        queue.advance_implicit_sq();
        EXPECT_EQ(words[0], header | 1U | asc::simt::ASCCOMM_SIMT_FINAL_FLAGS);
        EXPECT_EQ(words[6], 0x8877665544332211ULL);
    }
}

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_NOTIFY_OPCODE_AND_COMMIT)
{
    make_work_queue();
    jetty_info.sq_depth = 8U;
    asc::simt::asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP> queue;
    queue.info_addr = reinterpret_cast<uint64_t>(&jetty_info);
    asc::simt::asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, channel.get_jetty_table(), 0U);
    asc::simt::asccomm_sge sge{0x2000U, 8U};
    asc::simt::detail::post_send_args<true> args{
        reinterpret_cast<GM_ADDR>(0x3000U), &sge, reinterpret_cast<GM_ADDR>(0x4000U), 0x12345678U};
    auto* words = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    for (uint32_t word = 0U; word < 12U; ++word) {
        words[word] = queue.build_notify_word(peer, args, word, 0U);
    }
    // Check the wire value directly: an incorrect shared expectation must not hide a bad opcode.
    EXPECT_EQ((words[0] >> 40U) & 0xFFU, 0x05U);
    EXPECT_EQ(words[7], 0x4000U);
    EXPECT_EQ(words[8], 0x12345678U);
    EXPECT_EQ(words[10], 8U);
    EXPECT_EQ(words[11], 0x2000U);
    const uint64_t header = words[0];
    jetty_info.packed_head = 2U;
    queue.implicit_begin_head = 0U;
    queue.implicit_wqebbs = 2U;
    queue.implicit_active = true;
    queue.advance_implicit_sq();
    EXPECT_EQ(words[0], header | 2U | asc::simt::ASCCOMM_SIMT_FINAL_FLAGS);
    EXPECT_EQ(words[8], 0x12345678U);
}

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_RESERVE_CROSSES_UINT32_MAX)
{
    make_work_queue();
    using queue_type = asc::simt::asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>;
    queue_type queue;
    queue.info_addr = reinterpret_cast<uint64_t>(&jetty_info);
    jetty_info.sq_depth = 8U;
    queue_type::batch_state state{};
    queue.stage_addr = reinterpret_cast<uint64_t>(&state);
    jetty_info.packed_head = 0xFFFFFFFFU;
    channel.set_completion_tail(0xFFFFFFFFU);
    // The last 32-bit cursor is a successful reservation, not the failure marker.
    EXPECT_EQ(queue.reserve_batch_sq(1U), 0xFFFFFFFFULL);
    EXPECT_EQ(queue.reserve_batch_sq(1U), 0ULL);
    EXPECT_EQ(queue.reserve_batch_sq(1U), 1ULL);
    EXPECT_EQ(state.failed, 0U);
    EXPECT_EQ(queue.reserve_batch_sq(8U), asc::simt::ASCCOMM_SIMT_INVALID_RESERVATION);
    EXPECT_EQ(state.failed, 1U);
    queue.stage_addr = 0U;
    EXPECT_EQ(queue.reserve_batch_sq(1U), asc::simt::ASCCOMM_SIMT_INVALID_RESERVATION);

    EXPECT_EQ(queue.reserve_implicit_sq<1000U>(1U), 0xFFFFFFFFULL);
    EXPECT_EQ(static_cast<uint32_t>(jetty_info.packed_head), 0U);
    auto* words = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    words[7U * 8U] = (3ULL << 40U) | (1ULL << 22U) | (8ULL << 54U);
    queue.advance_implicit_sq();
    EXPECT_EQ((words[7U * 8U] >> 54U) & 0x3FFU, 8U);
    EXPECT_EQ(words[7U * 8U] & 0xFFFFU, 0U);
    EXPECT_EQ(queue.reserve_implicit_sq<1000U>(1U), 0ULL);
}

using simt_queue = asc::simt::asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>;
using simt_peer = asc::simt::asccomm_peer<COMM_PROTOCOL_UB_CTP>;

void publish_write(simt_queue* queue, simt_peer* peer, bool immediate, int32_t* status)
{
    asc::simt::asccomm_coop_group group;
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    if (immediate) {
        status[group.thread_rank()] = queue->write_nbi<true>(group, *peer, dst, src, 8U);
    } else {
        status[group.thread_rank()] = queue->write_nbi<false>(group, *peer, dst, src, 8U);
        queue->ring_doorbell(group);
    }
}

// Expected words 1..7 even when the SQ slot contains stale data.
constexpr uint64_t padding_words[] = {
    (0x23456ULL << 32U) | 77U, 0x5566778811223344ULL, 0xDDEEFF0099AABBCCULL, 0x654321U, 0U, 1U, 0U};

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_ZERO_SGE_DWQE)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    auto* sq = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    for (bool immediate : {false, true}) {
        SCOPED_TRACE(immediate);
        channel.set_packed_head(UINT32_MAX - 1U, 3U);
        channel.set_completion_tail(UINT32_MAX - 1U);
        simt_queue::batch_state state{};
        simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
        jetty_info.sq_depth = 8U;
        jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
        mmio.fill(UINT64_MAX);
        std::memset(sq, 0xFF, 8U * JETTY_WQE_SIZE);
        // A nonempty publication must use the peer or the WQE even without channel metadata.
        queue.channel = 0U;
        std::array<int32_t, 32> status{};
        status.fill(-1);
        AscendC::Simt::VF_CALL<publish_write>(AscendC::Simt::Dim3(32), &queue, &peer, immediate, status.data());
        for (auto rc : status)
            ASSERT_EQ(rc, 0);
        EXPECT_EQ(channel.get_packed_head(), (4ULL << 32U) | 1U);
        EXPECT_EQ(jetty_info.packed_head, channel.get_packed_head());
        EXPECT_EQ(sq[48], asc::simt::ASCCOMM_SIMT_WRITE_HEADER | asc::simt::ASCCOMM_SIMT_FINAL_FLAGS | 0xFFFFU);
        // PI and the physical SQ both wrap. DWQE remains contiguous.
        EXPECT_EQ(mmio[0], (3ULL << 40U) | 1U);
        EXPECT_EQ(mmio[8], (3ULL << 40U) | 0x300D0000ULL | 2U);
        EXPECT_EQ(std::memcmp(sq + 56, mmio.data(), 64U), 0);
        EXPECT_EQ(std::memcmp(sq, mmio.data() + 8U, 64U), 0);
        for (auto offset : {1U, 9U})
            EXPECT_EQ(std::memcmp(mmio.data() + offset, padding_words, sizeof(padding_words)), 0);
        EXPECT_EQ(mmio[16], UINT64_MAX);
    }
}

void publish_pending(simt_queue* queue) { queue->ring_doorbell(asc::simt::asccomm_coop_group{}); }

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_SCALAR_DEFERRED_DOORBELL)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    simt_queue queue(&jetty_info, nullptr, channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    ASSERT_EQ(queue.write_nbi<false>(asc::simt::asccomm_coop_thread{}, peer, dst, src, 8U), 0);
    EXPECT_EQ(channel.get_packed_head(), 0U);
    AscendC::Simt::VF_CALL<publish_pending>(AscendC::Simt::Dim3(32), &queue);
    EXPECT_EQ(channel.get_packed_head(), (1ULL << 32U) | 3U);
    EXPECT_EQ(std::memcmp(channel.sq_buffer.data() + JETTY_WQE_SIZE, mmio.data(), 128U), 0);
    for (auto offset : {1U, 9U}) {
        EXPECT_EQ(std::memcmp(mmio.data() + offset, padding_words, sizeof(padding_words)), 0);
    }
    AscendC::Simt::VF_CALL<publish_pending>(AscendC::Simt::Dim3(32), &queue);
    EXPECT_EQ(channel.get_packed_head(), (1ULL << 32U) | 3U);
}

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_EMPTY_DOORBELL)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    mmio.fill(UINT64_MAX);
    channel.set_packed_head(7U, 3U);
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    const auto head = channel.get_packed_head();
    const auto sq = channel.sq_buffer;
    const auto db = mmio;
    AscendC::Simt::VF_CALL<publish_pending>(AscendC::Simt::Dim3(32), &queue);
    EXPECT_EQ(jetty_info.packed_head, head);
    EXPECT_EQ(channel.get_packed_head(), head);
    EXPECT_EQ(channel.sq_buffer, sq);
    EXPECT_EQ(mmio, db);
}

} // namespace
