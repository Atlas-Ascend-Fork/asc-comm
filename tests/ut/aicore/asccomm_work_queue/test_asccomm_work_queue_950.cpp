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
#include "hcomm/hcomm_common.h"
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
        channel.localBufferNum = JETTY_BUFFER_NUM;
        channel.localBufferAddr = local_buffers.data();
        local_buffers.back().type = REGED_BUFFER_RMA;
        local_buffers.back().bufferInfo.rma.addr = 0x3000U;
        local_buffers.back().bufferInfo.rma.size = 0x1000U;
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
    std::array<RegedBufferEntity, JETTY_BUFFER_NUM> local_buffers = {};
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
    channel.set_cq_tail(4U);
    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> workQueue = make_work_queue();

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

TEST_F(asccomm_jetty_test_suite, AIV_JETTY_RECLAIM_FAILURE_STOPS_WRITE)
{
    jetty_channel_resource resource(128U);
    resource.set_packed_head(128U, 128U);
    resource.set_cqe_header(0U, (1U << 16U) | (1U << 2U));
    auto table = resource.get_jetty_table();
    asccomm_peer<COMM_PROTOCOL_UB_CTP> peer(&peer_info, table, 0U);
    asccomm_work_queue<> queue(&jetty_info, table, 0U);
    queue.set_wqe_buff(ubuf_sqe.data(), EVENT_ID0);
    EXPECT_EQ(
        queue.write_nbi(peer, reinterpret_cast<GM_ADDR>(0x1008U), reinterpret_cast<GM_ADDR>(0x2008U), 8U),
        ASCCOMM_FAILED);
    EXPECT_EQ(resource.get_packed_head(), (128ULL << 32U) | 128U);
    EXPECT_EQ(resource.get_sq_doorbell(), 0U);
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

TEST_F(asccomm_jetty_test_suite, INDEXED_WRITE_REJECTS_INVALID_SGE_COUNT)
{
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    const auto before = channel.sq_buffer;
    for (uint32_t n : {0U, 14U}) {
        SCOPED_TRACE(n);
        int32_t rc = -2;
        AscendC::Simt::VF_CALL<issue_indexed_write>(AscendC::Simt::Dim3(32), &queue, &peer, 0U, n, &rc);
        EXPECT_EQ(rc, -1);
        EXPECT_EQ(channel.sq_buffer, before);
    }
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
        EXPECT_EQ(publisher.get_sq_ci(), pi + slots);
        EXPECT_EQ(publisher.get_cq_ci(), 1U);
        auto restored = make_work_queue();
        EXPECT_EQ(restored.get_sq_ci(), pi + slots);
        EXPECT_EQ(restored.get_cq_ci(), 1U);
    }
}

// Expected words 1..7 even when the SQ slot contains stale data.
constexpr uint64_t padding_words[] = {
    (0x23456ULL << 32U) | 77U, 0x5566778811223344ULL, 0xDDEEFF0099AABBCCULL, 0x654321U, 0U, 1U, 0U};

TEST_F(asccomm_jetty_test_suite, INDEXED_NOP_AND_UNREACHABLE_CAPACITY)
{
    auto publisher = make_work_queue();
    jetty_info.sq_depth = jetty_info.cq_depth = 8U;
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    publisher.write_nop_nbi<ASCCOMM_JETTY_DEFAULT_CFG>(0U);
    const auto* pad = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());
    EXPECT_EQ((pad[0] >> 40U) & 0xffU, static_cast<uint64_t>(asccomm_urma_op_code::WRITE));
    EXPECT_EQ((pad[0] >> 16U) & 0xffU, 0x2DU);
    EXPECT_EQ(std::memcmp(pad + 1, padding_words, sizeof(padding_words)), 0);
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

TEST_F(asccomm_jetty_test_suite, INDEXED_PADDING_FOLLOWS_REBOUND_QUEUE)
{
    // Positioned padding also works without a SIMD staging buffer or event.
    asccomm_work_queue<COMM_PROTOCOL_UB_CTP> publisher(&jetty_info, channel.get_jetty_table(), 0U);
    publisher.write_nop_nbi(1U);
    const auto* first = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data() + JETTY_WQE_SIZE);
    EXPECT_EQ(std::memcmp(first + 1, padding_words, sizeof(padding_words)), 0);
    jetty_channel_resource other(8U);
    other.remote_buffers.back().bufferInfo.rma.protectionInfo.memInfo.ub.tokenValue = 0x1234U;
    decltype(jetty_info) info{};
    simt_queue::batch_state state{};
    simt_queue second(&info, reinterpret_cast<uint8_t*>(&state), other.get_jetty_table(), 0U);
    publisher.set_wq_buff(&info);
    std::memset(other.sq_buffer.data(), 0xFF, JETTY_WQE_SIZE);
    publisher.write_nop_nbi(8U);
    const auto* pad = reinterpret_cast<const uint64_t*>(other.sq_buffer.data());
    EXPECT_EQ(pad[0] & 0xFFFFFFU, (1U << 16U) | 8U);
    EXPECT_EQ(pad[4], 0x1234U);
    EXPECT_EQ(pad[5], 0U);
    EXPECT_EQ(pad[6], 1U);
    EXPECT_EQ(pad[7], 0U);
    EXPECT_EQ(channel.sq_flags(0U), 0U);
    EXPECT_EQ(info.packed_head, 0U);
    // Reinitializing and rebinding the same channel can change its registered buffer.
    other.remote_buffers.back().bufferInfo.rma.protectionInfo.memInfo.ub.tokenValue = 0x5678U;
    publisher.set_wq_buff(&info);
    publisher.write_nop_nbi(9U);
    EXPECT_EQ(pad[8U + 4U], 0x5678U);
}

void issue_sparse_write(simt_queue* queue, simt_peer* peer, asc::simt::asccomm_sge* sges, int32_t* status)
{
    asc::simt::asccomm_coop_warp group;
    const int32_t rc = queue->write_nbi<13U, false>(group, *peer, reinterpret_cast<GM_ADDR>(0x1000U), sges);
    if (group.thread_rank() == 0U)
        *status = rc;
}

// CPU tile.sync() is only a fence. Synchronize both test tiles at the same barriers.
struct test_tile16 {
    uint32_t size() const { return 16U; }
    uint32_t thread_rank() const { return threadIdx.x % 16U; }
    void sync() const { asc_syncthreads(); }
};

