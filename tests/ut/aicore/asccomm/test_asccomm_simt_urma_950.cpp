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
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <thread>

#include <gtest/gtest.h>
#include "kernel_operator.h"

#if defined(ASCCOMM_SIMT_UT_DEBUG)
#include "asccomm/asccomm_common.h"
#include "utils/debug/asc_assert.h"
#include "utils/debug/asc_printf.h"

namespace simt_ut_intrinsics {

template <typename... Args>
void printf(const char* format, Args... args)
{
    std::fprintf(stderr, format, args...);
}

[[noreturn]] inline void __trap() { std::_Exit(EXIT_FAILURE); }

} // namespace simt_ut_intrinsics

// Enable the library's debug checks after loading the CANN CPU-debug headers.
// Route the device-only diagnostics to host functions for death tests.
#define ASCENDC_DEBUG 1
#define __asc_simt_vf simt_ut_intrinsics
#endif
#include "asccomm/asccomm_simt.h"
#if defined(ASCCOMM_SIMT_UT_DEBUG)
#undef __asc_simt_vf
#undef ASCENDC_DEBUG
#endif

namespace {

using namespace asc;
using simt_asccomm = asc::simt::asccomm<>;
using opcode = asccomm_urma_op_code;

constexpr uint32_t QUEUE_DEPTH = 64;
constexpr uint32_t GROUP_SIZE = 16;
constexpr uint64_t TRANSFER_SIZE = 15;
constexpr uint32_t INLINE_VALUE = 0x89ABCDEF;
constexpr uint64_t NOTIFY_VALUE = 0x123456789ABCDEF0ULL;
constexpr uint64_t ADD_VALUE = 0x123456789ULL;
constexpr uint32_t COMPARE_VALUE = 0x12345678;
constexpr uint32_t SWAP_VALUE = 0x87654321;
constexpr uint32_t WORDS_PER_BB = 8;

// URMA wire layout in 64-bit words, independent of the production encoder.
constexpr uint32_t SQE_CONTROL_WORD = 0;
constexpr uint32_t SQE_REMOTE_ADDRESS_WORD = 5;
constexpr uint32_t SQE_WORDS = 6;
constexpr uint32_t SGE_LENGTH_WORD = 0;
constexpr uint32_t SGE_ADDRESS_WORD = 1;
constexpr uint32_t SGE_WORDS = 2;
constexpr uint32_t NOTIFY_ADDRESS_WORD = SQE_WORDS + 1;
constexpr uint32_t NOTIFY_VALUE_WORD = SQE_WORDS + 2;
constexpr uint32_t NOTIFY_SGE_WORD = SQE_WORDS + 4;
constexpr uint32_t ATOMIC_OPERAND_WORD = SQE_WORDS + SGE_WORDS;
constexpr uint32_t DEFAULT_SQE_FLAGS = 0x2D;
constexpr uint32_t INLINE_SQE_FLAGS = DEFAULT_SQE_FLAGS | (1U << 6U);

class simt_channel_resource {
public:
    explicit simt_channel_resource(uint32_t cq_depth = QUEUE_DEPTH)
    {
        channel.engine = COMM_ENGINE_AIV;
        channel.protocol = COMM_PROTOCOL_UB_CTP;
        channel.sqNum = 1;
        channel.cqNum = 1;
        channel.sqContextAddr = reinterpret_cast<uint64_t>(&sq_context);
        channel.cqContextAddr = reinterpret_cast<uint64_t>(&cq_context);
        channel.localBufferNum = local_buffers.size();
        channel.remoteBufferNum = remote_buffers.size();
        channel.localBufferAddr = reinterpret_cast<uint64_t>(local_buffers.data());
        channel.remoteBufferAddr = reinterpret_cast<uint64_t>(remote_buffers.data());
        init_buffer(local_buffers[0], local.data(), local.size());
        init_buffer(local_buffers[1], local.data() + 512, 512);
        init_buffer(remote_buffers[0], remote.data(), remote.size());
        init_buffer(remote_buffers[1], remote.data() + 512, 512);

        sq_context.type = SQ_CONTEXT_TYPE_UB_JFS;
        auto& sq = sq_context.contextInfo.ubJfs;
        sq.sqVa = reinterpret_cast<uint64_t>(sq_words.data());
        sq.headAddr = reinterpret_cast<uint64_t>(&sq_head);
        sq.tailAddr = reinterpret_cast<uint64_t>(&sq_tail);
        sq.dbVa = reinterpret_cast<uint64_t>(doorbell.data()) + ASCCOMM_URMA_DWQE_DB_OFFSET;
        sq.wqeSize = 64;
        sq.sqDepth = QUEUE_DEPTH;
        sq.tpID = 1;
        sq.remoteEID[0] = 0x12;
        sq.remoteEID[8] = 0x34;

        cq_context.type = CQ_CONTEXT_TYPE_UB_JFC;
        auto& cq = cq_context.contextInfo.ubJfc;
        cq.scqVa = reinterpret_cast<uint64_t>(cq_words.data());
        cq.tailAddr = reinterpret_cast<uint64_t>(&cq_tail);
        cq.dbVa = reinterpret_cast<uint64_t>(&cq_doorbell);
        cq.cqeSize = 64;
        cq.cqDepth = cq_depth;
    }

