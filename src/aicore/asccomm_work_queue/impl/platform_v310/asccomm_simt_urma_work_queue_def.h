/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file asccomm_simt_urma_work_queue_def.h
 * \brief asccomm_work_queue_impl class skeleton shared by the public header and the v310 implementation.
 */

#ifndef IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_WORK_QUEUE_DEF_H
#define IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_WORK_QUEUE_DEF_H

#include <cstdint>
#include <type_traits>

#include "../../../asccomm/common/asccomm_inner_def.h"
#include "../../../utils/simt_utils.h"

namespace asc::simt {
constexpr uint64_t ASCCOMM_SIMT_WRITE_HEADER = 0x0000030030010000ULL;

struct asccomm_sge;
namespace detail {
struct padding_context;
}

constexpr uint32_t ASCCOMM_SIMT_WQEBB_LANES = ASCCOMM_URMA_WQE_BB_SIZE / sizeof(uint64_t);
constexpr int ASCCOMM_SIMT_DWQE_WORDS = ASCCOMM_URMA_DWQE_SIZE / sizeof(uint64_t);
// Every uint32_t SQ position is valid, including UINT32_MAX before wraparound.
constexpr uint64_t ASCCOMM_SIMT_INVALID_RESERVATION = ~uint64_t{0};
constexpr uint32_t ASCCOMM_SIMT_WARP_SIZE = 32U;
constexpr uint32_t ASCCOMM_SIMT_SLOT_WQEBBS = 4U;
constexpr uint32_t ASCCOMM_SIMT_MAX_WQE_BYTES = ASCCOMM_SIMT_SLOT_WQEBBS * ASCCOMM_URMA_WQE_BB_SIZE;
constexpr uint32_t ASCCOMM_SIMT_MAX_SGES =
    (ASCCOMM_SIMT_MAX_WQE_BYTES - sizeof(asccomm_urma_sqe_ctx)) / sizeof(asccomm_urma_sge_ctx);

inline constexpr wqe_config ASCCOMM_SIMT_INLINE_CFG{1U, 0U, 0U, 0U, 1U, 0U};

enum class asccomm_post_opcode : uint8_t {
    WRITE,
    WRITE_VALUE,
    WRITE_WITH_NOTIFY,
    READ,
    FAA,
};

namespace detail {
template <bool with_notify = false>
struct post_send_args {
    GM_ADDR dst_addr;
    const asccomm_sge* sges;
};

template <>
struct post_send_args<true> {
    GM_ADDR dst_addr;
    const asccomm_sge* sges;
    __gm__ void* notify_addr;
    uint64_t notify_value;
};

struct fetch_post_send_args {
    GM_ADDR remote_addr;
    uint64_t local_addr;
    uint32_t num_bytes;
    uint64_t operand = 0U;
};

struct inline_post_send_args {
    GM_ADDR dst_addr;
    const uint8_t* value;
};
} // namespace detail

template <CommProtocol comm_protocol>
class asccomm_peer;

namespace detail {
struct gm_peer {
    uint64_t channel;
    __simt_callee__ __forceinline__ explicit gm_peer(uint64_t addr) : channel(addr) {}
    __simt_callee__ __forceinline__ gm_peer(GM_ADDR channels, uint32_t index);
};
} // namespace detail

template <CommProtocol comm_protocol, bool from_gm = false>
class asccomm_work_queue_impl;

template <bool from_gm>
class asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm> {
public:
    static constexpr CommProtocol protocol = COMM_PROTOCOL_UB_CTP;
    using peer_info = std::conditional_t<from_gm, detail::gm_peer, asccomm_peer<COMM_PROTOCOL_UB_CTP>>;
    using work_queue = asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>;

    static constexpr uint32_t num_wqebb_lanes = ASCCOMM_SIMT_WQEBB_LANES;

