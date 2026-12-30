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
 * \file asccomm_simt_urma_work_queue.h
 * \brief SIMT Jetty implementation.
 *
 * A WRITE occupies the WQEBBs required by its 48-byte header and active SGEs,
 * up to four WQEBBs for thirteen SGEs. SIMT fills the SQ; publication can be
 * finalized by ring_doorbell().
 */
#ifndef IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_WORK_QUEUE_H
#define IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_WORK_QUEUE_H

#include <cstddef>
#include <cstdint>
#include <kernel_operator.h>
#include <simt_api/device_atomic_functions.h>
#include <simt_api/device_warp_functions.h>
#include <simt_api/cooperative_groups.h>
#include <utils/debug/asc_assert.h>

#include "asccomm_simt_urma_work_queue_def.h"
#include "../../../asccomm/common/asccomm_inner_def.h"
#include "../../../asccomm/common/asccomm_simt_utils.h"
#include "../../../utils/simt_utils.h"

namespace asc::simt {
constexpr uint32_t ASCCOMM_SIMT_SQE_HEADER_WORDS = 6U;
constexpr uint64_t ASCCOMM_SIMT_FINAL_FLAGS = (1ULL << 18U) | (1ULL << 19U) | (1ULL << 21U);
constexpr uint64_t ASCCOMM_SIMT_PAD_CONTROL_FLAGS = (1ULL << 28U) | (1ULL << 29U);
constexpr uint64_t ASCCOMM_SIMT_PAD_FINAL_FLAGS =
    (1ULL << 16U) | ASCCOMM_SIMT_FINAL_FLAGS | ASCCOMM_SIMT_PAD_CONTROL_FLAGS;
constexpr uint64_t ASCCOMM_SIMT_PAD_PUBLISH_FLAGS = ASCCOMM_SIMT_PAD_FINAL_FLAGS & ~(1ULL << 21U);

// SQ and DWQE use the same two zero-SGE WRITEs to avoid intermittent NOP hangs.
constexpr uint64_t ASCCOMM_SIMT_PAD_HEADER = static_cast<uint64_t>(asccomm_urma_op_code::WRITE) << 40U;

template <uint32_t sge_num, asccomm_post_opcode opcode, uint32_t inline_bytes>
__simt_callee__ constexpr uint32_t post_send_payload_words()
{
    if constexpr (opcode == asccomm_post_opcode::WRITE || opcode == asccomm_post_opcode::READ) {
        return ASCCOMM_SIMT_SQE_HEADER_WORDS + sge_num * 2U;
    } else if constexpr (opcode == asccomm_post_opcode::WRITE_WITH_NOTIFY || opcode == asccomm_post_opcode::FAA) {
        return 2U * ASCCOMM_SIMT_WQEBB_LANES;
    } else {
        return ASCCOMM_SIMT_SQE_HEADER_WORDS + (inline_bytes + sizeof(uint64_t) - 1U) / sizeof(uint64_t);
    }
}

template <uint32_t sge_num, asccomm_post_opcode opcode, uint32_t inline_bytes>
__simt_callee__ constexpr uint32_t post_send_payload_wqebbs()
{
    return (post_send_payload_words<sge_num, opcode, inline_bytes>() + ASCCOMM_SIMT_WQEBB_LANES - 1U) /
           ASCCOMM_SIMT_WQEBB_LANES;
}

// SIMD and SIMT describe the same hardware queues and exchange these descriptors through UB,
// so both use the single definition in jetty/common; the layout and the size/offset asserts
// live with the definition.

namespace detail {

// AIN also passes wqe_entry, which has no software polling field.
template <typename Config>
__simt_callee__ constexpr auto auto_poll_cq(const Config& cfg, int) -> decltype(static_cast<bool>(cfg.auto_poll_cq))
{
    return cfg.auto_poll_cq;
}

template <typename Config>
__simt_callee__ constexpr bool auto_poll_cq(const Config&, long)
{
    return false;
}

template <auto const& config, bool inline_data, bool request_cqe>
__simt_callee__ constexpr uint64_t wqe_flags()
{
    if constexpr (inline_data) {
        static_assert(asc::asccomm_config_inline_en(config), "SIMT write_value_nbi requires inline_en = 1");
    } else {
        static_assert(!asc::asccomm_config_inline_en(config), "SIMT SGE requests require inline_en = 0");
    }
    return (static_cast<uint64_t>(config.odr) << 16U) | (static_cast<uint64_t>(config.fence) << 19U) |
           (static_cast<uint64_t>(config.se) << 20U) | (static_cast<uint64_t>(request_cqe) << 21U);
}

template <typename T>
__simt_callee__ __forceinline__ T load(const uint64_t addr, const uint32_t offset)
{
    return *reinterpret_cast<__gm__ T*>(addr + offset);
}

// A runtime subscript on a private array can spill the entire peer to local memory.
// Keep the four routing words in registers. UB descriptors support direct indexing.
template <bool from_gm, typename Entity>
__simt_callee__ __forceinline__ uint64_t route_word(const Entity* peer, uint32_t index)
{
    if constexpr (from_gm) {
        const uint64_t low = index == 0U ? peer->tp_id_num_sges_remote_token_id : peer->remote_eid[0];
        const uint64_t high = index == 2U ? peer->remote_eid[1] : peer->remote_token_value_udf;
        return index < 2U ? low : high;
    } else {
        return reinterpret_cast<__ubuf__ const uint64_t*>(peer)[index];
    }
}

template <bool from_gm, typename Entity>
__simt_callee__ __forceinline__ uint64_t
peer_word(const Entity* p, const uint32_t word, const uint32_t sge_num, GM_ADDR dst_addr)
{
    const uint64_t cached = route_word<from_gm>(p, word - 1U);
    const uint64_t word1 = (cached & 0x000FFFFF00FFFFFFULL) | (static_cast<uint64_t>(sge_num) << 24U);
    const uint64_t word1_mask = 0ULL - static_cast<uint64_t>(word == 1U);
    const uint64_t word5_mask = 0ULL - static_cast<uint64_t>(word == 5U);
    return (cached & ~(word1_mask | word5_mask)) | (word1 & word1_mask) |
           (reinterpret_cast<uint64_t>(dst_addr) & word5_mask);
}

// A published tail carries the exclusive payload end, even across PI wrap.
__simt_callee__ __forceinline__ uint64_t tail_header(uint64_t value, uint32_t end)
{
    return (value & ~0xFFFFULL) | (end & 0xFFFFU) | ASCCOMM_SIMT_FINAL_FLAGS;
}

template <uint64_t flags, bool do_commit>
__simt_callee__ __forceinline__ uint64_t
apply_header_flags(uint64_t value, uint32_t word, uint32_t head, uint32_t wqebbs)
{
    constexpr uint64_t default_flags = ASCCOMM_SIMT_WRITE_HEADER & (0x3FULL << 16U);
    if (word == 0U) {
        if constexpr (flags != default_flags) {
            value = (value & ~(0x3FULL << 16U)) | flags;
        }
        if constexpr (do_commit) {
            value = tail_header(value, head + wqebbs);
        } else if constexpr ((flags & (1ULL << 21U)) != 0U) {
            // Intermediate completions identify the last occupied BB, as in indexed WRITE.
            value = (value & ~0xFFFFULL) | ((head + wqebbs - 1U) & 0xFFFFU);
        }
    }
    return value;
}

template <bool from_gm, asccomm_urma_op_code opcode, bool warp_lane = false, typename Entity>
__simt_callee__ __forceinline__ uint64_t
fetch_word(const Entity* peer, const fetch_post_send_args& args, uint32_t word, uint32_t sq_idx)
{
    constexpr uint64_t header =
        (ASCCOMM_SIMT_WRITE_HEADER & ~(0xFFULL << 40U)) | (static_cast<uint64_t>(opcode) << 40U);
    if constexpr (warp_lane && opcode == asccomm_urma_op_code::READ) {
        // A READ has one SGE. Keep all lanes on the same path, including inactive lanes above word 7.
        const uint64_t cached = route_word<from_gm>(peer, (word - 1U) & 3U);
        const uint64_t routing = (cached & 0x000FFFFF00FFFFFFULL) | (1ULL << 24U);
        uint64_t value = word == 1U ? routing : cached;
        value = word == 5U ? reinterpret_cast<uint64_t>(args.remote_addr) : value;
        value = word == 0U ? header | sq_idx : value;
        value = word == ASCCOMM_SIMT_SQE_HEADER_WORDS ? args.num_bytes : value;
        return word == ASCCOMM_SIMT_SQE_HEADER_WORDS + 1U ? args.local_addr : value;
    }
    if (word == 0U)
        return header | sq_idx;
    if (word < ASCCOMM_SIMT_SQE_HEADER_WORDS)
        return peer_word<from_gm>(peer, word, 1U, args.remote_addr);
    if (word == ASCCOMM_SIMT_SQE_HEADER_WORDS)
        return args.num_bytes;
    if (word == ASCCOMM_SIMT_SQE_HEADER_WORDS + 1U)
        return args.local_addr;
    return 0U;
}

// Words 1..4 have the same layout in the UB peer and every supported SIMT payload WQE.
struct padding_context {
    uint64_t routing;
    uint64_t eid_lo;
    uint64_t eid_hi;
    uint64_t token_value;
};

__simt_callee__ __forceinline__ padding_context padding_from_sqe(__gm__ const uint64_t* header)
{
    return {header[1], header[2], header[3], header[4]};
}

template <typename Queue>
__simt_callee__ __forceinline__ __gm__ uint64_t* sq_header(const Queue* info, uint32_t pi)
{
    const uint32_t slot = pi & (info->sq_depth - 1U);
    return reinterpret_cast<__gm__ uint64_t*>(info->sq_base_addr) +
           static_cast<uint64_t>(slot) * ASCCOMM_SIMT_WQEBB_LANES;
}

} // namespace detail

namespace detail {
__simt_callee__ __forceinline__ uint64_t jetty_channel(GM_ADDR channels, uint32_t index)
{
    ASCCOMM_SIMT_DEBUG_TRAP_IF(channels == nullptr, "invalid SIMT channel table\n");
    return reinterpret_cast<__gm__ uint64_t*>(channels)[index];
}

template <typename Queue>
__simt_callee__ __forceinline__ void load_jetty_layout(Queue* wq_buff, uint64_t channel_addr)
{
    ASCCOMM_SIMT_DEBUG_TRAP_IF(channel_addr == 0U, "invalid SIMT asccomm_work_queue channel\n");
    const uint64_t sq_ctx_addr = detail::load<uint64_t>(channel_addr, offsetof(ChannelEntity, sqContextAddr));
    const uint64_t cq_ctx_addr = detail::load<uint64_t>(channel_addr, offsetof(ChannelEntity, cqContextAddr));
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        sq_ctx_addr == 0U || cq_ctx_addr == 0U, "invalid SIMT asccomm_work_queue channel context\n");
    auto* sq = reinterpret_cast<__gm__ SqContext*>(sq_ctx_addr) + ASCCOMM_URMA_DEFAULT_QP_IDX;
    auto* cq = reinterpret_cast<__gm__ CqContext*>(cq_ctx_addr) + ASCCOMM_URMA_DEFAULT_QP_IDX;
    wq_buff->channel_addr = channel_addr;
    wq_buff->pending_tail_wqebbs = 0U;
    wq_buff->sq_base_addr = sq->contextInfo.ubJfs.sqVa;
    wq_buff->sq_head_addr = sq->contextInfo.ubJfs.headAddr;
    wq_buff->sq_tail_addr = sq->contextInfo.ubJfs.tailAddr;
    wq_buff->sq_doorbell_addr = sq->contextInfo.ubJfs.dbVa;
    wq_buff->cq_base_addr = cq->contextInfo.ubJfc.scqVa;
    wq_buff->cq_tail_addr = cq->contextInfo.ubJfc.tailAddr;
    wq_buff->cq_doorbell_addr = cq->contextInfo.ubJfc.dbVa;
    wq_buff->num_wqebb_bytes = sq->contextInfo.ubJfs.wqeSize;
    wq_buff->num_cqe_bytes = cq->contextInfo.ubJfc.cqeSize;
    wq_buff->sq_depth = sq->contextInfo.ubJfs.sqDepth;
    wq_buff->cq_depth = cq->contextInfo.ubJfc.cqDepth;
    ASCCOMM_SIMT_DEBUG_TRAP_IF(wq_buff->sq_head_addr == 0U, "invalid SIMT asccomm_work_queue SQ head\n");
}

template <typename Queue>
__simt_callee__ __forceinline__ void load_jetty_cursors(Queue* wq_buff)
{
    wq_buff->packed_head = *reinterpret_cast<__gm__ uint64_t*>(wq_buff->sq_head_addr);
    wq_buff->cq_tail = *reinterpret_cast<__gm__ uint32_t*>(wq_buff->cq_tail_addr);
    wq_buff->sq_tail = *reinterpret_cast<__gm__ uint32_t*>(wq_buff->sq_tail_addr);
}

template <typename Queue>
__simt_callee__ __forceinline__ void load_jetty_queue(Queue* wq_buff, uint64_t channel_addr)
{
    load_jetty_layout(wq_buff, channel_addr);
    load_jetty_cursors(wq_buff);
}

template <typename Entity>
__simt_callee__ __forceinline__ void load_jetty_peer(Entity* entity, uint64_t channel_addr)
{
    ASCCOMM_SIMT_DEBUG_TRAP_IF(channel_addr == 0U, "invalid SIMT asccomm_peer channel\n");
    const uint64_t sq_ctx_addr = detail::load<uint64_t>(channel_addr, offsetof(ChannelEntity, sqContextAddr));
    const uint64_t rb_addr = detail::load<uint64_t>(channel_addr, offsetof(ChannelEntity, remoteBufferAddr));
    const uint32_t rb_num = detail::load<uint32_t>(channel_addr, offsetof(ChannelEntity, remoteBufferNum));
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        sq_ctx_addr == 0U || rb_addr == 0U || rb_num == 0U, "invalid SIMT asccomm_peer channel context\n");
    auto* sq = reinterpret_cast<__gm__ SqContext*>(sq_ctx_addr) + ASCCOMM_URMA_DEFAULT_QP_IDX;
    auto* rb = reinterpret_cast<__gm__ RegedBufferEntity*>(rb_addr) + rb_num - 1U;
    entity->tp_id_num_sges_remote_token_id =
        static_cast<uint64_t>(sq->contextInfo.ubJfs.tpID) |
        (static_cast<uint64_t>(rb->bufferInfo.rma.protectionInfo.memInfo.ub.tokenId) << 32U);
    // Read the aligned 16-byte remote EID as two 64-bit words.
    static_assert(
        alignof(SqContext) >= alignof(uint64_t) &&
            offsetof(SqContext, contextInfo.ubJfs.remoteEID) % alignof(uint64_t) == 0U,
        "UB JFS remote EID must be word-aligned");
    const auto* remote_eid = reinterpret_cast<__gm__ const uint64_t*>(sq->contextInfo.ubJfs.remoteEID);
    entity->remote_eid[0] = remote_eid[0];
    entity->remote_eid[1] = remote_eid[1];
    entity->remote_token_value_udf = rb->bufferInfo.rma.protectionInfo.memInfo.ub.tokenValue;
    entity->remote_base_addr = rb->bufferInfo.rma.addr;
    entity->remote_buffer_size = rb->bufferInfo.rma.size;
}