void publish_indexed(simt_queue* queue, simt_queue* other, uint32_t end_pi)
{
    test_tile16 tile;
    (threadIdx.x < 16U ? queue : other)->ring_doorbell(tile, end_pi, 1U);
}

void publish_automatic(simt_queue* queue) { queue->ring_doorbell(asc::simt::asccomm_coop_group{}); }

void try_immediate_write(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    asc::simt::asccomm_coop_group group;
    status[group.thread_rank()] = queue->write_nbi<true>(
        group, *peer, reinterpret_cast<GM_ADDR>(0x1000U), reinterpret_cast<GM_ADDR>(0x2000U), 8U);
}

TEST_F(asccomm_jetty_test_suite, SIMT_ATTACH_IMMEDIATE_USES_PEER)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    simt_queue::batch_state state{};
    simt_queue init(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    simt_queue attached(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    // Publication must not re-read channel metadata, even when the caller only attached.
    channel.channel.remoteBufferAddr = nullptr;
    std::array<int32_t, 32> status{};
    AscendC::Simt::VF_CALL<try_immediate_write>(AscendC::Simt::Dim3(32), &attached, &peer, status.data());
    for (auto rc : status)
        ASSERT_EQ(rc, 0);
    EXPECT_EQ(init.get_sq_pi(), 3U);
    EXPECT_EQ(init.get_cq_pi(), 1U);
    EXPECT_EQ(mmio[0], asc::simt::ASCCOMM_SIMT_PAD_HEADER | 3U);
    EXPECT_EQ(std::memcmp(mmio.data() + 1, padding_words, sizeof(padding_words)), 0);
    EXPECT_EQ(std::memcmp(mmio.data() + 9, padding_words, sizeof(padding_words)), 0);
    const auto* sq = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());
    for (auto slot : {1U, 2U})
        EXPECT_EQ(std::memcmp(sq + slot * 8U + 1U, padding_words, sizeof(padding_words)), 0);
}

TEST_F(asccomm_jetty_test_suite, SIMT_EMPTY_PUBLICATION_SKIPS_DOORBELL)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    simt_queue attached(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    const auto before = channel.sq_buffer;
    const auto check_empty = [&](simt_queue& q) {
        AscendC::Simt::VF_CALL<publish_automatic>(AscendC::Simt::Dim3(32), &q);
        EXPECT_EQ(jetty_info.packed_head, 0U);
        EXPECT_EQ(channel.get_packed_head(), 0U);
        EXPECT_EQ(channel.sq_buffer, before);
        for (auto word : mmio)
            EXPECT_EQ(word, 0U);
    };
    check_empty(attached);
    check_empty(queue);
    // Indexed publication of an empty prefix also leaves both queues untouched.
    queue.ring_doorbell(test_tile16{}, 0U, 0U);
    EXPECT_EQ(jetty_info.packed_head, 0U);
    EXPECT_EQ(channel.sq_buffer, before);
    for (auto word : mmio) {
        EXPECT_EQ(word, 0U);
    }
}

TEST_F(asccomm_jetty_test_suite, SIMT_JETTY_COMPLETE_DWQE)
{
    // The MMIO window is exactly the aligned 128 bytes preceding dbVa.
    alignas(128) std::array<uint64_t, 32> mmio;
    channel.set_packed_head(5U, 3U);
    channel.set_completion_tail(5U);
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    auto* sq = reinterpret_cast<uint64_t*>(channel.sq_buffer.data());
    for (bool indexed : {false, true}) {
        SCOPED_TRACE(indexed);
        mmio.fill(UINT64_MAX);
        std::memset(sq + 7U * 8U, 0xFF, 64U);
        std::memset(sq, 0xFF, 64U);
        jetty_info.sq_head = 5U;
        jetty_info.expected_cq_head = 3U;
        simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
        int32_t status = -2;
        if (indexed) {
            AscendC::Simt::VF_CALL<issue_indexed_write>(AscendC::Simt::Dim3(32), &queue, &peer, 5U, 2U, &status);
        } else {
            asc::simt::asccomm_sge sges[13]{{0x2000U, 8U}, {0x4000U, 16U}};
            AscendC::Simt::VF_CALL<issue_sparse_write>(AscendC::Simt::Dim3(32), &queue, &peer, sges, &status);
        }
        ASSERT_EQ(status, 0);
        // A different group attaches after the producer and its peer have gone away.
        peer_info = {};
        simt_queue publisher(&jetty_info, reinterpret_cast<uint8_t*>(&state));
        if (indexed) {
            // The CPU shuffle uses a full block barrier. Exercise two independent 16-lane tiles.
            jetty_channel_resource other(8U);
            auto other_info = jetty_info;
            alignas(128) std::array<uint64_t, 32> other_mmio{};
            simt_queue::batch_state other_state{};
            simt_queue other_queue(&other_info, reinterpret_cast<uint8_t*>(&other_state), other.get_jetty_table(), 0U);
            other_info.sq_depth = 8U;
            other_info.sq_head = 5U;
            other_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&other_mmio[16]);
            std::memcpy(other.sq_buffer.data(), channel.sq_buffer.data(), other.sq_buffer.size());
            reinterpret_cast<uint64_t*>(other.sq_buffer.data())[5U * 8U + 2U] = 0x1234U;
            AscendC::Simt::VF_CALL<publish_indexed>(AscendC::Simt::Dim3(32), &publisher, &other_queue, 7U);
            EXPECT_EQ(other_mmio[2], 0x1234U);
            EXPECT_EQ(other_mmio[10], 0x1234U);
        } else {
            AscendC::Simt::VF_CALL<publish_automatic>(AscendC::Simt::Dim3(32), &publisher);
        }
        // Two padding WRITEs straddle the SQ boundary; DWQE is contiguous.
        ASSERT_EQ(jetty_info.sq_head, 9U);
        ASSERT_EQ(jetty_info.expected_cq_head, 4U);
        EXPECT_EQ(channel.get_packed_head(), jetty_info.packed_head);
        EXPECT_EQ(mmio[0], asc::simt::ASCCOMM_SIMT_PAD_HEADER | 9U);
        EXPECT_EQ(mmio[8], asc::simt::ASCCOMM_SIMT_PAD_HEADER | asc::simt::ASCCOMM_SIMT_PAD_PUBLISH_FLAGS | 10U);
        EXPECT_EQ(sq[7U * 8U], (static_cast<uint64_t>(asccomm_urma_op_code::WRITE) << 40U) | 9U);
        EXPECT_EQ(sq[0], (static_cast<uint64_t>(asccomm_urma_op_code::WRITE) << 40U) | 0x300D0000ULL | 10U);
        for (const auto* pad : {sq + 7U * 8U, sq})
            EXPECT_EQ(std::memcmp(pad + 1, padding_words, sizeof(padding_words)), 0);
        EXPECT_EQ(std::memcmp(mmio.data(), sq + 7U * 8U, 64U), 0);
        EXPECT_EQ(std::memcmp(mmio.data() + 8U, sq, 64U), 0);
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
    // An explicit ACK may precede SIMT publication by a different group, even across PI wrap.
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    alignas(128) std::array<uint64_t, 32> mmio{};
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_queue publisher(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    AscendC::Simt::VF_CALL<publish_automatic>(AscendC::Simt::Dim3(32), &publisher);
    EXPECT_EQ(jetty_info.sq_head, 3U);
    EXPECT_EQ(jetty_info.expected_cq_head, 4U);
    EXPECT_EQ(mmio[0], asc::simt::ASCCOMM_SIMT_PAD_HEADER | 3U);
    for (auto slot : {1U, 2U})
        EXPECT_EQ(std::memcmp(words + slot * 8U + 1U, padding_words, sizeof(padding_words)), 0);
}

TEST_F(asccomm_jetty_test_suite, SIMT_EMPTY_AFTER_SIMD_HANDOFF)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    auto simd = make_work_queue();
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    simt_queue attached(simd.get_wq_buff(), reinterpret_cast<uint8_t*>(&state));
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    asc::simt::asccomm_sge sges[13]{};
    for (auto& sge : sges) {
        sge = {0x2000U, 8U};
    }
    int32_t status = -2;
    AscendC::Simt::VF_CALL<issue_sparse_write>(AscendC::Simt::Dim3(32), &attached, &peer, sges, &status);
    ASSERT_EQ(status, 0);
    ASSERT_EQ(attached.enforce_tail_ack(), 0);
    ASSERT_EQ(jetty_info.pending_tail_wqebbs, 4U);
    simd.ring_doorbell();
    ASSERT_EQ(jetty_info.pending_tail_wqebbs, 0U);
    // A stale four-BB tail would now point at slot 1, which contains SGE data.
    simd.write_nop_nbi<ASCCOMM_JETTY_DEFAULT_CFG>(4U);
    simd.ring_doorbell(5U, 1U);
    const auto sq = channel.sq_buffer;
    const auto db = mmio;
    const auto head = channel.get_packed_head();
    for (auto* publisher : {&attached, &queue}) {
        AscendC::Simt::VF_CALL<publish_automatic>(AscendC::Simt::Dim3(32), publisher);
        EXPECT_EQ(publisher->get_sq_pi(), 5U);
        EXPECT_EQ(jetty_info.packed_head, head);
        EXPECT_EQ(channel.get_packed_head(), head);
        EXPECT_EQ(channel.sq_buffer, sq);
        EXPECT_EQ(mmio, db);
    }
}

