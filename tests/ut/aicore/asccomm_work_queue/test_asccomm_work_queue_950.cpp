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
// Observe a device trap in this CPU test and inspect queue state at the fault.
struct jetty_test_trap {};
#define trap() \
    throw jetty_test_trap {}
#include "asccomm_work_queue/asccomm_work_queue.h"
#undef trap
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
// Bind popcount only for the queue under test: CPU SDKs may declare or define the intrinsic.
#define __popc(value) __builtin_popcount(value)
#define asc_shfl test_warp_shuffle
#include "asccomm_work_queue/asccomm_work_queue_simt.h"
#undef asc_shfl
#undef __popc
#undef __CCE__
#undef __uni
#undef __forceinline__

// Derive the lane ID from the simulated thread index.
inline int32_t laneid() { return threadIdx.x % 32U; }

using namespace asc;

namespace {

constexpr uint32_t JETTY_SQ_DEPTH = 10;
constexpr uint32_t JETTY_WQE_SIZE = 64;
constexpr uint32_t JETTY_CQE_SIZE = 64;
constexpr uint32_t JETTY_BUFFER_NUM = 2;

class jetty_channel_resource {
public:
    explicit jetty_channel_resource(uint32_t depth = JETTY_SQ_DEPTH)
        : sq_buffer(depth * JETTY_WQE_SIZE, 0), cq_buffer(depth * JETTY_CQE_SIZE, 0)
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
        sq_ctx.contextInfo.ubJfs.sqDepth = depth;
        sq_ctx.contextInfo.ubJfs.tpID = 77U;
        const std::array<uint32_t, 4> remote_eid = {0x11223344U, 0x55667788U, 0x99AABBCCU, 0xDDEEFF00U};
        std::memcpy(sq_ctx.contextInfo.ubJfs.remoteEID, remote_eid.data(), remote_eid.size() * sizeof(uint32_t));

        cq_ctx.type = CQ_CONTEXT_TYPE_UB_JFC;
        cq_ctx.contextInfo.ubJfc.scqVa = reinterpret_cast<uint64_t>(cq_buffer.data());
        cq_ctx.contextInfo.ubJfc.tailAddr = reinterpret_cast<uint64_t>(&cq_tail);
        cq_ctx.contextInfo.ubJfc.dbVa = reinterpret_cast<uint64_t>(&cq_doorbell);
        cq_ctx.contextInfo.ubJfc.cqeSize = JETTY_CQE_SIZE;
        cq_ctx.contextInfo.ubJfc.cqDepth = depth;
    }

    GM_ADDR get_jetty_table() { return reinterpret_cast<GM_ADDR>(jetty_table.data()); }

    void set_packed_head(uint32_t sqHead, uint32_t expected_cqe_cnt)
    {
        sq_packed_head = static_cast<uint64_t>(sqHead) | (static_cast<uint64_t>(expected_cqe_cnt) << 32U);
    }

    uint64_t get_packed_head() const { return sq_packed_head; }

    uint32_t get_sq_doorbell() const { return sq_doorbell; }

    void set_completion_tail(uint32_t tail) { completion_tail = tail; }

    uint32_t get_cq_doorbell() const { return cq_doorbell; }

    uint8_t sq_flags(uint32_t slot) const { return sq_buffer[slot * JETTY_WQE_SIZE + 2U]; }

    void set_cqe_header(uint32_t slot, uint32_t header, uint32_t completed_block = 0U)
    {
        uint8_t* entry = cq_buffer.data() + slot * JETTY_CQE_SIZE;
        std::memcpy(entry, &header, sizeof(header));
        std::memcpy(entry + sizeof(header), &completed_block, sizeof(completed_block));
    }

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
        asccomm_work_queue<COMM_PROTOCOL_UB_CTP> queue(&jetty_info, channel.get_jetty_table(), 0U);
        // Metadata initialization and SIMD staging are separate bindings. The
        // staging event belongs to this test and is not SIMT batch bookkeeping.
        queue.set_wqe_buff(ubuf_sqe.data(), EVENT_ID0);
        return queue;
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