__simt_callee__ __forceinline__ gm_peer::gm_peer(GM_ADDR channels, uint32_t index)
    : channel(jetty_channel(channels, index))
{}

// Resolve once per post. UB already has a shared descriptor, GM needs a fresh local copy.
template <typename Peer>
__simt_callee__ __forceinline__ decltype(auto) resolve_peer(const Peer& peer)
{
    if constexpr (std::is_same_v<Peer, gm_peer>) {
        asccomm_peer_entity<COMM_PROTOCOL_UB_CTP> fields;
        load_jetty_peer(&fields, peer.channel);
        return fields;
    } else {
        return peer;
    }
}

template <typename Peer>
__simt_callee__ __forceinline__ auto peer_data(const Peer& peer)
{
    if constexpr (std::is_same_v<Peer, asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>>)
        return &peer;
    else
        return peer.entity;
}

// Internal AIN binding. Rebind when channel storage or queue geometry changes.
// Zero the shared batch once before first use. All producers must join before publication.
using gm_work_queue = asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, true>;
} // namespace detail

__simt_callee__ __forceinline__
asccomm_peer<COMM_PROTOCOL_UB_CTP>::asccomm_peer(__ubuf__ peer_entity* entity, GM_ADDR channels, uint32_t channel_idx)
{
    this->entity = entity;
    const uint64_t channels_addr = reinterpret_cast<uint64_t>(channels);
    ASCCOMM_SIMT_DEBUG_TRAP_IF(channels_addr == 0U || entity == nullptr, "invalid SIMT asccomm_peer initialization\n");
    const uint64_t channel_addr = *reinterpret_cast<__gm__ uint64_t*>(channels_addr + channel_idx * sizeof(uint64_t));
    detail::load_jetty_peer(entity, channel_addr);
    valid = true;
}

// Reuse the initialized descriptor across producer warps. In a 950PR device sample,
// performing the full lookup on 512 threads instead of one increased the median
// barrier-inclusive VF window from 1197 to 1604 ticks.
__simt_callee__ __forceinline__ asccomm_peer<COMM_PROTOCOL_UB_CTP>::asccomm_peer(__ubuf__ peer_entity* entity)
    : entity(entity), valid(entity != nullptr)
{}

template <bool from_gm>
__simt_callee__ __forceinline__ asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::asccomm_work_queue_impl(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx)
{
    init(wq_buff, wqe_buff, channels, channel_idx);
}

template <bool from_gm>
__simt_callee__ __forceinline__ asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::asccomm_work_queue_impl(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff)
{
    // On two 950PR devices, initializing once and attaching on 16 warps saved 398
    // clock64 ticks at P50 on each device versus initializing on all 512 threads.
    // Both VF windows included the same three block barriers.
    info_addr = reinterpret_cast<uint64_t>(wq_buff);
    stage_addr = reinterpret_cast<uint64_t>(wqe_buff);
}