    // Compatibility constants below describe upper bounds for ordinary WRITE.
    // Use num_slots(valid_sge_count) for the actual per-request SQ occupancy.
    static constexpr uint32_t num_wqebbs_per_sqe_slot = ASCCOMM_SIMT_SLOT_WQEBBS;

    static constexpr uint32_t num_max_sges_per_write = ASCCOMM_SIMT_MAX_SGES;

    static constexpr uint32_t num_write_wqebbs = ASCCOMM_SIMT_SLOT_WQEBBS;

    static constexpr uint32_t num_write_with_notify_wqebbs = 2U;

    static constexpr uint32_t num_max_sqe_bytes = ASCCOMM_SIMT_SLOT_WQEBBS * ASCCOMM_URMA_WQE_BB_SIZE;

    static constexpr uint32_t num_wqebbs_per_write = ASCCOMM_SIMT_SLOT_WQEBBS;

    static constexpr uint32_t num_dwqe_words = 2U * ASCCOMM_SIMT_WQEBB_LANES;

    __simt_callee__ __forceinline__ asccomm_work_queue_impl() = default;

    __simt_callee__ __forceinline__ asccomm_work_queue_impl(
        __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx);

    // Bind caller-initialized UB buffers without reading the channel table or clearing batch state.
    __simt_callee__ __forceinline__ asccomm_work_queue_impl(__ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff);

    __simt_callee__ __forceinline__
    asccomm_work_queue_impl(__ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, uint64_t channel_addr);

    // Deferred posts require a shared, aligned batch at a nonzero UB address.
    // Zero it before first use. A null batch leaves the queue unbound for deferred posts.
    __simt_callee__ __forceinline__ asccomm_work_queue_impl(uint64_t channel_addr, __ubuf__ uint8_t* batch);
    __simt_callee__ __forceinline__ asccomm_work_queue_impl(GM_ADDR channels, uint32_t index, __ubuf__ uint8_t* batch);

    __simt_callee__ __forceinline__ __ubuf__ work_queue* wq_buff() const
    {
        static_assert(!from_gm, "Only a UB queue has a persistent work queue buffer");
        return reinterpret_cast<__ubuf__ work_queue*>(info_addr);
    }

    __simt_callee__ __forceinline__ int32_t enforce_tail_ack() const;

    template <
        bool do_commit = true, typename coop_group = asccomm_coop_thread, auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t write_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;

    template <
        uint32_t sge_num, bool do_commit = true, typename coop_group = asccomm_coop_thread,
        auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t
    write_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, const asccomm_sge* sges) const;

    template <
        bool do_commit = true, typename coop_group = asccomm_coop_thread, auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t read_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const;