TEST_F(asccomm_jetty_test_suite, SIMT_NEW_BATCH_AFTER_SIMD_HANDOFF)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    auto simd = make_work_queue();
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    asc::simt::asccomm_sge sges[13]{};
    for (auto& sge : sges)
        sge = {0x2000U, 8U};
    int32_t status = -2;
    AscendC::Simt::VF_CALL<issue_sparse_write>(AscendC::Simt::Dim3(32), &queue, &peer, sges, &status);
    ASSERT_EQ(status, 0);
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    simd.ring_doorbell();
    ASSERT_EQ(queue.get_sq_pi(), 4U);

    EXPECT_EQ(jetty_info.pending_tail_wqebbs, 0U);
    // A new one-BB reservation must start at the published PI.
    for (unsigned i = 1; i < 13; ++i)
        sges[i] = {};
    AscendC::Simt::VF_CALL<issue_sparse_write>(AscendC::Simt::Dim3(32), &queue, &peer, sges, &status);
    ASSERT_EQ(status, 0);
    AscendC::Simt::VF_CALL<publish_automatic>(AscendC::Simt::Dim3(32), &queue);
    EXPECT_EQ(queue.get_sq_pi(), 7U);
    EXPECT_EQ(queue.get_cq_pi(), 2U);
    EXPECT_EQ(channel.sq_flags(4U), 0x2dU);
    const auto* words = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());
    for (auto slot : {5U, 6U})
        EXPECT_EQ(std::memcmp(words + slot * 8U + 1U, padding_words, sizeof(padding_words)), 0);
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
    channel.set_packed_head(UINT32_MAX, 0U);
    channel.set_completion_tail(UINT32_MAX);
    make_work_queue();
    using queue_type = asc::simt::asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>;
    queue_type queue;
    queue.info_addr = reinterpret_cast<uint64_t>(&jetty_info);
    jetty_info.sq_depth = 8U;
    queue_type::batch_state state{};
    queue.stage_addr = reinterpret_cast<uint64_t>(&state);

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

// Use a single 32-thread block so CPU threads synchronize even when tile sync is a no-op.
using test_warp = asc::simt::asccomm_coop_group;

void indexed_pair(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    test_warp group{};
    asc::simt::asccomm_sge sge{0x2000ULL + 64U * group.thread_rank(), 32U};
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    const int32_t first = queue->write_nbi<request_cqe>(group, 6U, *peer, dst, 2U, sge);
    const int32_t second = queue->write_nbi<ASCCOMM_DEFAULT_WQE_CFG>(group, 8U, *peer, dst, 1U, sge);
    if (group.thread_rank() == 0U)
        *status = first | second;
}

void publish_pair(simt_queue* queue) { queue->ring_doorbell(test_warp{}, 9U, 1U); }