template <bool from_gm>
__simt_callee__ __forceinline__ asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::asccomm_work_queue_impl(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, uint64_t channel_addr)
{
    attach(wq_buff, wqe_buff, channel_addr);
}

template <bool from_gm>
__simt_callee__ __forceinline__ asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::asccomm_work_queue_impl(
    uint64_t channel_addr, __ubuf__ uint8_t* batch)
    : stage_addr(reinterpret_cast<uint64_t>(batch)), channel(channel_addr)
{
    static_assert(from_gm, "GM queue requires a GM binding");
    detail::load_jetty_layout(&info_addr, channel_addr);
}

template <bool from_gm>
__simt_callee__ __forceinline__ asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::asccomm_work_queue_impl(
    GM_ADDR channels, uint32_t index, __ubuf__ uint8_t* batch)
    : asccomm_work_queue_impl(detail::jetty_channel(channels, index), batch)
{}

// Reuse the bound layout and refresh live cursors in a private copy for this operation.
template <bool from_gm>
__simt_callee__ __forceinline__
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::asccomm_work_queue_impl(const asccomm_work_queue_impl* binding)
    : info_addr(binding->info_addr), stage_addr(binding->stage_addr), channel(binding->channel)
{
    detail::load_jetty_cursors(&info_addr);
}

template <bool from_gm>
__simt_callee__ __forceinline__ auto* asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::queue_info() const
{
    if constexpr (from_gm)
        return &info_addr;
    else
        return wq_buff();
}

template <bool from_gm>
template <uint32_t sge_num, bool do_commit, typename coop_group, auto const& config>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::write_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, const asccomm_sge* sges) const
{
    static_assert(asccomm_coop_traits<coop_group>::warp_capable, "multi-SGE write requires warp lanes");
    const uint32_t lane = static_cast<uint32_t>(group.thread_rank()) % ASCCOMM_SIMT_WARP_SIZE;
    asccomm_sge lane_sge{};
    if (lane < sge_num)
        lane_sge = sges[lane];
    const detail::post_send_args<> args{dst_addr, &lane_sge};
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.post_send<ASCCOMM_POLLCQ_CYCLES, sge_num, asccomm_post_opcode::WRITE, do_commit, 0U, config>(
            group, peer, args);
    } else {
        return post_send<ASCCOMM_POLLCQ_CYCLES, sge_num, asccomm_post_opcode::WRITE, do_commit, 0U, config>(
            group, peer, args);
    }
}

template <bool from_gm>
template <bool do_commit, typename coop_group, auto const& config>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::write_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const
{
    if (num_bytes == 0U || num_bytes > ASCCOMM_URMA_MAX_TRANSFER_BYTES)
        return -1;
    const asccomm_sge sge{reinterpret_cast<uint64_t>(src_addr), static_cast<uint32_t>(num_bytes)};
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::WRITE, do_commit, 0U, config>(
            group, peer, detail::post_send_args<>{dst_addr, &sge});
    } else if constexpr (asccomm_coop_traits<coop_group>::warp_capable) {
        return write_nbi<1U, do_commit, coop_group, config>(group, peer, dst_addr, &sge);
    } else {
        return post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::WRITE, do_commit, 0U, config>(
            group, peer, detail::post_send_args<>{dst_addr, &sge});
    }
}

template <bool from_gm>
template <bool do_commit, typename coop_group, auto const& config>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::read_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes) const
{
    if (num_bytes == 0U || num_bytes > ASCCOMM_URMA_MAX_TRANSFER_BYTES)
        return -1;
    const detail::fetch_post_send_args args{
        src_addr, reinterpret_cast<uint64_t>(dst_addr), static_cast<uint32_t>(num_bytes)};
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::READ, do_commit, 0U, config>(
            group, peer, args);
    } else {
        return post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::READ, do_commit, 0U, config>(
            group, peer, args);
    }
}

template <bool from_gm>
template <typename T, bool do_commit, typename coop_group, auto const& config>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::atomic_faa_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR fetch_addr, T add_val) const
{
    static_assert(
        std::is_same_v<T, int32_t> || std::is_same_v<T, uint32_t> || std::is_same_v<T, int64_t> ||
            std::is_same_v<T, uint64_t>,
        "atomic_faa_nbi requires a 32-bit or 64-bit integer");
    using unsigned_type = std::make_unsigned_t<T>;
    const detail::fetch_post_send_args args{
        dst_addr, reinterpret_cast<uint64_t>(fetch_addr), sizeof(T), static_cast<unsigned_type>(add_val)};
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::FAA, do_commit, 0U, config>(
            group, peer, args);
    } else {
        return post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::FAA, do_commit, 0U, config>(group, peer, args);
    }
}

template <bool from_gm>
template <typename T, bool do_commit, typename coop_group, auto const& config>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::write_value_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, T value) const
{
    static_assert(
        sizeof(T) <= ASCCOMM_URMA_WQE_BB_SIZE - ASCCOMM_SIMT_SQE_HEADER_WORDS * sizeof(uint64_t),
        "inline value does not fit in a URMA WQEBB");
    const detail::inline_post_send_args args{dst_addr, reinterpret_cast<const uint8_t*>(&value)};
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue
            .post_send<ASCCOMM_POLLCQ_CYCLES, 0U, asccomm_post_opcode::WRITE_VALUE, do_commit, sizeof(T), config>(
                group, peer, args);
    } else {
        return post_send<ASCCOMM_POLLCQ_CYCLES, 0U, asccomm_post_opcode::WRITE_VALUE, do_commit, sizeof(T), config>(
            group, peer, args);
    }
}

template <bool from_gm>
template <bool do_commit, typename coop_group, auto const& config>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::write_with_notify_nbi(
    const coop_group& group, const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes,
    GM_ADDR notify_addr, uint64_t notify_value) const
{
    if (num_bytes == 0U || num_bytes > ASCCOMM_URMA_MAX_TRANSFER_BYTES)
        return -1;
    const asccomm_sge sges[] = {{reinterpret_cast<uint64_t>(src_addr), static_cast<uint32_t>(num_bytes)}};
    const detail::post_send_args<true> args{dst_addr, sges, notify_addr, notify_value};
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue
            .post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::WRITE_WITH_NOTIFY, do_commit, 0U, config>(
                group, peer, args);
    } else {
        return post_send<ASCCOMM_POLLCQ_CYCLES, 1U, asccomm_post_opcode::WRITE_WITH_NOTIFY, do_commit, 0U, config>(
            group, peer, args);
    }
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::get_sq_pi() const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.queue_info()->sq_head;
    } else {
        return wq_buff()->sq_head;
    }
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::get_sq_ci() const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.queue_info()->sq_tail;
    } else {
        return wq_buff()->sq_tail;
    }
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::get_sq_depth() const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.queue_info()->sq_depth;
    } else {
        return wq_buff()->sq_depth;
    }
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::get_cq_pi() const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.queue_info()->expected_cq_head;
    } else {
        return wq_buff()->expected_cq_head;
    }
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::get_cq_ci() const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.queue_info()->cq_tail;
    } else {
        return wq_buff()->cq_tail;
    }
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::get_cq_depth() const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.queue_info()->cq_depth;
    } else {
        return wq_buff()->cq_depth;
    }
}