    // The test queue has only 10 CQEs, while the implementation polls once the near-full
    // threshold (10) is reached. Model hardware progress before the second post so the test
    // exercises submission and commit accounting without CQ polling.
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

constexpr wqe_config CUSTOM_WRITE_CFG = {6, 0, 1, 1, 0, 0};
constexpr wqe_config CUSTOM_VALUE_CFG = {6, 0, 1, 1, 1, 1};
constexpr wqe_config DRAIN_WRITE_CFG = {5, 1, 0, 1, 0, 1};

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_CONFIG_AND_BATCH_DRAIN)
{
    jetty_channel_resource resource(128U);
    auto table = resource.get_jetty_table();
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, table, 0U);
    asccomm_work_queue<> queue(&jetty_info, table, 0U);
    queue.set_wqe_buff(ubuf_sqe.data(), EVENT_ID0);
    auto dst = reinterpret_cast<GM_ADDR>(0x1008U);
    auto src = reinterpret_cast<GM_ADDR>(0x2008U);
    auto notify = reinterpret_cast<GM_ADDR>(0x1038U);
    int32_t ret = queue.write_nbi<false, CUSTOM_WRITE_CFG>(peer, dst, src, 8U);
    ASSERT_EQ(ret, ASCCOMM_SUCCESS);
    ret = queue.write_with_notify_nbi<false, CUSTOM_WRITE_CFG>(peer, dst, src, 8U, notify, 1U);
    ASSERT_EQ(ret, ASCCOMM_SUCCESS);
    EXPECT_EQ(resource.get_sq_doorbell(), 0U);
    resource.set_cqe_header(0U, 1U << 2U, 0U);
    resource.set_cqe_header(1U, 1U << 2U, 2U);
    resource.set_cqe_header(2U, 1U << 2U, 3U);
    ret = queue.write_value_nbi<uint64_t, true, CUSTOM_VALUE_CFG>(peer, dst, 1U);
    ASSERT_EQ(ret, ASCCOMM_SUCCESS);
    EXPECT_EQ(resource.sq_flags(0U), 0x36U);
    EXPECT_EQ(resource.sq_flags(1U), 0x36U);
    EXPECT_EQ(resource.sq_flags(3U), 0x76U);
    EXPECT_EQ(resource.get_sq_doorbell(), 4U);
    EXPECT_EQ(resource.get_cq_doorbell(), 3U);
    EXPECT_EQ(resource.get_packed_head(), (3ULL << 32U) | 4U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_DRAIN_RETURNS_CQE_ERROR_AND_TRAPS_ON_TIMEOUT)
{
    jetty_channel_resource resource(128U);
    auto table = resource.get_jetty_table();
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, table, 0U);
    asccomm_work_queue<> queue(&jetty_info, table, 0U);
    queue.set_wqe_buff(ubuf_sqe.data(), EVENT_ID0);
    resource.set_cqe_header(0U, (1U << 24U) | (1U << 2U));
    auto dst = reinterpret_cast<GM_ADDR>(0x1008U);
    auto src = reinterpret_cast<GM_ADDR>(0x2008U);
    int32_t ret = queue.write_nbi(peer, dst, src, 8U);
    EXPECT_EQ(ret, ASCCOMM_SUCCESS);
    EXPECT_EQ(queue.drain<1000>(), ASCCOMM_FAILED);
    resource.set_cqe_header(0U, 0U);
    EXPECT_THROW(queue.drain<0>(), jetty_test_trap);
    EXPECT_EQ(resource.get_sq_doorbell(), 1U);
    EXPECT_EQ(resource.get_cq_doorbell(), 0U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_NOTIFY_DRAIN)
{
    jetty_channel_resource resource(128U);
    auto table = resource.get_jetty_table();
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, table, 0U);
    asccomm_work_queue<> queue(&jetty_info, table, 0U);
    queue.set_wqe_buff(ubuf_sqe.data(), EVENT_ID0);
    auto dst = reinterpret_cast<GM_ADDR>(0x1008U);
    auto src = reinterpret_cast<GM_ADDR>(0x2008U);
    auto notify = reinterpret_cast<GM_ADDR>(0x1038U);
    resource.set_cqe_header(0U, 1U << 2U, 1U);
    ASSERT_EQ((queue.write_with_notify_nbi<true, DRAIN_WRITE_CFG>(peer, dst, src, 8U, notify, 42U)), ASCCOMM_SUCCESS);
    uint64_t notify_fields[2]{};
    std::memcpy(
        notify_fields, resource.sq_buffer.data() + sizeof(asccomm_urma_sqe_ctx) + sizeof(uint64_t),
        sizeof(notify_fields));
    EXPECT_EQ(notify_fields[0], reinterpret_cast<uint64_t>(notify));
    EXPECT_EQ(notify_fields[1], 42U);
    EXPECT_EQ(resource.get_packed_head(), (1ULL << 32U) | 2U);
    EXPECT_EQ(resource.get_sq_doorbell(), 2U);
    EXPECT_EQ(resource.get_cq_doorbell(), 1U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_BATCH_DRAIN_TRAPS_ON_EARLIER_CQE)
{
    jetty_channel_resource resource(128U);
    auto table = resource.get_jetty_table();
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, table, 0U);
    asccomm_work_queue<> queue(&jetty_info, table, 0U);
    queue.set_wqe_buff(ubuf_sqe.data(), EVENT_ID0);
    auto dst = reinterpret_cast<GM_ADDR>(0x1008U);
    auto src = reinterpret_cast<GM_ADDR>(0x2008U);
    ASSERT_EQ(queue.write_nbi<false>(peer, dst, src, 8U), ASCCOMM_SUCCESS);
    resource.set_cqe_header(0U, (1U << 24U) | (1U << 2U));
    resource.set_cqe_header(1U, 1U << 2U);
    EXPECT_THROW((queue.write_nbi<true, DRAIN_WRITE_CFG>(peer, dst, src, 8U)), jetty_test_trap);
    EXPECT_EQ(resource.get_sq_doorbell(), 2U);
    EXPECT_EQ(resource.get_cq_doorbell(), 0U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_RECLAIM_PRESERVES_WRITE_RESULT_ON_CQE_ERROR)
{
    jetty_channel_resource resource(128U);
    resource.set_packed_head(118U, 118U);
    resource.set_cqe_header(0U, (1U << 16U) | (1U << 2U));
    auto table = resource.get_jetty_table();
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, table, 0U);
    asccomm_work_queue<> queue(&jetty_info, table, 0U);
    queue.set_wqe_buff(ubuf_sqe.data(), EVENT_ID0);
    EXPECT_EQ(
        queue.write_nbi(peer, reinterpret_cast<GM_ADDR>(0x1008U), reinterpret_cast<GM_ADDR>(0x2008U), 8U),
        ASCCOMM_SUCCESS);
    EXPECT_EQ(resource.get_packed_head(), (119ULL << 32U) | 119U);
    EXPECT_EQ(resource.get_sq_doorbell(), 119U);
    EXPECT_EQ(resource.get_cq_doorbell(), 0U);
}

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_SQE_OWNER_STAYS_ZERO_ACROSS_WRAP)
{
    channel.set_packed_head(7U, 0U);
    auto queue = make_work_queue();
    jetty_info.sq_depth = 8U;
    jetty_info.cq_depth = 16U;
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, channel.get_jetty_table(), 0U);
    for (uint32_t pi : {7U, 8U}) {
        auto* staging = reinterpret_cast<uint64_t*>(ubuf_sqe.data());
        staging[0] = ~0ULL;
        ASSERT_EQ(
            queue.write_nbi<false>(peer, reinterpret_cast<GM_ADDR>(0x1000U), reinterpret_cast<GM_ADDR>(0x2000U), 8U),
            ASCCOMM_SUCCESS);
        EXPECT_EQ(jetty_info.sq_head, pi + 1U);
        EXPECT_EQ((staging[0] >> 31U) & 1U, 0U);
    }
}