TEST_F(asccomm_jetty_test_suite, SIMT_INDEXED_CONFIG_CALLER_OWNS_PUBLICATION)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    channel.set_packed_head(6U, 3U);
    channel.set_completion_tail(6U);
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = jetty_info.cq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    int32_t status = -2;
    AscendC::Simt::VF_CALL<indexed_pair>(AscendC::Simt::Dim3(32), &queue, &peer, &status);
    ASSERT_EQ(status, 0);
    EXPECT_EQ(queue.get_sq_pi(), 6U);
    EXPECT_EQ(queue.get_cq_pi(), 3U);
    EXPECT_EQ(state.wqebb_count, 0U);
    EXPECT_EQ(mmio[0], 0U);
    EXPECT_EQ(channel.sq_flags(6), 0x21U);
    EXPECT_EQ(channel.sq_flags(0), 1U);
    const auto before = channel.sq_buffer;
    AscendC::Simt::VF_CALL<publish_pair>(AscendC::Simt::Dim3(32), &queue);
    EXPECT_EQ(queue.get_sq_pi(), 11U);
    EXPECT_EQ(queue.get_cq_pi(), 4U);
    EXPECT_EQ(queue.get_cq_ci(), 0U);
    EXPECT_EQ(channel.get_packed_head(), (4ULL << 32U) | 11U);
    // The last indexed WRITE deliberately has no CQE. Never apply automatic tail ACK here.
    for (unsigned slot : {6U, 7U, 0U})
        EXPECT_EQ(std::memcmp(&before[slot * 64], &channel.sq_buffer[slot * 64], 64), 0);
    EXPECT_EQ(mmio[0], asc::simt::ASCCOMM_SIMT_PAD_HEADER | 11U);
    EXPECT_EQ(mmio[8], asc::simt::ASCCOMM_SIMT_PAD_HEADER | asc::simt::ASCCOMM_SIMT_PAD_PUBLISH_FLAGS | 12U);
    uint64_t padding[16] = {};
    padding[0] = (static_cast<uint64_t>(asccomm_urma_op_code::WRITE) << 40U) | 11U;
    std::memcpy(padding + 1, padding_words, sizeof(padding_words));
    padding[8] = (static_cast<uint64_t>(asccomm_urma_op_code::WRITE) << 40U) | 0x300D0000ULL | 12U;
    std::memcpy(padding + 9, padding_words, sizeof(padding_words));
    EXPECT_EQ(std::memcmp(padding, &channel.sq_buffer[64], sizeof(padding)), 0);
    EXPECT_EQ(std::memcmp(padding, mmio.data(), sizeof(padding)), 0);
}

template <typename Group>
void post_fetch_words(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    Group group{};
    auto local = reinterpret_cast<GM_ADDR>(0x1234567800002000ULL);
    auto remote = reinterpret_cast<GM_ADDR>(0x2345678900001000ULL);
    int32_t rc = queue->read_nbi<false, Group, request_cqe>(group, *peer, local, remote, 129U);
    rc |= queue->atomic_faa_nbi<int32_t, false, Group, request_cqe>(group, *peer, remote, local, -5);
    rc |= queue->read_nbi<false>(group, *peer, local, remote, 1U);
    rc |= queue->atomic_faa_nbi<uint64_t, false>(group, *peer, remote, local, 0x123456789abcdef0ULL);
    if (group.thread_rank() == 0U)
        *status = rc;
}

TEST_F(asccomm_jetty_test_suite, SIMT_FETCH_WORDS_MATCH_ACROSS_WRAP)
{
    // The scalar READ and warp FAA provide independent references for the optimized paths.
    std::vector<uint8_t> scalar_sq;
    for (bool warp : {false, true}) {
        channel.set_packed_head(6U, 0U);
        channel.set_completion_tail(6U);
        std::fill(channel.sq_buffer.begin(), channel.sq_buffer.end(), 0xa5);
        make_work_queue();
        jetty_info.sq_depth = 8U;
        simt_queue::batch_state state{};
        simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
        simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
        int32_t status = -2;
        if (warp)
            AscendC::Simt::VF_CALL<post_fetch_words<test_warp>>(AscendC::Simt::Dim3(32), &queue, &peer, &status);
        else
            post_fetch_words<asc::simt::asccomm_coop_thread>(&queue, &peer, &status);
        ASSERT_EQ(status, 0);
        // READ at 6, FAA at 7/0, READ at 1, FAA at 2/3. Inspect before tail finalization.
        const auto* words = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());
        EXPECT_EQ(words[7U * 8U] & 0xffffU, 8U);
        EXPECT_EQ(words[0], 0xfffffffbULL);
        EXPECT_EQ(words[3U * 8U], 0x123456789abcdef0ULL);
        for (unsigned i = 1; i < 8; ++i) {
            EXPECT_EQ(words[i], 0U);
            EXPECT_EQ(words[3U * 8U + i], 0U);
        }
        if (!warp)
            scalar_sq = channel.sq_buffer;
        else
            EXPECT_EQ(channel.sq_buffer, scalar_sq);
        ASSERT_EQ(queue.enforce_tail_ack(), 0);
        EXPECT_EQ(queue.get_sq_pi(), 12U);
        EXPECT_EQ(queue.get_cq_pi(), 3U);
    }
}

template <bool explicit_defaults>
void default_posts(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    test_warp group{};
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    int32_t rc;
    if constexpr (explicit_defaults) {
        rc = queue->write_nbi<false, test_warp, ASCCOMM_DEFAULT_WQE_CFG>(group, *peer, dst, src, 32U);
        rc |= queue->read_nbi<false, test_warp, ASCCOMM_DEFAULT_WQE_CFG>(group, *peer, dst, src, 32U);
        rc |= queue->atomic_faa_nbi<uint64_t, false, test_warp, ASCCOMM_DEFAULT_WQE_CFG>(group, *peer, dst, src, 3U);
        rc |= queue->write_value_nbi<uint64_t, false, test_warp, asc::simt::ASCCOMM_SIMT_INLINE_CFG>(
            group, *peer, dst, 7U);
    } else {
        rc = queue->write_nbi<false>(group, *peer, dst, src, 32U);
        rc |= queue->read_nbi<false>(group, *peer, dst, src, 32U);
        rc |= queue->atomic_faa_nbi<uint64_t, false>(group, *peer, dst, src, 3U);
        rc |= queue->write_value_nbi<uint64_t, false>(group, *peer, dst, 7U);
    }
    group.sync();
    queue->ring_doorbell(group);
    if constexpr (explicit_defaults)
        rc |= queue->write_nbi<true, test_warp, ASCCOMM_DEFAULT_WQE_CFG>(group, *peer, dst, src, 32U);
    else
        rc |= queue->write_nbi<true>(group, *peer, dst, src, 32U);
    if (group.thread_rank() == 0U)
        *status = rc;
}