template <bool from_gm>
template <auto const& config, typename coop_group>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::write_nbi(
    const coop_group& group, uint32_t sq_pi, const peer_info& peer, GM_ADDR dst_addr, uint32_t num_valid_sges,
    const asccomm_sge& sge) const
{
    static_assert(asccomm_coop_traits<coop_group>::warp_capable, "SQ-indexed WRITE requires a warp-capable group");
    static_assert(!asc::asccomm_config_inline_en(config), "SGE WRITE requires inline_en = 0");
    static_assert(!detail::auto_poll_cq(config, 0), "SQ-indexed WRITE requires caller-managed CQ polling");
    // sq_pi identifies space the caller already reserved. Producers can fill disjoint
    // WQEs concurrently without an atomic reservation or a CQ poll on each WRITE.
    // The caller supplies a dense prefix and its warp-uniform count. This avoids a
    // ballot and per-lane compaction and sizes the reservation for the actual payload.
    if (num_valid_sges == 0U || num_valid_sges > ASCCOMM_SIMT_MAX_SGES) {
        return -1;
    }
    constexpr uint64_t flags = (ASCCOMM_SIMT_WRITE_HEADER & ~(0x7FULL << 16U)) |
                               (static_cast<uint64_t>(config.odr) << 16U) |
                               (static_cast<uint64_t>(config.fence) << 19U) |
                               (static_cast<uint64_t>(config.se) << 20U) | (static_cast<uint64_t>(config.cqe) << 21U);
    const uint32_t lane = group.thread_rank() % ASCCOMM_SIMT_WARP_SIZE;
    const uint32_t count = num_valid_sges;
    const uint32_t words = ASCCOMM_SIMT_SQE_HEADER_WORDS + 2U * count;
    const uint32_t slots = (words + 7U) / 8U;
    // Each input lane supplies one SGE directly. Output lanes 6+2*i and 7+2*i
    // get its length and address via shuffle, avoiding a shared SGE array and its handoff.
    // In the 2-SGE PC16 microbenchmark (SDK 4d5c8520, request 028), array input took
    // 32.387 ns/WRITE versus 23.471 for a per-lane reference (amortized VF time).
    const uint32_t input_lane = lane >= 6U ? (lane - 6U) / 2U : 0U;
    const uint64_t addr = asc_shfl(sge.addr, input_lane, ASCCOMM_SIMT_WARP_SIZE);
    const uint32_t len = asc_shfl(sge.len, input_lane, ASCCOMM_SIMT_WARP_SIZE);
    uint32_t sq_depth;
    uint64_t sq_base_addr;
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        sq_depth = queue.queue_info()->sq_depth;
        sq_base_addr = queue.queue_info()->sq_base_addr;
    } else {
        sq_depth = wq_buff()->sq_depth;
        sq_base_addr = wq_buff()->sq_base_addr;
    }
    const uint32_t bb = (sq_pi + lane / 8U) & (sq_depth - 1U);
    // Reuse peer routing, EID and token words. Only the SGE count
    // and remote destination patch these peer-derived header words per request.
    const auto& resolved = detail::resolve_peer(peer);
    const uint64_t cached = detail::route_word<from_gm>(detail::peer_data(resolved), (lane - 1U) & 3U);
    uint64_t header = lane == 1U ? (cached & 0x000FFFFF00FFFFFFULL) | (uint64_t(count) << 24U) : cached;
    header = lane == 5U ? reinterpret_cast<uint64_t>(dst_addr) : header;
    // A signaled WRITE reports its last WQEBB so one CQE can reclaim the ready
    // prefix. The publisher accounts for that CQE and orders stores once per prefix.
    const uint32_t completed = config.cqe ? ((sq_pi + slots - 1U) & 0xffffU) : bb;
    header = lane == 0U ? flags | completed : header;
    const uint64_t payload = (lane & 1U) == 0U ? uint64_t(len) : addr;
    if (lane < slots * 8U) { // Publish initialized padding within the reserved WQEBBs.
        auto* sq = reinterpret_cast<__gm__ uint64_t*>(sq_base_addr);
        sq[uint64_t(bb) * 8U + lane % 8U] = lane < 6U ? header : (lane < words ? payload : 0ULL);
    }
    return 0;
}

template <bool from_gm>
template <typename coop_group>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::ring_doorbell(
    const coop_group& group, uint32_t end_sq_pi, uint32_t num_cqe) const
{
    asccomm_work_queue_impl local;
    const asccomm_work_queue_impl* queue = this;
    if constexpr (from_gm) {
        local = asccomm_work_queue_impl(this);
        queue = &local;
    }
    // A void doorbell must report an unpublishable DWQE even in release builds.
    if (group.size() < ASCCOMM_SIMT_DWQE_WORDS) {
        __asc_simt_vf::__trap();
        return;
    }
    auto* info = queue->queue_info();
    const uint32_t begin = info->sq_head;
    detail::padding_context pad{};
    if (begin == end_sq_pi) {
        if (num_cqe != 0U) {
            __asc_simt_vf::__trap();
        }
        return;
    }
    // Order each producer's SQ stores before publishing the caller's ready prefix.
    asc_threadfence();
    group.sync();
    const uint32_t rank = group.thread_rank();
    if (rank == 0U) {
        // A nonempty indexed prefix starts at the old PI. Its last BB may contain only SGEs.
        pad = detail::padding_from_sqe(detail::sq_header(info, begin));
        // Indexed writes leave the ready prefix and its CQE count to the caller.
        info->sq_head = end_sq_pi;
        info->expected_cq_head += num_cqe;
    }
    queue->commit_doorbell_padding(group, pad, end_sq_pi);
}

template <bool from_gm>
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::drain_until(
    const coop_group& group, uint32_t free_sqes, uint32_t free_cqes) const
{
    asccomm_work_queue_impl local;
    const asccomm_work_queue_impl* queue = this;
    if constexpr (from_gm) {
        local = asccomm_work_queue_impl(this);
        queue = &local;
    }
    const auto* info = queue->queue_info();
    // free_sqes counts payload WQEBBs. Keep the publication DWQE reservation separate.
    // Check before adding/subtracting so invalid requests cannot wrap unsigned arithmetic.
    const uint32_t reserved = free_sqes != 0U ? ASCCOMM_URMA_DWQE_BB_CNT : 0U;
    if (reserved > info->sq_depth || free_sqes > info->sq_depth - reserved || free_cqes > info->cq_depth)
        return -1;
    const uint32_t required_sq_slots = free_sqes + reserved;
    if (group.size() > static_cast<int>(ASCCOMM_SIMT_WARP_SIZE))
        return -1;
    group.sync();
    int32_t status = 0;
    if (group.thread_rank() == 0U) {
        // Unsigned cursor subtraction is wrap-safe while outstanding work is bounded by depth.
        while (static_cast<uint32_t>(info->sq_head - info->sq_tail) > info->sq_depth - required_sq_slots ||
               static_cast<uint32_t>(info->expected_cq_head - info->cq_tail) > info->cq_depth - free_cqes) {
            if (info->cq_tail == info->expected_cq_head || !queue->pull_cq_one<timeout_cycles>()) {
                status = -1;
                break;
            }
        }
    }
    // Status is broadcast from physical lane 0 of this warp. A single-thread
    // caller must therefore execute on that lane; thread_rank() == 0 alone is
    // insufficient because asccomm_coop_thread reports rank 0 on every lane.
    status = asc_shfl(status, 0, ASCCOMM_SIMT_WARP_SIZE);
    group.sync();
    return status;
}

template <bool from_gm>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::enforce_tail_ack() const
{
    if constexpr (!from_gm) {
        if (implicit_active && implicit_wqebbs != 0U) {
            wq_buff()->pending_tail_wqebbs = implicit_wqebbs;
            advance_implicit_sq();
            return 0;
        }
    }
    if (stage_addr != 0U && batch()->wqebb_count != 0U) {
        if constexpr (from_gm) {
            const asccomm_work_queue_impl queue(this);
            return queue.advance_batch();
        } else {
            return advance_batch();
        }
    }
    return 0;
}

namespace detail {
// The tail header stores the exclusive payload end. The device CQE entry_idx identifies
// the last completed BB (end - 1 modulo SQ depth), so poll_cq_entry advances past it.
// Count the forced tail ACK only if the last reserved WQE did not already request a CQE.
// Read its original header once, preserving the opcode, inline length and user flags.
__simt_callee__ __forceinline__ uint32_t finalize_tail(__gm__ uint64_t* header, uint32_t end, uint32_t explicit_cqes)
{
    const uint64_t original = *header;
    *header = tail_header(original, end);
    asc_threadfence();
    return explicit_cqes + ((original & (1ULL << 21U)) == 0U);
}
} // namespace detail

template <bool from_gm>
template <bool tail_finalized>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::advance_implicit_sq() const
{
    auto* info = this->queue_info();
    auto* sq_head = &info->sq_head;
    const uint32_t end = *sq_head;
    const uint32_t submitted_wqebbs = implicit_wqebbs;
    // SQ cursors wrap at 32 bits; unsigned distance remains valid across zero.
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        end - implicit_begin_head != submitted_wqebbs || submitted_wqebbs > ASCCOMM_SIMT_SLOT_WQEBBS,
        "invalid SIMT asccomm_work_queue advance range: begin=%u end=%u submitted_wqebbs=%u max_slot_wqebbs=%u\n",
        implicit_begin_head, end, submitted_wqebbs, ASCCOMM_SIMT_SLOT_WQEBBS);
    uint32_t num_cqe;
    if constexpr (tail_finalized) {
        // An immediate post already stored its final header and requests exactly one CQE.
        asc_threadfence();
        num_cqe = 1U;
    } else {
        auto* header = detail::sq_header(info, implicit_begin_head);
        num_cqe = detail::finalize_tail(header, end, 0U);
    }
    if constexpr (from_gm)
        info->expected_cq_head += num_cqe;
    else
        asc_atomic_add(&info->expected_cq_head, num_cqe);
    *reinterpret_cast<__gm__ uint64_t*>(info->sq_head_addr) = info->packed_head;
    implicit_active = false;
    implicit_wqebbs = 0U;
}

namespace detail {
__simt_callee__ __forceinline__ uint64_t padding_word(uint32_t next_head, bool second)
{
    return ASCCOMM_SIMT_PAD_HEADER | ((next_head + static_cast<uint32_t>(second)) & 0xFFFFU) |
           (second ? ASCCOMM_SIMT_PAD_PUBLISH_FLAGS : 0ULL);
}
} // namespace detail