using simt_queue = asc::simt::asccomm_work_queue<>;
using simt_peer = simt_queue::peer_info;

constexpr wqe_config request_cqe{1U, 0U, 0U, 1U, 0U, 0U};

void issue_indexed_write(simt_queue* queue, simt_peer* peer, uint32_t pi, uint32_t n, int32_t* status)
{
    asc::simt::asccomm_coop_warp group;
    const uint32_t lane = group.thread_rank();
    // Non-prefix lanes deliberately carry nonzero descriptors; only [0, n) contributes.
    asc::simt::asccomm_sge sge{0x2000ULL + 64U * lane, 32U + lane};
    const auto rc = queue->write_nbi<request_cqe>(group, pi, *peer, reinterpret_cast<GM_ADDR>(0x1000U), n, sge);
    if (lane == 0U)
        *status = rc;
}

void drain_indexed(simt_queue* queue, uint32_t sq, uint32_t cq, int32_t* status)
{
    asc::simt::asccomm_coop_warp group;
    const auto rc = queue->drain_until<0U>(group, sq, cq);
    if (group.thread_rank() == 0U)
        *status = rc;
}

TEST_F(asccomm_jetty_test_suite, INDEXED_WRITE_PUBLISH_AND_RECLAIM_ACROSS_WRAP)
{
    static_assert(simt_queue::num_slots(0) == 0 && simt_queue::num_slots(14) == 0);
    static_assert(simt_queue::num_slots<asccomm_urma_op_code::WRITE_WITH_NOTIFY>(11) == 4);
    static_assert(simt_queue::num_slots<asccomm_urma_op_code::WRITE_WITH_NOTIFY>(12) == 0);
    constexpr uint32_t pi = UINT32_MAX;
    for (uint32_t n : {1U, 2U, 6U, 12U, 13U}) {
        SCOPED_TRACE(n);
        channel.set_packed_head(pi, 0U);
        channel.set_completion_tail(pi);
        channel.set_cq_tail(0U);
        auto publisher = make_work_queue();
        jetty_info.sq_depth = jetty_info.cq_depth = 8U;
        simt_queue::batch_state state{};
        simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
        simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
        const uint32_t slots = (48U + 16U * n + 63U) / 64U;
        ASSERT_EQ(simt_queue::num_slots(n), slots);
        int32_t rc = -2;
        AscendC::Simt::VF_CALL<issue_indexed_write>(AscendC::Simt::Dim3(32), &queue, &peer, pi, n, &rc);
        ASSERT_EQ(rc, 0);
        auto* words = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
        const auto word = [&](uint32_t offset) { return words[(56U + offset) % 64U]; };
        EXPECT_EQ(word(0) & 0xffffU, (pi + slots - 1U) & 0xffffU);
        EXPECT_EQ((word(0) >> 21U) & 1U, 1U);
        EXPECT_EQ((word(1) >> 24U) & 0xffU, n);
        for (uint32_t i = 0; i < n; ++i) {
            EXPECT_EQ(word(6U + 2U * i), 32U + i);
            EXPECT_EQ(word(7U + 2U * i), 0x2000U + 64U * i);
        }
        ASSERT_EQ(jetty_info.sq_head, pi);
        ASSERT_EQ(jetty_info.expected_cq_head, 0U);
        publisher.ring_doorbell(pi + slots, 1U);
        EXPECT_EQ(channel.get_sq_doorbell(), pi + slots);
        EXPECT_EQ(jetty_info.expected_cq_head, 1U);
        // Supply the inclusive completed index explicitly: this exercises software reclamation.
        auto* cqe = reinterpret_cast<uint32_t*>(channel.cq_buffer.data());
        cqe[0] = 1U << 2U;
        cqe[1] = (pi + slots - 1U) & 7U;
        AscendC::Simt::VF_CALL<drain_indexed>(AscendC::Simt::Dim3(32), &queue, 6U, 8U, &rc);
        EXPECT_EQ(rc, 0);
        EXPECT_EQ(queue.get_sq_ci(), pi + slots);
        EXPECT_EQ(queue.get_cq_ci(), 1U);
    }
}