TEST_F(asccomm_jetty_test_suite, SIMT_CONFIG_DEFAULTS_PRESERVE_LEGACY_SUBMISSION)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    std::array<uint64_t, 32> legacy_mmio{};
    std::vector<uint8_t> legacy_sq;
    for (bool explicit_defaults : {false, true}) {
        channel.set_packed_head(0U, 0U);
        simt_queue::batch_state state{};
        simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
        jetty_info.sq_depth = 16U;
        jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
        mmio.fill(0U);
        channel.sq_buffer.assign(16U * 64U, 0U);
        jetty_info.sq_base_addr = reinterpret_cast<uint64_t>(channel.sq_buffer.data());
        simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
        int32_t status = -2;
        if (explicit_defaults)
            AscendC::Simt::VF_CALL<default_posts<true>>(AscendC::Simt::Dim3(32), &queue, &peer, &status);
        else
            AscendC::Simt::VF_CALL<default_posts<false>>(AscendC::Simt::Dim3(32), &queue, &peer, &status);
        ASSERT_EQ(status, 0);
        // Both the inline tail and the immediate WRITE are followed by two padding WRITEs.
        EXPECT_EQ(channel.sq_flags(0), 1U);
        EXPECT_EQ(channel.sq_flags(1), 1U);
        EXPECT_EQ(channel.sq_flags(2), 1U);
        EXPECT_EQ(channel.sq_flags(4), 0x6dU);
        EXPECT_EQ(channel.sq_flags(7), 0x2dU);
        const auto* words = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());
        for (uint32_t slot : {5U, 6U, 8U, 9U}) {
            const auto* pad = words + slot * 8U;
            EXPECT_EQ(pad[0] & (1ULL << 21U), 0U);
            EXPECT_EQ(std::memcmp(pad + 1, padding_words, sizeof(padding_words)), 0);
        }
        EXPECT_EQ(queue.get_sq_pi(), 10U);
        EXPECT_EQ(queue.get_cq_pi(), 2U);
        EXPECT_EQ(queue.get_cq_ci(), 0U);
        EXPECT_EQ(channel.get_packed_head(), (2ULL << 32U) | 10U);
        if (!explicit_defaults) {
            legacy_sq = channel.sq_buffer;
            legacy_mmio = mmio;
        } else {
            EXPECT_EQ(channel.sq_buffer, legacy_sq);
            EXPECT_EQ(mmio, legacy_mmio);
        }
    }
}

constexpr AscendC::UrmaWqeEntry notify_cfg{2U, 0U, 1U, 1U, 0U};
constexpr wqe_config notify_poll_cfg{2U, 0U, 1U, 0U, 0U, 1U};

void post_immediate_sparse(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    test_warp group{};
    asc::simt::asccomm_sge sges[13]{};
    sges[2] = {0x2000U, 8U};
    sges[12] = {0x4000U, 16U};
    status[group.thread_rank()] =
        queue->write_nbi<13U, true, test_warp, notify_cfg>(group, *peer, reinterpret_cast<GM_ADDR>(0x1000U), sges);
}

TEST_F(asccomm_jetty_test_suite, SIMT_IMMEDIATE_SPARSE_TAIL_ACROSS_PI_WRAP)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    channel.set_packed_head(0xFFFFFFFFU, 3U);
    channel.set_completion_tail(0xFFFFFFFFU);
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    std::array<int32_t, 32> status{};
    status.fill(-2);
    AscendC::Simt::VF_CALL<post_immediate_sparse>(AscendC::Simt::Dim3(32), &queue, &peer, status.data());
    for (auto rc : status)
        ASSERT_EQ(rc, 0);

    // Two active SGEs occupy slots 7 and 0. The exclusive payload end wraps to 1.
    const auto* words = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());
    EXPECT_EQ(words[7U * 8U] & 0xFFFFU, 1U);
    EXPECT_EQ((words[7U * 8U + 1U] >> 24U) & 0xFFU, 2U);
    EXPECT_EQ(channel.sq_flags(7U), 0x3EU);
    EXPECT_EQ(queue.get_sq_pi(), 3U);
    EXPECT_EQ(queue.get_cq_pi(), 4U);
    EXPECT_EQ(channel.get_packed_head(), (4ULL << 32U) | 3U);
}

void post_configured_writes(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    test_warp group{};
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    auto notify = reinterpret_cast<GM_ADDR>(0x4000U);
    const asc::simt::asccomm_sge sges[] = {{0x2000U, 8U}, {0x2008U, 16U}};
    int32_t rc = queue->write_with_notify_nbi<false, test_warp, notify_cfg>(group, *peer, dst, src, 8U, notify, 42U);
    rc |= queue->write_nbi<2U, false, test_warp, notify_cfg>(group, *peer, dst, sges);
    queue->ring_doorbell(group);
    rc |= queue->write_with_notify_nbi<true, test_warp, notify_poll_cfg>(group, *peer, dst, src, 8U, notify, 43U);
    status[group.thread_rank()] = rc;
}

TEST_F(asccomm_jetty_test_suite, SIMT_CONFIG_NOTIFY_AND_MULTI_SGE)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = 16U;
    jetty_info.cq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    channel.sq_buffer.assign(16U * 64U, 0U);
    jetty_info.sq_base_addr = reinterpret_cast<uint64_t>(channel.sq_buffer.data());
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    // Each CQE identifies the last payload BB, including the two finalized tails.
    channel.set_cqe_header(0U, 4U, 1U);
    channel.set_cqe_header(1U, 4U, 3U);
    channel.set_cqe_header(2U, 4U, 7U);
    std::array<int32_t, 32> status;
    status.fill(-2);
    AscendC::Simt::VF_CALL<post_configured_writes>(AscendC::Simt::Dim3(32), &queue, &peer, status.data());
    for (auto rc : status)
        ASSERT_EQ(rc, 0);
    const auto* words = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());
    EXPECT_EQ(channel.sq_flags(0), 0x32U);
    EXPECT_EQ((words[0] >> 40U) & 0xffU, 0x05U);
    EXPECT_EQ(words[0] & 0xffffU, 1U);
    EXPECT_EQ(words[7], 0x4000U);
    EXPECT_EQ(words[8], 42U);
    EXPECT_EQ(words[11], 0x2000U);
    EXPECT_EQ(channel.sq_flags(2), 0x3eU);
    EXPECT_EQ(words[16] & 0xffffU, 4U);
    EXPECT_EQ(words[25], 0x2008U);
    EXPECT_EQ(channel.sq_flags(6), 0x3eU);
    EXPECT_EQ(words[48] & 0xffffU, 8U);
    EXPECT_EQ(words[56], 43U);
    EXPECT_EQ(queue.get_sq_pi(), 10U);
    EXPECT_EQ(queue.get_sq_ci(), 8U);
    EXPECT_EQ(queue.get_cq_pi(), 3U);
    EXPECT_EQ(queue.get_cq_ci(), 3U);
}