template <bool from_gm>
template <typename coop_group>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::commit_doorbell_padding(
    const coop_group& group, const detail::padding_context& pad, uint64_t end_pi) const
{
    auto* info = queue_info();
    const uint32_t rank = group.thread_rank();
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        info == nullptr || info->sq_head_addr == 0U || info->sq_doorbell_addr == 0U || info->sq_depth == 0U,
        "invalid SIMT asccomm_work_queue publish state\n");
    // Only the first 16 lanes consume the leader's values. Shuffle before selecting a field.
    const uint64_t end = asc_shfl(end_pi, 0, ASCCOMM_SIMT_DWQE_WORDS);
    const uint64_t routing = asc_shfl(pad.routing, 0, ASCCOMM_SIMT_DWQE_WORDS) & 0x000FFFFF00FFFFFFULL;
    const uint64_t eid_lo = asc_shfl(pad.eid_lo, 0, ASCCOMM_SIMT_DWQE_WORDS);
    const uint64_t eid_hi = asc_shfl(pad.eid_hi, 0, ASCCOMM_SIMT_DWQE_WORDS);
    const uint64_t token = asc_shfl(pad.token_value, 0, ASCCOMM_SIMT_DWQE_WORDS);
    const uint32_t next_head = static_cast<uint32_t>(end) + ASCCOMM_URMA_DWQE_BB_CNT;
    uint64_t word = 0U;
    if (rank < ASCCOMM_SIMT_DWQE_WORDS && end != ASCCOMM_SIMT_INVALID_RESERVATION) {
        const uint32_t bb = rank / ASCCOMM_SIMT_WQEBB_LANES;
        const uint32_t lane = rank % ASCCOMM_SIMT_WQEBB_LANES;
        // Zero-SGE WRITE uses len=1. Clear both unused addresses and the local token.
        word = lane == 0U ? detail::padding_word(next_head, bb != 0U) : 0U;
        word = lane == 1U ? routing : word;
        word = lane == 2U ? eid_lo : word;
        word = lane == 3U ? eid_hi : word;
        word = lane == 4U ? token : word;
        word = lane == ASCCOMM_SIMT_SQE_HEADER_WORDS ? 1U : word;
        detail::sq_header(info, static_cast<uint32_t>(end) + bb)[lane] = word;
        asc_threadfence();
    }
    // Finish both SQ blocks, including a possible wrap, before publishing the PI.
    group.sync();
    if (rank == 0U && end != ASCCOMM_SIMT_INVALID_RESERVATION) {
        if constexpr (from_gm) {
            if (stage_addr != 0U)
                batch()->pending_tail_wqebbs = 0U;
        } else {
            info->pending_tail_wqebbs = 0U;
        }
        info->sq_head = next_head;
        *reinterpret_cast<__gm__ uint64_t*>(info->sq_head_addr) = info->packed_head;
        asc_threadfence();
    }
    group.sync();
    if (rank < ASCCOMM_SIMT_DWQE_WORDS && end != ASCCOMM_SIMT_INVALID_RESERVATION) {
        auto* dwqe = reinterpret_cast<__gm__ uint64_t*>(info->sq_doorbell_addr - ASCCOMM_URMA_DWQE_DB_OFFSET);
        // Reuse the SQ word for the aligned 128-byte DWQE without loading it from GM.
        asc_stcg(&dwqe[rank], word);
        asc_threadfence();
    }
    group.sync();
}

template <bool from_gm>
template <typename coop_group>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::ring_doorbell(
    const coop_group& group) const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        queue.publish(group);
    } else {
        publish(group);
    }
}

template <bool from_gm>
template <typename coop_group>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::publish(
    const coop_group& group) const
{
    // Reject a short group before advance_batch mutates the pending batch.
    if (group.size() < ASCCOMM_SIMT_DWQE_WORDS) {
        __asc_simt_vf::__trap();
        return;
    }
    asc_threadfence();
    group.sync();
    detail::padding_context pad{};
    uint64_t end = ASCCOMM_SIMT_INVALID_RESERVATION;
    bool failed = false;
    if (group.thread_rank() == 0U) {
        auto* info = queue_info();
        const uint32_t head = info->sq_head;
        if (stage_addr != 0U && batch()->wqebb_count != 0U) {
            // A failed reservation may have no SQE. Never read that slot.
            if (batch()->failed == 0U) {
                pad = detail::padding_from_sqe(detail::sq_header(info, head));
            }
            failed = advance_batch() != 0;
            if (!failed) {
                end = info->sq_head;
            }
        } else {
            if constexpr (from_gm) {
                // A GM binding is recreated per call. Only its UB batch survives enforce_tail_ack().
                info->pending_tail_wqebbs = stage_addr != 0U ? batch()->pending_tail_wqebbs : 0U;
            }
            if (info->pending_tail_wqebbs != 0U) {
                // enforce_tail_ack() finalized this batch, but neither publisher has rung yet.
                pad = detail::padding_from_sqe(detail::sq_header(info, head - info->pending_tail_wqebbs));
                end = head;
            }
        }
    }
    // An empty batch keeps the invalid end sentinel and issues neither SQ nor MMIO stores.
    commit_doorbell_padding(group, pad, end);
    if (failed) {
        __asc_simt_vf::__trap();
    }
}

template <bool from_gm>
template <uint64_t timeout_cycles>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::drain() const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.drain_queue<timeout_cycles>();
    } else {
        return drain_queue<timeout_cycles>();
    }
}

template <bool from_gm>
template <uint64_t timeout_cycles>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::drain_queue() const
{
    auto* info = this->queue_info();
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        info == nullptr || info->cq_tail_addr == 0U || info->cq_base_addr == 0U || info->cq_depth == 0U ||
            info->num_cqe_bytes == 0U || info->sq_tail_addr == 0U || info->cq_doorbell_addr == 0U,
        "invalid SIMT asccomm_work_queue CQ state\n");
    const uint32_t expected = info->expected_cq_head;
    uint32_t current = info->cq_tail;
    uint32_t released = info->sq_tail;
    while (current != expected) {
        if (poll_cq_entry<timeout_cycles>(current, released) != poll_cq_success)
            return -1;
        ++current;
    }
    info->cq_tail = current;
    info->sq_tail = released;
    *reinterpret_cast<__gm__ uint32_t*>(info->cq_tail_addr) = current;
    *reinterpret_cast<__gm__ uint32_t*>(info->cq_doorbell_addr) = current & 0xFFFFFFU;
    *reinterpret_cast<__gm__ uint32_t*>(info->sq_tail_addr) = released;
    return 0;
}

template <bool from_gm>
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::drain(const coop_group& group) const
{
    if constexpr (from_gm) {
        const asccomm_work_queue_impl queue(this);
        return queue.drain_queue<timeout_cycles>(group);
    } else {
        return drain_queue<timeout_cycles>(group);
    }
}

template <bool from_gm>
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::drain_queue(const coop_group& group) const
{
    group.sync();
    int32_t result = 0;
    if (group.thread_rank() == 0U)
        result = drain_queue<timeout_cycles>();
    // Preserve the lane-0 result broadcast. With asccomm_coop_thread, only
    // physical lane 0 may call this API; another lane would read a result from
    // a nonparticipating source even though its group-local rank is also 0.
    result = asc_shfl(result, 0, ASCCOMM_SIMT_WARP_SIZE);
    group.sync();
    return result;
}

template <bool from_gm>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::attach(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, uint64_t channel_addr)
{
    info_addr = reinterpret_cast<uint64_t>(wq_buff);
    stage_addr = reinterpret_cast<uint64_t>(wqe_buff);
    channel = channel_addr;
}

template <bool from_gm>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::init(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx)
{
    const uint64_t channels_addr = reinterpret_cast<uint64_t>(channels);
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        channels_addr == 0U || wq_buff == nullptr, "invalid SIMT asccomm_work_queue initialization\n");
    const uint64_t channel_addr = *reinterpret_cast<__gm__ uint64_t*>(channels_addr + channel_idx * sizeof(uint64_t));
    attach(wq_buff, wqe_buff, channel_addr);
    if (wqe_buff != nullptr) {
        auto* batch = reinterpret_cast<__ubuf__ batch_state*>(wqe_buff);
        batch->wqebb_count = 0U;
        batch->last_offset = 0U;
        batch->cqe_count = 0U;
        batch->failed = 0U;
    }
    detail::load_jetty_queue(wq_buff, channel_addr);
}

template <bool from_gm>
__simt_callee__ __forceinline__ __ubuf__ typename asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::batch_state*
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::batch() const
{
    return reinterpret_cast<__ubuf__ batch_state*>(stage_addr);
}