TEST_F(asccomm_jetty_test_suite, INDEXED_NOP_AND_UNREACHABLE_CAPACITY)
{
    auto publisher = make_work_queue();
    jetty_info.sq_depth = jetty_info.cq_depth = 8U;
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    publisher.write_nop_nbi<request_cqe>(0U);
    const auto header = *reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    EXPECT_EQ((header >> 40U) & 0xffU, static_cast<uint64_t>(asccomm_urma_op_code::NOP));
    EXPECT_EQ((header >> 21U) & 1U, 1U);
    EXPECT_EQ(jetty_info.packed_head, 0U);
    publisher.ring_doorbell(1U, 1U);
    publisher.ring_doorbell(1U, 1U);
    EXPECT_EQ(channel.get_packed_head(), (1ULL << 32U) | 1U);
    int32_t rc = 0;
    AscendC::Simt::VF_CALL<drain_indexed>(AscendC::Simt::Dim3(32), &queue, 7U, 0U, &rc);
    EXPECT_EQ(rc, -1);
    AscendC::Simt::VF_CALL<drain_indexed>(AscendC::Simt::Dim3(32), &queue, 0U, 9U, &rc);
    EXPECT_EQ(rc, -1);
    // A zero polling budget leaves the unready CQE and both consumer cursors untouched.
    AscendC::Simt::VF_CALL<drain_indexed>(AscendC::Simt::Dim3(32), &queue, 6U, 8U, &rc);
    EXPECT_EQ(rc, -1);
    EXPECT_EQ(queue.get_sq_ci(), 0U);
    EXPECT_EQ(queue.get_cq_ci(), 0U);
}

void issue_sparse_write(simt_queue* queue, simt_peer* peer, asc::simt::asccomm_sge* sges, int32_t* status)
{
    asc::simt::asccomm_coop_warp group;
    const int32_t rc = queue->write_nbi<13U, false>(group, *peer, reinterpret_cast<GM_ADDR>(0x1000U), sges);
    if (group.thread_rank() == 0U)
        *status = rc;
}

void publish_indexed(simt_queue* queue, uint32_t end_pi)
{
    auto tile = cooperative_groups::tiled_partition<16>(cooperative_groups::this_thread_block());
    if (threadIdx.x < 16U)
        queue->ring_doorbell(tile, end_pi, 2U);
}