constexpr wqe_config auto_poll_cfg{5U, 1U, 0U, 1U, 0U, 1U};

void poll_after_batch(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    test_warp group{};
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    int32_t rc = queue->atomic_faa_nbi<uint64_t, false, test_warp, request_cqe>(group, *peer, dst, src, 1U);
    rc |= queue->read_nbi<false, test_warp, request_cqe>(group, *peer, dst, src, 8U);
    queue->ring_doorbell(group);
    rc |= queue->write_nbi<true, test_warp, auto_poll_cfg>(group, *peer, dst, src, 8U);
    status[group.thread_rank()] = rc;
}

TEST_F(asccomm_jetty_test_suite, SIMT_CONFIG_AUTO_POLL_DRAINS_PREVIOUS_CQES)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    for (bool earlier_error : {false, true}) {
        channel.set_packed_head(0U, 0U);
        channel.set_completion_tail(0U);
        channel.set_cq_tail(0U);
        simt_queue::batch_state state{};
        simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
        jetty_info.sq_depth = jetty_info.cq_depth = 8U;
        jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
        simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
        channel.set_cqe_header(0U, 4U | (earlier_error ? 1U << 24U : 0U), 1U);
        channel.set_cqe_header(1U, 4U, 2U);
        channel.set_cqe_header(2U, 4U, 5U);
        std::array<int32_t, 32> status;
        status.fill(-2);
        AscendC::Simt::VF_CALL<poll_after_batch>(AscendC::Simt::Dim3(32), &queue, &peer, status.data());
        for (auto rc : status)
            EXPECT_EQ(rc, earlier_error ? -1 : 0);
        EXPECT_EQ(queue.get_cq_pi(), 3U);
        EXPECT_EQ(queue.get_cq_ci(), earlier_error ? 0U : 3U);
        EXPECT_EQ(queue.get_sq_ci(), earlier_error ? 0U : 6U);
        EXPECT_EQ(state.cqe_count, 0U);
        EXPECT_EQ(channel.sq_flags(0U), 0x21U);
        EXPECT_EQ(channel.sq_flags(2U), 0x2dU);
    }
}

TEST_F(asccomm_jetty_test_suite, SIMT_CONFIG_SCALAR_TAIL_ACK)
{
    using scalar = asc::simt::asccomm_coop_thread;
    make_work_queue();
    jetty_info.sq_depth = 8U;
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    ASSERT_EQ((queue.write_nbi<false, scalar, request_cqe>(scalar{}, peer, dst, src, 8U)), 0);
    ASSERT_EQ(queue.read_nbi<false>(scalar{}, peer, dst, src, 8U), 0);
    ASSERT_EQ(queue.get_cq_pi(), 0U);
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    EXPECT_EQ(queue.get_cq_pi(), 2U);
    EXPECT_EQ(channel.sq_flags(0U), 0x21U);
    EXPECT_EQ(channel.sq_flags(1U), 0x2dU);
    ASSERT_EQ((queue.read_nbi<false, scalar, request_cqe>(scalar{}, peer, dst, src, 8U)), 0);
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    EXPECT_EQ(queue.get_cq_pi(), 3U);
}

void post_two_sges(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    test_warp group{};
    const asc::simt::asccomm_sge sges[] = {{0x2000U, 8U}, {0x2008U, 16U}};
    status[group.thread_rank()] = queue->write_nbi<2U, false>(group, *peer, reinterpret_cast<GM_ADDR>(0x1000U), sges);
}

TEST_F(asccomm_jetty_test_suite, SIMT_SCALAR_INLINE_NOTIFY_AND_MULTI_SGE_ACROSS_WRAP)
{
    using scalar = asc::simt::asccomm_coop_thread;
    channel.set_packed_head(6U, 0U);
    channel.set_completion_tail(6U);
    make_work_queue();
    jetty_info.sq_depth = 8U;
    simt_queue::batch_state state{};
    auto* buffer = reinterpret_cast<uint8_t*>(&state);
    simt_queue producer(&jetty_info, buffer);
    simt_queue publisher(&jetty_info, buffer);
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    auto notify = reinterpret_cast<GM_ADDR>(0x4000U);
    const auto* words = reinterpret_cast<const uint64_t*>(channel.sq_buffer.data());

    ASSERT_EQ((producer.write_value_nbi<uint32_t, false>(scalar{}, peer, dst, 0x89abcdefU)), 0);
    ASSERT_EQ(
        (producer.write_with_notify_nbi<false, scalar, notify_cfg>(scalar{}, peer, dst, src, 8U, notify, 42U)), 0);
    std::array<int32_t, 32> status{};
    AscendC::Simt::VF_CALL<post_two_sges>(AscendC::Simt::Dim3(32), &producer, &peer, status.data());
    for (auto rc : status)
        ASSERT_EQ(rc, 0);
    ASSERT_EQ((producer.write_value_nbi<uint64_t, false>(scalar{}, peer, dst, 0x8877665544332211ULL)), 0);
    EXPECT_EQ(publisher.get_sq_pi(), 6U);
    EXPECT_EQ(publisher.get_cq_pi(), 0U);
    EXPECT_EQ(state.wqebb_count, 6U);
    ASSERT_EQ(publisher.enforce_tail_ack(), 0);
    EXPECT_EQ(publisher.get_sq_pi(), 12U);
    EXPECT_EQ(publisher.get_cq_pi(), 2U);
    EXPECT_EQ(words[6U * 8U + 6U], 0x89abcdefU);
    EXPECT_EQ(words[7U * 8U + 7U], 0x4000U);
    EXPECT_EQ(words[0], 42U);
    EXPECT_EQ(words[3], 0x2000U);
    EXPECT_EQ(words[1U * 8U + 7U], 0x2000U);
    EXPECT_EQ(words[2U * 8U + 1U], 0x2008U);
    EXPECT_EQ(words[3U * 8U + 6U], 0x8877665544332211ULL);
    EXPECT_EQ(channel.sq_flags(3U), 0x6dU);
    EXPECT_EQ(state.wqebb_count, 0U);
}