    template <
        typename T, bool do_commit = true, typename coop_group = asccomm_coop_thread,
        auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t atomic_faa_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR fetch_addr, T add_val) const;

    template <
        typename T, bool do_commit = true, typename coop_group = asccomm_coop_thread,
        auto const& config = ASCCOMM_SIMT_INLINE_CFG>
    __simt_callee__ __forceinline__ int32_t
    write_value_nbi(const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, T value) const;

    template <
        bool do_commit = true, typename coop_group = asccomm_coop_thread, auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
    __simt_callee__ __forceinline__ int32_t write_with_notify_nbi(
        const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes,
        GM_ADDR notify_addr, uint64_t notify_value) const;

    template <
        asccomm_urma_op_code op = asccomm_urma_op_code::WRITE,
        std::enable_if_t<asc::detail::is_work_queue_sge_op<op>, int> = 0>
    __simt_callee__ static constexpr uint32_t num_slots(uint32_t num_sges)
    {
        constexpr uint32_t fixed_bytes =
            sizeof(asccomm_urma_sqe_ctx) +
            (op == asccomm_urma_op_code::WRITE_WITH_NOTIFY ? sizeof(asccomm_urma_notify_ctx) : 0U);
        constexpr uint32_t max_sges = (ASCCOMM_SIMT_MAX_WQE_BYTES - fixed_bytes) / sizeof(asccomm_urma_sge_ctx);
        return num_sges >= 1U && num_sges <= max_sges ?
                   (fixed_bytes + num_sges * sizeof(asccomm_urma_sge_ctx) + 63U) / 64U :
                   0U;
    }

    template <asccomm_urma_op_code op, std::enable_if_t<asc::detail::is_work_queue_fixed_op<op>, int> = 0>
    __simt_callee__ static constexpr uint32_t num_slots()
    {
        return op == asccomm_urma_op_code::NOP ? 1U : 2U;
    }

    template <
        asccomm_urma_op_code op, typename T,
        std::enable_if_t<
            op == asccomm_urma_op_code::WRITE && std::is_trivially_copyable_v<T> && (sizeof(T) <= 16U), int> = 0>
    __simt_callee__ static constexpr uint32_t num_slots()
    {
        return (sizeof(asccomm_urma_sqe_ctx) + sizeof(T) + 63U) / 64U;
    }
    __simt_callee__ __forceinline__ uint32_t get_sq_pi() const;
    __simt_callee__ __forceinline__ uint32_t get_sq_ci() const;
    __simt_callee__ __forceinline__ uint32_t get_sq_depth() const;
    __simt_callee__ __forceinline__ uint32_t get_cq_pi() const;
    __simt_callee__ __forceinline__ uint32_t get_cq_ci() const;
    __simt_callee__ __forceinline__ uint32_t get_cq_depth() const;
    template <auto const& config, typename coop_group>
    __simt_callee__ __forceinline__ int32_t write_nbi(
        const coop_group& group, uint32_t sq_pi, const peer_info& peer, GM_ADDR dst_addr, uint32_t num_valid_sges,
        const asccomm_sge& sge) const;
    template <typename coop_group>
    __simt_callee__ __forceinline__ void ring_doorbell(
        const coop_group& group, uint32_t end_sq_pi, uint32_t num_cqe) const;
    template <uint64_t timeout_cycles, typename coop_group>
    __simt_callee__ __forceinline__ int32_t
    drain_until(const coop_group& group, uint32_t free_sqes, uint32_t free_cqes) const;

    template <typename coop_group>
    __simt_callee__ __forceinline__ void ring_doorbell(const coop_group& group) const;

    template <uint64_t timeout_cycles>
    __simt_callee__ __forceinline__ int32_t drain() const;

    template <uint64_t timeout_cycles, typename coop_group>
    __simt_callee__ __forceinline__ int32_t drain(const coop_group& group) const;

    __simt_callee__ __forceinline__ void attach(
        __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, uint64_t channel_addr);

    // Shared SIMT reservation state. Zero-initialize once before attaching producers.
    struct ub_batch_state {
        uint32_t wqebb_count; // Total reservation in WQEBBs relative to the unpublished SQ head.
        uint32_t last_offset; // Largest WQE start offset in the current batch.
        uint32_t failed;      // A reservation failed; finalization must discard the batch before publication.
        uint32_t cqe_count;   // Explicit CQE requests, one per WQE regardless of WQEBB count.
    };

    // GM has no persistent UB queue descriptor to hold an acknowledged, unpublished tail.
    struct gm_batch_state : ub_batch_state {
        uint32_t pending_tail_wqebbs;
    };
    using batch_state = std::conditional_t<from_gm, gm_batch_state, ub_batch_state>;