    ChannelHandle handle() { return reinterpret_cast<ChannelHandle>(&channel); }

    const uint64_t* wqe(uint32_t slot) const { return sq_words.data() + (slot % QUEUE_DEPTH) * WORDS_PER_BB; }

    void complete(uint32_t cq_index, uint32_t sq_slot, uint8_t status = 0)
    {
        const uint32_t cq_depth = cq_context.contextInfo.ubJfc.cqDepth;
        auto& cqe = cq_words[cq_index % cq_depth];
        const uint32_t owner = 1U ^ ((cq_index / cq_depth) & 1U);
        cqe[0] = (static_cast<uint32_t>(status) << 24U) | (owner << 2U);
        cqe[1] = sq_slot % QUEUE_DEPTH;
    }

    uint64_t sq_head = 0;
    uint32_t sq_tail = 0;
    uint32_t cq_tail = 0;
    uint32_t cq_doorbell = 0;
    alignas(16) std::array<uint64_t, 16> doorbell{};
    alignas(16) std::array<uint8_t, 256> workspace{};
    alignas(16) std::array<uint8_t, 1024> local{};
    alignas(16) std::array<uint8_t, 1024> remote{};

private:
    static void init_buffer(RegedBufferEntity& buffer, uint8_t* addr, uint64_t size)
    {
        buffer.type = REGED_BUFFER_RMA;
        auto& rma = buffer.bufferInfo.rma;
        rma.addr = reinterpret_cast<uint64_t>(addr);
        rma.size = size;
        rma.protectionInfo.type = PROTECTION_TYPE_UB;
        rma.protectionInfo.memInfo.ub.tokenId = 0x12345;
        rma.protectionInfo.memInfo.ub.tokenValue = 0x6789AB;
    }

    asc::simt::asccomm_simt_channel_entity channel{};
    SqContext sq_context{};
    CqContext cq_context{};
    std::array<RegedBufferEntity, 2> local_buffers{};
    std::array<RegedBufferEntity, 2> remote_buffers{};
    alignas(16) std::array<uint64_t, QUEUE_DEPTH * WORDS_PER_BB> sq_words{};
    std::array<std::array<uint32_t, 16>, QUEUE_DEPTH> cq_words{};
};

class simt_group_barrier {
public:
    void wait()
    {
        std::unique_lock<std::mutex> lock(mutex);
        const uint32_t current_round = round;
        if (++arrived == GROUP_SIZE) {
            arrived = 0;
            ++round;
            ready.notify_all();
        } else {
            if (!ready.wait_for(lock, std::chrono::seconds(30), [&] { return round != current_round; })) {
                std::fputs("SIMT test lanes did not reach the group barrier\n", stderr);
                std::abort();
            }
        }
    }

private:
    std::mutex mutex;
    std::condition_variable ready;
    uint32_t arrived = 0;
    uint32_t round = 0;
};

struct simt_test_group {
    simt_group_barrier& barrier;
    uint32_t rank;