void post_scalar_batch(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    using scalar = asc::simt::asccomm_coop_thread;
    const uint32_t lane = test_warp{}.thread_rank();
    status[lane] = queue->atomic_faa_nbi<uint64_t, false, scalar, request_cqe>(
        scalar{}, *peer, reinterpret_cast<GM_ADDR>(0x1000U + 8U * lane), reinterpret_cast<GM_ADDR>(0x2000U + 8U * lane),
        lane + 1U);
}

TEST_F(asccomm_jetty_test_suite, SIMT_SCALAR_BATCH_CONCURRENT_FAA_ACROSS_WRAP)
{
    uint64_t sq[128][8]{};
    channel.set_packed_head(127U, 0U);
    channel.set_completion_tail(127U);
    make_work_queue();
    jetty_info.sq_depth = 128U;
    jetty_info.sq_base_addr = reinterpret_cast<uint64_t>(sq);
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    std::array<int32_t, 32> status{};
    AscendC::Simt::VF_CALL<post_scalar_batch>(AscendC::Simt::Dim3(32), &queue, &peer, status.data());
    EXPECT_EQ(queue.get_sq_pi(), 127U);
    EXPECT_EQ(queue.get_cq_pi(), 0U);
    EXPECT_EQ(state.wqebb_count, 64U);
    EXPECT_EQ(state.last_offset, 62U);
    EXPECT_EQ(state.cqe_count, 32U);
    uint32_t seen = 0;
    for (uint32_t i = 0; i < 32; ++i) {
        ASSERT_EQ(status[i], 0);
        const auto& header = sq[(127U + 2 * i) % 128U];
        const uint64_t operand = sq[2 * i][0];
        ASSERT_GE(operand, 1U);
        ASSERT_LE(operand, 32U);
        seen |= 1U << (operand - 1U);
        EXPECT_EQ(header[5], 0x1000U + 8U * (operand - 1U));
        EXPECT_EQ(header[7], 0x2000U + 8U * (operand - 1U));
    }
    EXPECT_EQ(seen, UINT32_MAX);
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    EXPECT_EQ(queue.get_sq_pi(), 191U);
    EXPECT_EQ(queue.get_cq_pi(), 32U);
    EXPECT_EQ(sq[(127U + 62U) % 128U][0] & 0xFFFFU, 191U);
    EXPECT_EQ(state.last_offset, 0U);
    EXPECT_EQ(jetty_info.pending_tail_wqebbs, 2U);
    EXPECT_EQ(state.wqebb_count, 0U);
}

TEST_F(asccomm_jetty_test_suite, SIMT_SCALAR_AND_WARP_SHARE_BATCH_ACROSS_HANDLES)
{
    using scalar = asc::simt::asccomm_coop_thread;
    jetty_channel_resource resource(16U);
    simt_queue::batch_state state{};
    simt_queue producer(&jetty_info, reinterpret_cast<uint8_t*>(&state), resource.get_jetty_table(), 0U);
    simt_queue publisher(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    simt_peer peer(&peer_info, resource.get_jetty_table(), 0U);
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    ASSERT_EQ((producer.write_nbi<false, scalar, request_cqe>(scalar{}, peer, dst, src, 8U)), 0);
    int32_t status = -2;
    AscendC::Simt::VF_CALL<post_fetch_words<test_warp>>(AscendC::Simt::Dim3(32), &publisher, &peer, &status);
    ASSERT_EQ(status, 0);
    ASSERT_EQ(producer.read_nbi<false>(scalar{}, peer, dst, src, 8U), 0);
    EXPECT_EQ(state.wqebb_count, 8U);
    // Only the initial WRITE and the first READ and FAA in post_fetch_words request CQEs.
    EXPECT_EQ(state.cqe_count, 3U);
    EXPECT_EQ(producer.get_sq_pi(), 0U);
    ASSERT_EQ(publisher.enforce_tail_ack(), 0);
    EXPECT_EQ(producer.get_sq_pi(), 8U);
    // The trailing scalar READ is the only batch tail. The preceding FAA stays unmarked.
    EXPECT_EQ(resource.sq_flags(5U) & 0x20U, 0U);
    EXPECT_EQ(producer.get_cq_pi(), 4U);
    EXPECT_EQ(resource.sq_flags(0U), 0x21U);
    EXPECT_EQ(resource.sq_flags(7U), 0x2dU);
}

TEST_F(asccomm_jetty_test_suite, SIMT_SCALAR_BATCH_MIXED_AND_OVERFLOW)
{
    using scalar = asc::simt::asccomm_coop_thread;
    make_work_queue();
    jetty_info.sq_depth = 4U;
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state));
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    ASSERT_EQ((queue.write_nbi<false, scalar, request_cqe>(scalar{}, peer, dst, src, 8U)), 0);
    ASSERT_EQ(queue.read_nbi<false>(scalar{}, peer, dst, src, 8U), 0);
    EXPECT_EQ(state.cqe_count, 1U);
    EXPECT_EQ(queue.get_sq_pi(), 0U);
    EXPECT_EQ((queue.read_nbi<false, scalar, request_cqe>(scalar{}, peer, dst, src, 8U)), -1);
    EXPECT_EQ(queue.enforce_tail_ack(), -1);
    EXPECT_EQ(state.cqe_count, 0U);
    EXPECT_EQ(queue.get_sq_pi(), 0U);
    EXPECT_EQ(queue.get_cq_pi(), 0U);
    ASSERT_EQ(queue.read_nbi<false>(scalar{}, peer, dst, src, 8U), 0);
    EXPECT_EQ(queue.enforce_tail_ack(), 0);
    EXPECT_EQ(queue.get_cq_pi(), 1U);
}

void publish_after_scalar(simt_queue* queue, simt_peer* peer, int32_t* status)
{
    test_warp group{};
    const auto rc = queue->write_nbi<true, test_warp, auto_poll_cfg>(
        group, *peer, reinterpret_cast<GM_ADDR>(0x1000U), reinterpret_cast<GM_ADDR>(0x2000U), 8U);
    if (group.thread_rank() == 0U)
        *status = rc;
}