// A 32-bit SQ position may legitimately equal UINT32_MAX after wraparound.
// Return its zero-extended value on success and UINT64_MAX on failure; keep SQ state 32-bit.
template <bool from_gm>
template <uint64_t timeout_cycles>
__simt_callee__ __forceinline__ uint64_t
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::reserve_implicit_sq(const uint32_t reserve_wqebbs) const
{
    // Batch reservations leave sq_head at their base. An implicit reservation
    // would reuse that base and overwrite accepted WQEs. Reject without changing
    // either cursor; the caller must finalize/publish the deferred batch first.
    if (stage_addr != 0U && batch()->wqebb_count != 0U)
        return ASCCOMM_SIMT_INVALID_RESERVATION;
    auto* info = this->queue_info();
    auto* sq_head = &info->sq_head;
    const uint32_t depth = info->sq_depth;
    const uint32_t old_head = *sq_head;
    // Leave room for the two-BB publication DWQE.
    const uint32_t required_free_wqebbs = reserve_wqebbs + ASCCOMM_URMA_DWQE_BB_CNT;
    // Unsigned uint32_t subtraction is wrap-safe: head=2, tail=0xFFFFFFFE gives 4.
    // This is correct while tail never overtakes head logically and outstanding
    // WQEBBs stay within SQ depth (< 2^32), even when wrapped head < tail numerically.
    // Do not widen either operand before subtraction; uint64_t is only for the
    // reservation result/failure sentinel, not for computing this cursor distance.
    uint32_t consumed = old_head - info->sq_tail;
    while ((consumed > depth || required_free_wqebbs > depth - consumed) && pull_cq_one<timeout_cycles>()) {
        consumed = old_head - info->sq_tail;
    }
    uint64_t head = ASCCOMM_SIMT_INVALID_RESERVATION;
    if (consumed <= depth && required_free_wqebbs <= depth - consumed) {
        head = old_head;
        *sq_head = old_head + reserve_wqebbs;
        implicit_begin_head = old_head;
        implicit_wqebbs = reserve_wqebbs;
        implicit_active = true;
    }
    return head;
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint64_t
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::reserve_batch_sq(const uint32_t reserve_wqebbs) const
{
    // Finish an implicit reservation before starting a deferred batch.
    if (stage_addr == 0U || implicit_active)
        return ASCCOMM_SIMT_INVALID_RESERVATION;
    auto* info = this->queue_info();
    auto* batch = this->batch();
    // Keep packed_head at the published base while producers claim batch offsets.
    const uint32_t offset = asc_atomic_add(&batch->wqebb_count, reserve_wqebbs);
    const uint32_t base = info->sq_head;
    const uint32_t consumed = base - info->sq_tail;
    const uint32_t required_free_wqebbs = reserve_wqebbs + ASCCOMM_URMA_DWQE_BB_CNT;
    if (consumed <= info->sq_depth && offset <= info->sq_depth - consumed &&
        required_free_wqebbs <= info->sq_depth - consumed - offset) {
        asc_atomic_max(&batch->last_offset, offset);
        return static_cast<uint64_t>(static_cast<uint32_t>(base + offset));
    }
    asc_atomic_exch(&batch->failed, 1U);
    return ASCCOMM_SIMT_INVALID_RESERVATION;
}

template <bool from_gm>
template <
    uint64_t timeout_cycles, uint32_t sge_num, asccomm_post_opcode opcode, bool do_commit, uint32_t inline_bytes,
    auto const& config, typename coop_group, typename post_args>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::post_send(
    const coop_group& group, const peer_info& peer, const post_args& args) const
{
    static_assert(!detail::auto_poll_cq(config, 0) || do_commit, "auto_poll_cq requires do_commit=true");
    static_assert(opcode != asccomm_post_opcode::WRITE_VALUE || sge_num == 0U, "inline writes do not carry SGEs");
    static_assert(
        opcode != asccomm_post_opcode::WRITE_WITH_NOTIFY || sge_num == 1U,
        "WRITE_WITH_NOTIFY currently supports one SGE");
    static_assert(sge_num <= ASCCOMM_SIMT_MAX_SGES, "invalid SGE count");
    static_assert(
        post_send_payload_wqebbs<sge_num, opcode, inline_bytes>() <= ASCCOMM_SIMT_SLOT_WQEBBS,
        "post-send payload exceeds the SQ slot");
    static_assert(
        opcode != asccomm_post_opcode::WRITE_VALUE || inline_bytes != 0U,
        "inline WRITE requires a compile-time value size");
    const uint32_t rank = static_cast<uint32_t>(group.thread_rank());
    const uint32_t lane_rank = rank % ASCCOMM_SIMT_WARP_SIZE;
    if constexpr (do_commit) {
        // size() counts members of the supplied group: one for a thread, 32 for a warp,
        // or blockDim.x * blockDim.y * blockDim.z for a block. All members must participate.
        // The DWQE store needs 16 lanes. Immediate reservation also requires a single warp:
        // each warp leader would otherwise update the same SQ head with a non-atomic load/store.
        if (group.size() < ASCCOMM_SIMT_DWQE_WORDS || group.size() > static_cast<int>(ASCCOMM_SIMT_WARP_SIZE)) {
            group.sync();
            return -1;
        }
    }
    const auto& resolved = detail::resolve_peer(peer);
    constexpr bool warp_write = asccomm_coop_traits<coop_group>::warp_capable && opcode == asccomm_post_opcode::WRITE;
    constexpr bool warp_fetch = asccomm_coop_traits<coop_group>::warp_capable &&
                                (opcode == asccomm_post_opcode::READ || opcode == asccomm_post_opcode::FAA);
    // Deferred warp WRITEs, READs and FAAs reserve disjoint SQ ranges. The caller joins
    // all producers once before finalization/publication.
    constexpr bool sync_post = do_commit || !(warp_write || warp_fetch);
    if constexpr (sync_post) {
        if (group.size() != 1)
            group.sync();
    }

    uint32_t reserve_wqebbs = post_send_payload_wqebbs<sge_num, opcode, inline_bytes>();
    uint32_t actual_sge_num = sge_num;
    uint32_t valid_sge_mask = 0U;
    // Only warp WRITE rejects an empty descriptor set. Scalar WRITE may reserve
    // a zero-SGE request as the batch tail, including when the queue is GM-backed.
    constexpr bool single_sge = warp_write && from_gm && sge_num == 1U;
    if constexpr (warp_write && !single_sge) {
        // Ballot filters holes before reservation so the SQ header and payload use the same SGE count.
        valid_sge_mask = asc_ballot(lane_rank < sge_num && is_valid_sge(args.sges[0]));
        actual_sge_num = static_cast<uint32_t>(__popc(valid_sge_mask));
    } else if constexpr (opcode == asccomm_post_opcode::WRITE && !single_sge) {
        actual_sge_num = count_scalar_sges<sge_num>(args.sges);
    }
    if constexpr (opcode == asccomm_post_opcode::WRITE) {
        // A fixed four-block reservation padded each two-block DeepEP WRITE with two NOPs.
        // That layout cost about 60% of bandwidth in the historical DeepEP workload.
        reserve_wqebbs = (ASCCOMM_SIMT_SQE_HEADER_WORDS + actual_sge_num * 2U + ASCCOMM_SIMT_WQEBB_LANES - 1U) /
                         ASCCOMM_SIMT_WQEBB_LANES;
    }

    // Only deferred posts need separate accounting for intermediate CQEs.
    constexpr bool request_cqe = !do_commit && config.cqe;
    constexpr uint64_t flags = detail::wqe_flags<config, opcode == asccomm_post_opcode::WRITE_VALUE, request_cqe>();

    // Reserve once per scalar thread or warp. Only immediate posts may reclaim CQ entries.
    uint64_t head = ASCCOMM_SIMT_INVALID_RESERVATION;
    bool descriptor_valid = true;
    if constexpr (single_sge)
        descriptor_valid = is_valid_sge(args.sges[0]);
    if (lane_rank == 0U && (!warp_write || actual_sge_num != 0U) && descriptor_valid) {
        if constexpr (do_commit) {
            head = reserve_implicit_sq<timeout_cycles>(reserve_wqebbs);
        } else {
            head = reserve_batch_sq(reserve_wqebbs);
        }
        if constexpr (request_cqe) {
            if (head != ASCCOMM_SIMT_INVALID_RESERVATION) {
                asc_atomic_add(&batch()->cqe_count, 1U);
            }
        }
    }
    // Broadcast the failure discriminator together with the position before narrowing.
    // The 64-bit shuffle may cost more than the old 32-bit shuffle; no measured latency
    // delta is claimed here. This cost prevents a reserved WQE from being skipped at wraparound.
    if (group.size() > 1)
        head = asc_shfl(head, 0, ASCCOMM_SIMT_WARP_SIZE);
    if (head != ASCCOMM_SIMT_INVALID_RESERVATION) {
        if constexpr (
            from_gm && !do_commit && asccomm_coop_traits<coop_group>::is_warp &&
            (single_sge || opcode == asccomm_post_opcode::FAA || opcode == asccomm_post_opcode::WRITE_WITH_NOTIFY)) {
            // The warp reserves once and broadcasts head as before. Reuse the fixed-layout
            // scalar encoder on lane 0, leaving publication and group synchronization unchanged.
            if (lane_rank == 0U) {
                fill_sq_warp_lane<sge_num, opcode, inline_bytes, flags, do_commit>(
                    asccomm_coop_thread{}, resolved, args, static_cast<uint32_t>(head), reserve_wqebbs, actual_sge_num,
                    valid_sge_mask);
            }
        } else {
            fill_sq_warp_lane<sge_num, opcode, inline_bytes, flags, do_commit>(
                group, resolved, args, static_cast<uint32_t>(head), reserve_wqebbs, actual_sge_num, valid_sge_mask);
        }
        if constexpr (sync_post) {
            asc_threadfence();
        }
    }
    if constexpr (sync_post) {
        group.sync();
    }
    if (head == ASCCOMM_SIMT_INVALID_RESERVATION) {
        // A failed reservation must be reported even when other warps in the group succeed.
        return -1;
    }
    if constexpr (do_commit) {
        // The warp has finished the SQ stores. Reuse its peer without reading the WQE back from GM.
        detail::padding_context pad{};
        if (rank == 0U) {
            const auto* entity = detail::peer_data(resolved);
            pad = {
                entity->tp_id_num_sges_remote_token_id, entity->remote_eid[0], entity->remote_eid[1],
                entity->remote_token_value_udf};
            advance_implicit_sq<true>();
        }
        const uint32_t end = static_cast<uint32_t>(head) + reserve_wqebbs;
        commit_doorbell_padding(group, pad, end);
        if constexpr (detail::auto_poll_cq(config, 0)) {
            return drain_queue<timeout_cycles>(group);
        }
    }
    return 0;
}

template <bool from_gm>
__simt_callee__ __forceinline__ int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::advance_batch() const
{
    auto* info = this->queue_info();
    auto* batch = this->batch();
    const uint32_t count = batch->wqebb_count;
    if (batch->failed != 0U) {
        batch->wqebb_count = 0U;
        batch->last_offset = 0U;
        batch->cqe_count = 0U;
        batch->failed = 0U;
        return -1;
    }
    const uint32_t begin = info->sq_head;
    const uint32_t end = begin + count;
    const uint32_t last = begin + batch->last_offset;
    auto* header = detail::sq_header(info, last);
    const uint32_t num_cqe = detail::finalize_tail(header, end, batch->cqe_count);
    const uint32_t expected = info->expected_cq_head + num_cqe;
    const uint64_t packed = static_cast<uint64_t>(end) | (static_cast<uint64_t>(expected) << 32U);
    info->packed_head = packed;
    *reinterpret_cast<__gm__ uint64_t*>(info->sq_head_addr) = packed;
    batch->wqebb_count = 0U;
    batch->last_offset = 0U;
    if constexpr (from_gm)
        batch->pending_tail_wqebbs = end - last;
    else
        info->pending_tail_wqebbs = end - last;
    batch->cqe_count = 0U;
    batch->failed = 0U;
    return 0;
}

// Poll one CQE and advance the local SQ completion tail. The caller owns CQ tail and
// doorbell updates so this helper can serve both drain and the incremental reservation path.
template <bool from_gm>
template <uint64_t timeout_cycles>
__simt_callee__ __forceinline__ int32_t
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::poll_cq_entry(const uint32_t current, uint32_t& released) const
{
    auto* info = this->queue_info();
    auto* cqe = reinterpret_cast<__gm__ uint32_t*>(
        info->cq_base_addr + static_cast<uint64_t>(info->num_cqe_bytes) * (current & (info->cq_depth - 1U)));
    const uint32_t phase = (current / info->cq_depth) & 1U;
    uint32_t header = *cqe;
    uint64_t retry = 0;
    while (((header >> 2U) & 1U) == phase && retry < timeout_cycles) {
        asc_threadfence();
        asc_dcci_single(cqe);
        header = *cqe;
        ++retry;
    }
    // A zero polling budget still consumes an already-ready CQE. Readiness,
    // rather than the retry count, also handles completion on the final retry.
    if (((header >> 2U) & 1U) == phase)
        return poll_cq_unavailable;
    if (((header >> 16U) & 0xFFU) != 0U || ((header >> 24U) & 0xFFU) != 0U)
        return -1;
    const uint32_t completed = cqe[1] & (info->sq_depth - 1U);
    released += (completed + info->sq_depth - (released & (info->sq_depth - 1U))) & (info->sq_depth - 1U);
    ++released;
    return poll_cq_success;
}

// Reap one completed CQE, matching the SIMD PullCq behavior. This is used only by
// the single-producer path, where no other producer can race the CQ tail update.
template <bool from_gm>
template <uint64_t timeout_cycles>
__simt_callee__ __forceinline__ bool asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::pull_cq_one() const
{
    auto* info = this->queue_info();
    const uint32_t expected = info->expected_cq_head;
    uint32_t current = info->cq_tail;
    if (current == expected)
        return false;
    uint32_t released = info->sq_tail;
    if (poll_cq_entry<timeout_cycles>(current, released) != poll_cq_success) {
        return false;
    }
    ++current;
    info->cq_tail = current;
    info->sq_tail = released;
    *reinterpret_cast<__gm__ uint32_t*>(info->cq_tail_addr) = current;
    *reinterpret_cast<__gm__ uint32_t*>(info->cq_doorbell_addr) = current & 0xFFFFFFU;
    *reinterpret_cast<__gm__ uint32_t*>(info->sq_tail_addr) = released;
    return true;
}

template <bool from_gm>
__simt_callee__ __forceinline__ bool asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::is_valid_sge(
    const asccomm_sge& sge)
{
    return sge.addr != 0U && sge.len > 0;
}

template <bool from_gm>
template <uint32_t sge_num>
__simt_callee__ __forceinline__ uint32_t
asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::count_scalar_sges(const asccomm_sge* sges)
{
    uint32_t count = 0U;
#pragma unroll
    for (uint32_t i = 0U; i < sge_num; ++i) {
        count += static_cast<uint32_t>(is_valid_sge(sges[i]));
    }
    return count;
}

template <bool from_gm>
template <
    uint32_t sge_num, asccomm_post_opcode opcode, uint32_t inline_bytes, uint64_t flags, bool do_commit,
    typename coop_group, typename post_args>
__simt_callee__ __forceinline__ void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::fill_sq_warp_lane(
    const coop_group& group, const resolved_peer& peer, const post_args& args, const uint32_t head,
    const uint32_t runtime_wqebb_count, const uint32_t active_sges, const uint32_t valid_sge_mask) const
{
    constexpr uint32_t payload_words = post_send_payload_words<sge_num, opcode, inline_bytes>();
    constexpr bool warp_lane = asccomm_coop_traits<coop_group>::warp_capable;
    const uint32_t lane = warp_lane ? static_cast<uint32_t>(group.thread_rank()) % ASCCOMM_SIMT_WARP_SIZE : 0U;
    auto* info = this->queue_info();
    const uint32_t depth = info->sq_depth;
    auto* sq = reinterpret_cast<__gm__ uint64_t*>(info->sq_base_addr);
    // A scalar GM WRITE always emits one block. Keep its word positions constant
    // and select zero payload fields for an empty tail without changing the header count.
    constexpr bool scalar_single = from_gm && !warp_lane && opcode == asccomm_post_opcode::WRITE && sge_num == 1U;
    const uint32_t active_payload_words =
        scalar_single ? payload_words : ASCCOMM_SIMT_SQE_HEADER_WORDS + active_sges * 2U;
    constexpr bool single_sge = from_gm && sge_num == 1U;
    const uint32_t source_lane = single_sge ? 0U : lane / 2U;
    asccomm_sge lane_sge{};
    uint32_t warp_word = lane;
    if constexpr (warp_lane && opcode == asccomm_post_opcode::WRITE) {
        static_assert(payload_words <= ASCCOMM_SIMT_WARP_SIZE, "warp WRITE requires one lane per word");
        lane_sge = args.sges[0];
    }
    if constexpr (warp_lane && opcode == asccomm_post_opcode::WRITE && !single_sge) {
        const uint32_t source_bit = 1U << source_lane;
        const uint32_t index = static_cast<uint32_t>(__popc(valid_sge_mask & (source_bit - 1U)));
        // source_lane selects the original descriptor for the shuffle. index counts preceding valid
        // descriptors and selects its packed position: with lanes 0 and 3 valid, lane 3 supplies SGE 1.
        // Pairs without a descriptor fill the header first, then the padding after the packed SGEs.
        const uint32_t unused = lane - index * 2U;
        warp_word = (valid_sge_mask & source_bit) != 0U ?
                        ASCCOMM_SIMT_SQE_HEADER_WORDS + index * 2U + (lane & 1U) :
                        (unused < ASCCOMM_SIMT_SQE_HEADER_WORDS ? unused : unused + active_sges * 2U);
    }

    // Fold the fixed notification layout at compile time for lane-local GM metadata.
    if constexpr (from_gm && !warp_lane && opcode == asccomm_post_opcode::WRITE_WITH_NOTIFY) {
        constexpr uint32_t blocks = post_send_payload_wqebbs<sge_num, opcode, inline_bytes>();
#pragma unroll
        for (uint32_t word = 0U; word < blocks * ASCCOMM_SIMT_WQEBB_LANES; ++word) {
            const uint32_t idx = (head + word / ASCCOMM_SIMT_WQEBB_LANES) & (depth - 1U);
            const uint64_t value = build_notify_word(peer, args, word, idx);
            sq[static_cast<uint64_t>(idx) * ASCCOMM_SIMT_WQEBB_LANES + word % ASCCOMM_SIMT_WQEBB_LANES] =
                detail::apply_header_flags<flags, do_commit>(value, word, head, blocks);
        }
        return;
    }
    const uint32_t total_words = runtime_wqebb_count * ASCCOMM_SIMT_WQEBB_LANES;
    if constexpr (!warp_lane && opcode == asccomm_post_opcode::FAA) {
        // Keep scalar FAA fully unrolled even with explicit CQEs. The second BB may wrap to slot zero.
        constexpr uint32_t lanes = ASCCOMM_SIMT_WQEBB_LANES;
        static_assert(payload_words == 2U * lanes && ASCCOMM_SIMT_SQE_HEADER_WORDS + 2U == lanes);
        const uint32_t idx = head & (depth - 1U);
        auto* first = sq + static_cast<uint64_t>(idx) * lanes;
        auto* second = sq + static_cast<uint64_t>((head + 1U) & (depth - 1U)) * lanes;
#pragma unroll
        for (uint32_t word = 0U; word < lanes; ++word) {
            const auto value =
                detail::fetch_word<from_gm, asccomm_urma_op_code::FAA>(detail::peer_data(peer), args, word, idx);
            first[word] = detail::apply_header_flags<flags, do_commit>(value, word, head, runtime_wqebb_count);
        }
#pragma unroll
        for (uint32_t word = 0U; word < lanes; ++word)
            second[word] = word == 0U ? args.operand : 0U;
        return;
    }
    const uint32_t round_count = warp_lane ? 1U : total_words;
    for (uint32_t round = 0U; round < round_count; ++round) {
        const uint32_t word = warp_lane ? warp_word : round;
        const bool active = word < total_words;
        // Historical direct-index experiment: 12-SGE WRITE P50 741 -> 723-725 ns,
        // but 1-SGE 578 -> 599-603 ns. PR #696 reports the separate base/head comparison
        // for ordinary deferred WRITE at 32 AIVs and 16 warps per AIV.
        // Inactive lanes calculate an index but never issue the store.
        const uint32_t logical_word = word;
        const uint32_t bb_head = head + logical_word / ASCCOMM_SIMT_WQEBB_LANES;
        const uint32_t sq_idx = bb_head & (depth - 1U);
        uint64_t value = 0U;
        if constexpr (opcode == asccomm_post_opcode::WRITE) {
            static_assert(sge_num > 0U, "WRITE requires at least one SGE");
            const uint32_t sge = logical_word >= ASCCOMM_SIMT_SQE_HEADER_WORDS && logical_word < active_payload_words ?
                                     (logical_word - ASCCOMM_SIMT_SQE_HEADER_WORDS) / 2U :
                                     0U;
            uint64_t sge_addr = 0U;
            uint32_t sge_len = 0U;
            if constexpr (warp_lane) {
                // Every lane executes the shuffle, including header and padding
                // lanes, so the warp follows one uniform data path.
                sge_addr = asc_shfl(lane_sge.addr, static_cast<int>(source_lane), ASCCOMM_SIMT_WARP_SIZE);
                sge_len = asc_shfl(lane_sge.len, static_cast<int>(source_lane), ASCCOMM_SIMT_WARP_SIZE);
            } else if (logical_word >= ASCCOMM_SIMT_SQE_HEADER_WORDS && logical_word < active_payload_words) {
                sge_addr = args.sges[sge].addr;
                sge_len = args.sges[sge].len;
                if constexpr (scalar_single) {
                    sge_len = active_sges ? sge_len : 0U;
                    sge_addr = active_sges ? sge_addr : 0U;
                }
            }
            if constexpr (warp_lane) {
                if (logical_word < ASCCOMM_SIMT_SQE_HEADER_WORDS) {
                    // Header lanes 1 to 4 use cached peer words. Lanes 0 and 5 replace the loaded word.
                    const uint64_t cached =
                        detail::route_word<from_gm>(detail::peer_data(peer), (logical_word - 1U) & 3U);
                    const uint64_t routing =
                        (cached & 0x000FFFFF00FFFFFFULL) | (static_cast<uint64_t>(active_sges) << 24U);
                    // Warp lanes share an instruction stream. Conditional moves select per-lane header fields
                    // instead of per-lane control flow. Historical 12-SGE WRITE P50: 893 -> 723-725 ns;
                    // this is a prior benchmark, not a measurement of this revision.
                    value = logical_word == 1U ? routing : cached;
                    value = logical_word == 5U ? reinterpret_cast<uint64_t>(args.dst_addr) : value;
                    value = logical_word == 0U ? ASCCOMM_SIMT_WRITE_HEADER | sq_idx : value;
                } else if (logical_word < active_payload_words) {
                    value = (logical_word & 1U) == 0U ? static_cast<uint64_t>(sge_len) : sge_addr;
                }
            } else {
                // The explicit scalar block emits the same device instructions as the chained form.
                if (logical_word == 0U) {
                    value = ASCCOMM_SIMT_WRITE_HEADER | sq_idx;
                } else if (logical_word < ASCCOMM_SIMT_SQE_HEADER_WORDS) {
                    value =
                        detail::peer_word<from_gm>(detail::peer_data(peer), logical_word, active_sges, args.dst_addr);
                } else if (logical_word < active_payload_words) {
                    value = (logical_word & 1U) == 0U ? static_cast<uint64_t>(sge_len) : sge_addr;
                }
            }
        } else if constexpr (opcode == asccomm_post_opcode::WRITE_VALUE) {
            value = build_value_word<payload_words, inline_bytes>(peer, args, logical_word, sq_idx);
        } else if constexpr (opcode == asccomm_post_opcode::READ) {
            value = detail::fetch_word<from_gm, asccomm_urma_op_code::READ, warp_lane>(
                detail::peer_data(peer), args, logical_word, sq_idx);
        } else if constexpr (opcode == asccomm_post_opcode::FAA) {
            constexpr uint32_t operand_word = ASCCOMM_SIMT_SQE_HEADER_WORDS + 2U;
            value = logical_word == operand_word ? args.operand :
                                                   detail::fetch_word<from_gm, asccomm_urma_op_code::FAA>(
                                                       detail::peer_data(peer), args, logical_word, sq_idx);
        } else {
            value = build_notify_word(peer, args, logical_word, sq_idx);
        }
        value = detail::apply_header_flags<flags, do_commit>(value, logical_word, head, runtime_wqebb_count);
        if (active) {
            // Historical 12-SGE ring_doorbell P50: ordinary GM stores changed 1085 to 833-837 ns.
            // This is a prior end-of-batch measurement, not a per-store or current-revision timing.
            auto* word_addr =
                sq + static_cast<uint64_t>(sq_idx) * ASCCOMM_SIMT_WQEBB_LANES + logical_word % ASCCOMM_SIMT_WQEBB_LANES;
            *word_addr = value;
        }
    }
}

template <bool from_gm>
template <uint32_t payload_words, uint32_t inline_bytes>
__simt_callee__ __forceinline__ uint64_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::build_value_word(
    const resolved_peer& peer, const detail::inline_post_send_args& args, const uint32_t word, const uint32_t sq_idx)
{
    if (word == 0U) {
        return ASCCOMM_SIMT_WRITE_HEADER | sq_idx | (1ULL << 22U) |
               (static_cast<uint64_t>(inline_bytes & 0x3FFU) << 54U);
    }
    if (word < ASCCOMM_SIMT_SQE_HEADER_WORDS)
        return detail::peer_word<from_gm>(detail::peer_data(peer), word, 0U, args.dst_addr);
    if (word < payload_words) {
        const uint32_t offset = (word - ASCCOMM_SIMT_SQE_HEADER_WORDS) * sizeof(uint64_t);
        uint64_t result = 0U;
        for (uint32_t byte = 0U; byte < sizeof(uint64_t) && offset + byte < inline_bytes; ++byte) {
            result |= static_cast<uint64_t>(args.value[offset + byte]) << (byte * 8U);
        }
        return result;
    }
    return 0U;
}

template <bool from_gm>
__simt_callee__ __forceinline__ uint64_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP, from_gm>::build_notify_word(
    const resolved_peer& peer, const detail::post_send_args<true>& args, const uint32_t word, const uint32_t sq_idx)
{
    if (word == 0U) {
        // WRITE_WITH_NOTIFY is opcode 0x05; 0x0c denotes a different operation
        // and does not implement this payload-plus-notification layout.
        return (ASCCOMM_SIMT_WRITE_HEADER & ~(0xFFULL << 40U)) |
               (static_cast<uint64_t>(asccomm_urma_op_code::WRITE_WITH_NOTIFY) << 40U) | sq_idx;
    }
    if (word < ASCCOMM_SIMT_SQE_HEADER_WORDS)
        return detail::peer_word<from_gm>(detail::peer_data(peer), word, 1U, args.dst_addr);
    if (word == ASCCOMM_SIMT_SQE_HEADER_WORDS) {
        return static_cast<uint64_t>((detail::peer_data(peer)->tp_id_num_sges_remote_token_id >> 32U) & 0xFFFFFU) |
               ((detail::peer_data(peer)->remote_token_value_udf & 0xFFFFFFFFULL) << 32U);
    }
    if (word == ASCCOMM_SIMT_SQE_HEADER_WORDS + 1U)
        return reinterpret_cast<uint64_t>(args.notify_addr);
    if (word == ASCCOMM_SIMT_SQE_HEADER_WORDS + 2U)
        return args.notify_value;
    if (word == ASCCOMM_SIMT_SQE_HEADER_WORDS + 4U)
        return static_cast<uint32_t>(args.sges[0].len);
    if (word == ASCCOMM_SIMT_SQE_HEADER_WORDS + 5U)
        return args.sges[0].addr;
    return 0U;
}

} // namespace asc::simt

#endif