void publish_automatic(simt_queue* queue) { queue->ring_doorbell(asc::simt::asccomm_coop_warp{}); }

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_COMPLETE_DWQE)
{
    // The MMIO window is exactly the aligned 128 bytes preceding dbVa.
    alignas(128) std::array<uint64_t, 32> mmio;
    channel.set_packed_head(5U, 3U);
    make_work_queue();
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    auto* sq = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    for (bool indexed : {false, true}) {
        SCOPED_TRACE(indexed);
        mmio.fill(UINT64_MAX);
        jetty_info.sq_head = 5U;
        jetty_info.expected_cq_head = 3U;
        if (indexed) {
            AscendC::Simt::VF_CALL<publish_indexed>(AscendC::Simt::Dim3(32), &queue, 7U);
        } else {
            state.wqebb_count = 2U;
            state.last_offset = 0U;
            AscendC::Simt::VF_CALL<publish_automatic>(AscendC::Simt::Dim3(32), &queue);
        }
        // Two publication NOPs straddle the SQ boundary; DWQE is contiguous.
        ASSERT_EQ(jetty_info.sq_head, 9U);
        ASSERT_EQ(jetty_info.expected_cq_head, indexed ? 5U : 4U);
        EXPECT_EQ(channel.get_packed_head(), jetty_info.packed_head);
        EXPECT_EQ(mmio[0], asc::simt::ASCCOMM_SIMT_NOP_HEADER | 9U);
        EXPECT_EQ(mmio[8], asc::simt::ASCCOMM_SIMT_NOP_HEADER | asc::simt::ASCCOMM_SIMT_NOP_PUBLISH_FLAGS | 10U);
        EXPECT_EQ(sq[7U * 8U], mmio[0]);
        EXPECT_EQ(sq[0], mmio[8]);
        for (unsigned i = 0; i < 16; ++i)
            if (i != 0 && i != 8)
                EXPECT_EQ(mmio[i], 0U);
        EXPECT_EQ(mmio[16], UINT64_MAX);
    }
    mmio.fill(UINT64_MAX);
    const uint64_t before = jetty_info.packed_head;
    // A short group cannot fill the line. Both overloads must leave the pending
    // batch, software cursors and the entire MMIO window untouched.
    state.wqebb_count = 1U;
    asc::simt::asccomm_coop_thread scalar;
    queue.ring_doorbell(scalar, 11U, 1U);
    queue.ring_doorbell(scalar);
    EXPECT_EQ(state.wqebb_count, 1U);
    EXPECT_EQ(jetty_info.packed_head, before);
    EXPECT_EQ(channel.get_packed_head(), before);
    for (auto word : mmio)
        EXPECT_EQ(word, UINT64_MAX);
}

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_SPARSE_WRITE_AND_TAIL_ACK_ACROSS_WRAP)
{
    channel.set_packed_head(0xFFFFFFFFU, 3U);
    channel.set_completion_tail(0xFFFFFFFFU);
    make_work_queue();
    jetty_info.sq_depth = 8U;
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    asc::simt::asccomm_sge sges[13]{};
    sges[0] = {0U, 4U};
    sges[2] = {0x2000U, 8U};
    sges[5] = {0x3000U, 0U};
    sges[12] = {0x4000U, 16U};
    int32_t status = -2;
    AscendC::Simt::VF_CALL<issue_sparse_write>(AscendC::Simt::Dim3(32), &queue, &peer, sges, &status);
    ASSERT_EQ(status, 0);
    ASSERT_EQ(state.wqebb_count, 2U);
    auto* words = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    const uint32_t begin = 7U * 8U;
    EXPECT_EQ((words[begin + 1U] >> 24U) & 0xFFU, 2U);
    EXPECT_EQ(words[begin + 6U], 8U);
    EXPECT_EQ(words[begin + 7U], 0x2000U);
    EXPECT_EQ(words[0], 16U);
    EXPECT_EQ(words[1], 0x4000U);
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    EXPECT_EQ(words[begin] & asc::simt::ASCCOMM_SIMT_FINAL_FLAGS, asc::simt::ASCCOMM_SIMT_FINAL_FLAGS);
    EXPECT_EQ(jetty_info.sq_head, 1U);
    EXPECT_EQ(jetty_info.expected_cq_head, 4U);
    EXPECT_EQ(channel.get_sq_doorbell(), 0U);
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
        // Implicit reservation takes exactly the one WQEBB occupied by the inline WQE.
        // The former implicit_payload_wqebbs duplicated this count.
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
    // The notify WQE occupies both reserved WQEBBs, so implicit_wqebbs also gives its actual size.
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

} // namespace