TEST_F(asccomm_jetty_test_suite, SIMT_IMMEDIATE_WITHOUT_BATCH_BUFFER)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    simt_queue queue(&jetty_info, nullptr, channel.get_jetty_table(), 0U);
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_queue attached(&jetty_info, nullptr);
    using scalar = asc::simt::asccomm_coop_thread;
    auto dst = reinterpret_cast<GM_ADDR>(0x1000U);
    auto src = reinterpret_cast<GM_ADDR>(0x2000U);
    EXPECT_EQ(queue.read_nbi<false>(scalar{}, peer, dst, src, 8U), -1);
    EXPECT_EQ(attached.write_nbi<false>(scalar{}, peer, dst, src, 8U), -1);
    EXPECT_EQ(queue.get_sq_pi(), 0U);
    EXPECT_EQ(queue.get_cq_pi(), 0U);
    channel.set_cqe_header(0U, 4U, 0U);
    int32_t status = -2;
    AscendC::Simt::VF_CALL<publish_after_scalar>(AscendC::Simt::Dim3(32), &queue, &peer, &status);
    ASSERT_EQ(status, 0);
    EXPECT_EQ(queue.get_sq_pi(), 3U);
    EXPECT_EQ(queue.get_cq_pi(), 1U);
    EXPECT_NE(mmio[0], 0U);
}

TEST_F(asccomm_jetty_test_suite, SIMT_IMMEDIATE_TAIL_PRESERVES_DEFERRED_SCALAR_CQE)
{
    alignas(128) std::array<uint64_t, 32> mmio{};
    simt_queue::batch_state state{};
    simt_queue queue(&jetty_info, reinterpret_cast<uint8_t*>(&state), channel.get_jetty_table(), 0U);
    jetty_info.sq_depth = jetty_info.cq_depth = 8U;
    jetty_info.sq_doorbell_addr = reinterpret_cast<uint64_t>(&mmio[16]);
    simt_peer peer(&peer_info, channel.get_jetty_table(), 0U);
    using scalar = asc::simt::asccomm_coop_thread;
    ASSERT_EQ(
        (queue.write_nbi<false, scalar, request_cqe>(
            scalar{}, peer, reinterpret_cast<GM_ADDR>(0x1000U), reinterpret_cast<GM_ADDR>(0x2000U), 8U)),
        0);
    // An immediate post must leave the pending batch intact until its producers finalize it.
    int32_t rejected = -2;
    AscendC::Simt::VF_CALL<publish_after_scalar>(AscendC::Simt::Dim3(32), &queue, &peer, &rejected);
    ASSERT_EQ(rejected, -1);
    EXPECT_EQ(queue.get_sq_pi(), 0U);
    EXPECT_EQ(queue.get_cq_pi(), 0U);
    EXPECT_EQ(mmio[0], 0U);
    EXPECT_EQ(state.wqebb_count, 1U);
    EXPECT_EQ(state.cqe_count, 1U);
    ASSERT_EQ(queue.enforce_tail_ack(), 0);
    ASSERT_EQ(queue.get_cq_pi(), 1U);
    channel.set_cqe_header(0U, 4U, 0U);
    channel.set_cqe_header(1U, 4U, 1U);
    // A double-counted tail must fail promptly instead of waiting for a third completion.
    channel.set_cqe_header(2U, 4U | (1U << 24U), 2U);
    int32_t status = -2;
    AscendC::Simt::VF_CALL<publish_after_scalar>(AscendC::Simt::Dim3(32), &queue, &peer, &status);
    ASSERT_EQ(status, 0);
    EXPECT_EQ(channel.sq_flags(0U), 0x2dU);
    EXPECT_EQ(channel.sq_flags(1U), 0x2dU);
    EXPECT_EQ(queue.get_sq_pi(), 4U);
    EXPECT_EQ(queue.get_cq_pi(), 2U);
    EXPECT_EQ(queue.get_cq_ci(), 2U);
}

using gm_queue = asc::simt::detail::gm_work_queue;

void publish_gm_tail(gm_queue* queue) { queue->ring_doorbell(test_warp{}); }

TEST_F(asccomm_jetty_test_suite, SIMT_GM_REBIND_PUBLISH_TAIL_ONCE)
{
    jetty_channel_resource local(8U);
    alignas(128) std::array<uint64_t, 32> mmio{};
    local.sq_ctx.contextInfo.ubJfs.dbVa = reinterpret_cast<uint64_t>(&mmio[16]);
    gm_queue::batch_state state{};
    auto* batch = reinterpret_cast<uint8_t*>(&state);
    {
        gm_queue producer(local.get_jetty_table(), 0U, batch);
        gm_queue::peer_info peer(local.get_jetty_table(), 0U);
        ASSERT_EQ(
            producer.write_nbi<false>(
                asc::simt::asccomm_coop_thread{}, peer, reinterpret_cast<GM_ADDR>(0x1000U),
                reinterpret_cast<GM_ADDR>(0x2000U), 8U),
            0);
        ASSERT_EQ(producer.enforce_tail_ack(), 0);
        EXPECT_EQ(producer.get_sq_pi(), 1U);
        EXPECT_EQ(producer.get_cq_pi(), 1U);
        EXPECT_EQ(state.pending_tail_wqebbs, 1U);
    }

    // Only the shared batch survives the producer. Publish two padding blocks exactly once.
    gm_queue publisher(local.get_jetty_table(), 0U, batch);
    AscendC::Simt::VF_CALL<publish_gm_tail>(AscendC::Simt::Dim3(32), &publisher);
    ASSERT_EQ(publisher.get_sq_pi(), 3U);
    EXPECT_EQ(publisher.get_cq_pi(), 1U);
    EXPECT_EQ(state.pending_tail_wqebbs, 0U);
    EXPECT_EQ(mmio[6], 1U);
    EXPECT_EQ(mmio[14], 1U);
    mmio.fill(0U);
    AscendC::Simt::VF_CALL<publish_gm_tail>(AscendC::Simt::Dim3(32), &publisher);
    EXPECT_EQ(publisher.get_sq_pi(), 3U);
    EXPECT_EQ(publisher.get_cq_pi(), 1U);
    EXPECT_EQ(mmio, (std::array<uint64_t, 32>{}));

    local.set_cqe_header(0U, 4U, 0U);
    ASSERT_EQ(publisher.drain<1U>(), 0);
    EXPECT_EQ(publisher.get_cq_ci(), 1U);
    EXPECT_EQ(publisher.get_sq_ci(), 1U);
}

} // namespace