    uint32_t size() const { return GROUP_SIZE; }
    uint32_t thread_rank() const { return rank; }
    void sync() const { barrier.wait(); }
};

template <typename RunLane>
void run_group(RunLane run_lane)
{
    simt_group_barrier barrier;
    std::array<std::thread, GROUP_SIZE> lanes;
    for (uint32_t rank = 0; rank < GROUP_SIZE; ++rank) {
        lanes[rank] = std::thread([&, rank] { run_lane(simt_test_group{barrier, rank}); });
    }
    for (auto& lane : lanes) {
        lane.join();
    }
}

void expect_header(
    const uint64_t* wqe, opcode op, const void* remote, uint32_t next_head, uint32_t owner,
    uint32_t flags = DEFAULT_SQE_FLAGS)
{
    const uint64_t control = wqe[SQE_CONTROL_WORD];
    EXPECT_EQ((control >> 40U) & 0xFFU, static_cast<uint32_t>(op));
    EXPECT_EQ(control & 0xFFFFU, next_head);
    EXPECT_EQ((control >> 31U) & 1U, owner);
    EXPECT_EQ((control >> 16U) & 0xFFU, flags);
    EXPECT_EQ(wqe[SQE_REMOTE_ADDRESS_WORD], reinterpret_cast<uint64_t>(remote));
}

TEST(asccomm_simt_urma_test_suite, SIMT_REGISTERED_BUFFER_ADDRESSES)
{
    simt_channel_resource resource;
    EXPECT_EQ(asc::simt::get_local_buffer_addr(resource.handle(), 0), resource.local.data());
    EXPECT_EQ(asc::simt::get_local_buffer_addr(resource.handle(), 1), resource.local.data() + 512);
    EXPECT_EQ(asc::simt::get_remote_buffer_addr(resource.handle(), 0), resource.remote.data());
    EXPECT_EQ(asc::simt::get_remote_buffer_addr(resource.handle(), 1), resource.remote.data() + 512);
}

template <typename Post, typename CheckPayload>
void check_post_modes(
    opcode op, uint32_t bb_per_lane, Post post, CheckPayload check_payload, uint32_t flags = DEFAULT_SQE_FLAGS)
{
    {
        SCOPED_TRACE("cooperative group batch");
        simt_channel_resource resource;
        std::array<int32_t, GROUP_SIZE> post_status{};
        std::array<int32_t, GROUP_SIZE> commit_status{};
        run_group([&](const simt_test_group& group) {
            const uint32_t rank = group.thread_rank();
            simt_asccomm comm;
            comm.init(nullptr, 0);
            auto batch =
                comm.make_batch_handle(resource.handle(), resource.workspace.data(), resource.workspace.size(), group);
            post_status[rank] = post(comm, batch, resource, rank, group);
            commit_status[rank] = comm.batch_commit(batch, group);
        });

        constexpr uint32_t last_rank = GROUP_SIZE - 1;
        const uint32_t next_head = (GROUP_SIZE - 1) * bb_per_lane + 2;
        EXPECT_EQ(resource.sq_head, (static_cast<uint64_t>(GROUP_SIZE) << 32U) | next_head);
        for (uint32_t rank = 0; rank < GROUP_SIZE; ++rank) {
            SCOPED_TRACE(rank);
            EXPECT_EQ(post_status[rank], 0);
            EXPECT_EQ(commit_status[rank], 0);
            const bool publisher = rank == last_rank;
            const auto* wqe = resource.wqe(rank * bb_per_lane);
            expect_header(
                wqe, op, resource.remote.data() + 16 * rank, rank * bb_per_lane + (publisher ? 2U : bb_per_lane), 1,
                flags);
            check_payload(wqe, resource, rank, publisher);
        }
        expect_header(
            resource.doorbell.data(), op, resource.remote.data() + 16 * last_rank, last_rank * bb_per_lane + 2, 1,
            flags);
        check_payload(resource.doorbell.data(), resource, last_rank, true);
    }
}

void expect_transfer(const uint64_t* wqe, simt_channel_resource& resource, uint32_t rank, bool publisher)
{
    const auto* local = resource.local.data() + 16 * rank;
    EXPECT_EQ(wqe[SQE_WORDS + SGE_LENGTH_WORD], publisher ? 7U : TRANSFER_SIZE);
    EXPECT_EQ(wqe[SQE_WORDS + SGE_ADDRESS_WORD], reinterpret_cast<uint64_t>(local));
    if (publisher) {
        EXPECT_EQ(wqe[SQE_WORDS + SGE_WORDS + SGE_LENGTH_WORD], 8U);
        EXPECT_EQ(wqe[SQE_WORDS + SGE_WORDS + SGE_ADDRESS_WORD], reinterpret_cast<uint64_t>(local + 7));
    }
}

TEST(asccomm_simt_urma_test_suite, SIMT_WRITE_NBI)
{
    check_post_modes(
        opcode::WRITE, 1,
        [](auto& comm, auto&& target, auto& resource, uint32_t rank, const auto&... group) {
            return comm.write_nbi(
                target, resource.remote.data() + 16 * rank, resource.local.data() + 16 * rank, TRANSFER_SIZE, group...);
        },
        expect_transfer);
}

TEST(asccomm_simt_urma_test_suite, SIMT_READ_NBI)
{
    check_post_modes(
        opcode::READ, 1,
        [](auto& comm, auto&& target, auto& resource, uint32_t rank, const auto&... group) {
            return comm.read_nbi(
                target, resource.local.data() + 16 * rank, resource.remote.data() + 16 * rank, TRANSFER_SIZE, group...);
        },
        expect_transfer);
}

TEST(asccomm_simt_urma_test_suite, SIMT_WRITE_VALUE_NBI)
{
    check_post_modes(
        opcode::WRITE, 1,
        [](auto& comm, auto&& target, auto& resource, uint32_t rank, const auto&... group) {
            return comm.write_value_nbi(target, resource.remote.data() + 16 * rank, INLINE_VALUE + rank, group...);
        },
        [](const uint64_t* wqe, auto&, uint32_t rank, bool publisher) {
            EXPECT_EQ((wqe[SQE_CONTROL_WORD] >> 54U) & 0x3FFU, sizeof(INLINE_VALUE));
            EXPECT_EQ(wqe[SQE_WORDS], INLINE_VALUE + rank);
            if (publisher) {
                const auto* pad = wqe + WORDS_PER_BB;
                expect_header(pad, opcode::WRITE, nullptr, (wqe[0] + 1U) & 0xFFFFU, 1U, 0U);
                EXPECT_EQ(pad[1], (0x12345ULL << 32U) | 1U);
                EXPECT_EQ(pad[2], 0x12U);
                EXPECT_EQ(pad[3], 0x34U);
                EXPECT_EQ(pad[4], 0x6789ABU);
                EXPECT_EQ(pad[6], 1U);
                EXPECT_EQ(pad[7], 0U);
            }
        },
        INLINE_SQE_FLAGS);
}

TEST(asccomm_simt_urma_test_suite, SIMT_WRITE_WITH_NOTIFY_NBI)
{
    check_post_modes(
        opcode::WRITE_WITH_NOTIFY, 2,
        [](auto& comm, auto&& target, auto& resource, uint32_t rank, const auto&... group) {
            return comm.write_with_notify_nbi(
                target, resource.remote.data() + 16 * rank, resource.local.data() + 16 * rank, TRANSFER_SIZE,
                resource.remote.data() + 512 + 8 * rank, NOTIFY_VALUE + rank, group...);
        },
        [](const uint64_t* wqe, auto& resource, uint32_t rank, bool) {
            EXPECT_EQ(wqe[NOTIFY_ADDRESS_WORD], reinterpret_cast<uint64_t>(resource.remote.data() + 512 + 8 * rank));
            EXPECT_EQ(wqe[NOTIFY_VALUE_WORD], NOTIFY_VALUE + rank);
            EXPECT_EQ(wqe[NOTIFY_SGE_WORD + SGE_LENGTH_WORD], TRANSFER_SIZE);
            EXPECT_EQ(
                wqe[NOTIFY_SGE_WORD + SGE_ADDRESS_WORD], reinterpret_cast<uint64_t>(resource.local.data() + 16 * rank));
        });
}

TEST(asccomm_simt_urma_test_suite, SIMT_ATOMIC_FAA_NBI)
{
    check_post_modes(
        opcode::FAA, 2,
        [](auto& comm, auto&& target, auto& resource, uint32_t rank, const auto&... group) {
            return comm.atomic_faa_nbi(
                target, resource.remote.data() + 16 * rank, resource.local.data() + 16 * rank, ADD_VALUE + rank,
                group...);
        },
        [](const uint64_t* wqe, auto& resource, uint32_t rank, bool) {
            EXPECT_EQ(wqe[SQE_WORDS + SGE_LENGTH_WORD], sizeof(ADD_VALUE));
            EXPECT_EQ(wqe[SQE_WORDS + SGE_ADDRESS_WORD], reinterpret_cast<uint64_t>(resource.local.data() + 16 * rank));
            EXPECT_EQ(wqe[ATOMIC_OPERAND_WORD], ADD_VALUE + rank);
            EXPECT_EQ(wqe[ATOMIC_OPERAND_WORD + 1], 0U);
        });
}

TEST(asccomm_simt_urma_test_suite, SIMT_ATOMIC_CAS_NBI)
{
    check_post_modes(
        opcode::CAS, 2,
        [](auto& comm, auto&& target, auto& resource, uint32_t rank, const auto&... group) {
            return comm.atomic_cas_nbi(
                target, resource.remote.data() + 16 * rank, resource.local.data() + 16 * rank, COMPARE_VALUE + rank,
                SWAP_VALUE + rank, group...);
        },
        [](const uint64_t* wqe, auto& resource, uint32_t rank, bool) {
            EXPECT_EQ(wqe[SQE_WORDS + SGE_LENGTH_WORD], sizeof(COMPARE_VALUE));
            EXPECT_EQ(wqe[SQE_WORDS + SGE_ADDRESS_WORD], reinterpret_cast<uint64_t>(resource.local.data() + 16 * rank));
            EXPECT_EQ(
                wqe[ATOMIC_OPERAND_WORD], (static_cast<uint64_t>(COMPARE_VALUE + rank) << 32U) | (SWAP_VALUE + rank));
            EXPECT_EQ(wqe[ATOMIC_OPERAND_WORD + 1], 0U);
        });
}

TEST(asccomm_simt_urma_test_suite, SIMT_GROUP_COMMITS_SUCCESSFUL_ROUNDS_AND_RETRIES_AFTER_DRAIN)
{
    simt_channel_resource resource;
    constexpr uint32_t blocks_per_round = 2 * GROUP_SIZE;
    static_assert(2 * blocks_per_round == QUEUE_DEPTH);
    std::array<std::array<int32_t, 8>, GROUP_SIZE> results{};
    uint64_t published_head = 0;
    int32_t drain_status = -1;
    run_group([&](const simt_test_group& group) {
        const uint32_t rank = group.thread_rank();
        simt_asccomm comm;
        comm.init(nullptr, 0);
        auto batch =
            comm.make_batch_handle(resource.handle(), resource.workspace.data(), resource.workspace.size(), group);
        auto post_round = [&](uint32_t round) {
            const uint32_t offset = (round * GROUP_SIZE + rank) * 16;
            return comm.write_with_notify_nbi(
                batch, resource.remote.data() + offset, resource.local.data() + offset, TRANSFER_SIZE,
                resource.remote.data() + 896, NOTIFY_VALUE + round, group);
        };

        results[rank][0] = comm.batch_commit(batch, group);
        results[rank][1] = post_round(0);
        results[rank][2] = post_round(1);
        results[rank][3] = post_round(2);
        results[rank][4] = comm.batch_commit(batch, group);
        if (rank == 0U) {
            published_head = resource.sq_head;
            for (uint32_t index = 0; index < 2 * GROUP_SIZE; ++index) {
                resource.complete(index, 2 * index + 1);
            }
            drain_status = comm.drain(batch);
        }
        group.sync();
        results[rank][5] = post_round(2);
        results[rank][6] = comm.batch_commit(batch, group);
        results[rank][7] = comm.batch_commit(batch, group);
    });

    const std::array<int32_t, 8> expected = {-1, 0, 0, -1, 0, 0, 0, -1};
    for (uint32_t rank = 0; rank < GROUP_SIZE; ++rank) {
        SCOPED_TRACE(rank);
        EXPECT_EQ(results[rank], expected);
    }
    EXPECT_EQ(published_head, (static_cast<uint64_t>(2 * GROUP_SIZE) << 32U) | QUEUE_DEPTH);
    EXPECT_EQ(drain_status, 0);
    EXPECT_EQ(resource.sq_tail, QUEUE_DEPTH);
    EXPECT_EQ(resource.cq_tail, 2 * GROUP_SIZE);
    EXPECT_EQ(resource.sq_head, (static_cast<uint64_t>(3 * GROUP_SIZE) << 32U) | (3 * blocks_per_round));
    expect_header(
        resource.doorbell.data(), opcode::WRITE_WITH_NOTIFY, resource.remote.data() + (3 * GROUP_SIZE - 1) * 16,
        3 * blocks_per_round, 0);
    EXPECT_EQ(resource.doorbell[NOTIFY_VALUE_WORD], NOTIFY_VALUE + 2);
}

TEST(asccomm_simt_urma_test_suite, SIMT_GROUP_REJECTS_ROUND_WHEN_CQ_IS_FULL)
{
    simt_channel_resource resource(2 * GROUP_SIZE);
    constexpr uint32_t blocks_per_round = GROUP_SIZE + 1;
    static_assert(3 * blocks_per_round <= QUEUE_DEPTH);
    std::array<std::array<int32_t, 4>, GROUP_SIZE> results{};
    run_group([&](const simt_test_group& group) {
        simt_asccomm comm;
        comm.init(nullptr, 0);
        auto batch =
            comm.make_batch_handle(resource.handle(), resource.workspace.data(), resource.workspace.size(), group);
        auto& result = results[group.thread_rank()];
        for (uint32_t round = 0; round < 3; ++round) {
            const uint32_t offset = (round * GROUP_SIZE + group.thread_rank()) * 16;
            result[round] = comm.write_nbi(
                batch, resource.remote.data() + offset, resource.local.data() + offset, TRANSFER_SIZE, group);
        }
        result[3] = comm.batch_commit(batch, group);
    });

    const std::array<int32_t, 4> expected = {0, 0, -1, 0};
    for (uint32_t rank = 0; rank < GROUP_SIZE; ++rank) {
        SCOPED_TRACE(rank);
        EXPECT_EQ(results[rank], expected);
    }
    EXPECT_EQ(resource.sq_head, (static_cast<uint64_t>(2 * GROUP_SIZE) << 32U) | (2 * blocks_per_round));
    EXPECT_EQ(resource.wqe(2 * blocks_per_round)[0], 0U);
    expect_header(
        resource.doorbell.data(), opcode::WRITE, resource.remote.data() + (2 * GROUP_SIZE - 1) * 16,
        2 * blocks_per_round, 1);
}

#if defined(ASCCOMM_SIMT_UT_DEBUG)
TEST(asccomm_simt_urma_debug_test_suite, SIMT_OUT_OF_RANGE_BUFFER_INDEX_TRAPS)
{
    simt_channel_resource resource;
    EXPECT_EXIT(
        asc::simt::get_remote_buffer_addr(resource.handle(), 2), ::testing::ExitedWithCode(EXIT_FAILURE),
        "invalid SIMT Hcomm buffer index");
}
#endif

} // namespace