private:
    __simt_callee__ __forceinline__ explicit asccomm_work_queue_impl(const asccomm_work_queue_impl* binding);
    __simt_callee__ __forceinline__ auto* queue_info() const;
    template <typename coop_group>
    __simt_callee__ __forceinline__ void publish(const coop_group& group) const;
    template <uint64_t timeout_cycles>
    __simt_callee__ __forceinline__ int32_t drain_queue() const;
    template <uint64_t timeout_cycles, typename coop_group>
    __simt_callee__ __forceinline__ int32_t drain_queue(const coop_group& group) const;
    template <typename coop_group>
    __simt_callee__ __forceinline__ void commit_doorbell_padding(
        const coop_group& group, const detail::padding_context& pad, uint64_t end_pi) const;
    __simt_callee__ __forceinline__ void init(
        __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx);

    __simt_callee__ __forceinline__ __ubuf__ batch_state* batch() const;

    template <uint64_t timeout_cycles>
    __simt_callee__ __forceinline__ uint64_t reserve_implicit_sq(const uint32_t reserve_wqebbs) const;

    __simt_callee__ __forceinline__ uint64_t reserve_batch_sq(const uint32_t reserve_wqebbs) const;

    template <bool tail_finalized = false>
    __simt_callee__ __forceinline__ void advance_implicit_sq() const;

    template <
        uint64_t timeout_cycles, uint32_t sge_num, asccomm_post_opcode opcode, bool do_commit,
        uint32_t inline_bytes = 0U, auto const& config = ASCCOMM_DEFAULT_WQE_CFG, typename coop_group,
        typename post_args>
    __simt_callee__ __forceinline__ int32_t
    post_send(const coop_group& group, const peer_info& peer, const post_args& args) const;

    __simt_callee__ __forceinline__ int32_t advance_batch() const;

    // UB stores the shared descriptor address. GM binds the queue layout at construction
    // and refreshes cursors in a private copy for each operation.
    mutable std::conditional_t<from_gm, work_queue, uint64_t> info_addr{};

    uint64_t stage_addr = 0U;

    uint64_t channel = 0U;

    mutable uint32_t implicit_begin_head = 0U;

    mutable uint32_t implicit_wqebbs = 0U;

    mutable bool implicit_active = false;

    static constexpr int32_t poll_cq_success = 0;

    static constexpr int32_t poll_cq_unavailable = 1;

    // Poll one CQE and advance the local SQ completion tail. The caller owns CQ tail and
    // doorbell updates so this helper can serve both drain and the incremental reservation path.
    template <uint64_t timeout_cycles = ASCCOMM_POLLCQ_CYCLES>
    __simt_callee__ __forceinline__ int32_t poll_cq_entry(const uint32_t current, uint32_t& released) const;

    // Reap one completed CQE, matching the SIMD PullCq behavior. This is used only by
    // the single-producer path, where no other producer can race the CQ tail update.
    template <uint64_t timeout_cycles>
    __simt_callee__ __forceinline__ bool pull_cq_one() const;

    __simt_callee__ __forceinline__ static bool is_valid_sge(const asccomm_sge& sge);

    template <uint32_t sge_num>
    __simt_callee__ __forceinline__ static uint32_t count_scalar_sges(const asccomm_sge* sges);

    using resolved_peer = std::conditional_t<from_gm, asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>, peer_info>;

    template <
        uint32_t sge_num, asccomm_post_opcode opcode, uint32_t inline_bytes, uint64_t flags, bool do_commit,
        typename coop_group, typename post_args>
    __simt_callee__ __forceinline__ void fill_sq_warp_lane(
        const coop_group& group, const resolved_peer& peer, const post_args& args, const uint32_t head,
        const uint32_t runtime_wqebb_count, const uint32_t active_sges, const uint32_t valid_sge_mask) const;

    template <uint32_t payload_words, uint32_t inline_bytes>
    __simt_callee__ __forceinline__ static uint64_t build_value_word(
        const resolved_peer& peer, const detail::inline_post_send_args& args, const uint32_t word,
        const uint32_t sq_idx);

    __simt_callee__ __forceinline__ static uint64_t build_notify_word(
        const resolved_peer& peer, const detail::post_send_args<true>& args, const uint32_t word,
        const uint32_t sq_idx);
};

} // namespace asc::simt

#endif // IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_WORK_QUEUE_DEF_H
