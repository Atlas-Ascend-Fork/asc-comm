/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_AIV_URMA_WORK_QUEUE_H
#define IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_AIV_URMA_WORK_QUEUE_H

// Requires CANN 9.2.0 or later (excluding 9.2.0 beta releases):
// c_api/utils/sys_var.h and ReadGmBypassDCache/WriteGmBypassDCache are SDK dependencies.
#include <c_api/sync/sync.h>
#if __has_include(<c_api/utils/sys_var.h>)
#include <c_api/utils/sys_var.h>
#else
#include <c_api/sys_var/sys_var.h>
#endif
#include <c_api/vector_datamove/vector_datamove.h>

#include "../../../asccomm/common/asccomm_inner_def.h"
#include "../../../asccomm/common/asccomm_log.h"
#include "../../../asccomm/common/asccomm_utils.h"

namespace asc {

// asccomm_urma_jfc_cqe_ctx first-word field positions, read as a raw uint32_t header by poll_cq.
static constexpr uint32_t ASCCOMM_JETTY_CQE_OWNER_BIT = 2U;
static constexpr uint32_t ASCCOMM_JETTY_CQE_SUBSTATUS_BIT = 16U;
static constexpr uint32_t ASCCOMM_JETTY_CQE_STATUS_BIT = 24U;
static constexpr uint32_t ASCCOMM_JETTY_CQE_FIELD_MASK = 0xFFU;
// The CQ doorbell only takes the low 24 bits of the CQ tail.
static constexpr uint32_t ASCCOMM_JETTY_CQ_DOORBELL_MASK = 0xFFFFFFU;

template <typename config_type>
__aicore__ inline uint32_t asccomm_jetty_pack_sqe_flag(const config_type& config)
{
    return (config.odr & 0x7U) | ((config.fence & 0x1U) << 3U) | ((config.se & 0x1U) << 4U) |
           ((config.cqe & 0x1U) << 5U) | ((asccomm_config_inline_en(config) & 0x1U) << 6U);
}

__aicore__ inline asccomm_peer<COMM_PROTOCOL_UB_CTP>::asccomm_peer(
    __ubuf__ asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>* entity, GM_ADDR channels, uint32_t channel_idx)
    : entity(entity)
{
    ASCCOMM_DEBUG_TRAP_IF(entity == nullptr || channels == nullptr, "entity or channels is nullptr\n");
    auto* table = reinterpret_cast<__gm__ uint64_t*>(channels);
    uint64_t jetty_value = ReadGmBypassDCache(table + channel_idx);
    ASCCOMM_DEBUG_TRAP_IF(jetty_value == 0U, "channels[%u] is 0\n", channel_idx);
    auto* jetty = reinterpret_cast<__gm__ ChannelEntity*>(jetty_value);
    ASCCOMM_DEBUG_TRAP_IF(
        jetty->remoteBufferNum == 0U || jetty->remoteBufferAddr == nullptr || jetty->sqContextAddr == nullptr,
        "jetty info is nullptr\n");
    // The last registered buffer carries the shared remote token metadata.
    auto* remote_buffer = jetty->remoteBufferAddr + (jetty->remoteBufferNum - 1U);
    entity->remote_base_addr = remote_buffer->bufferInfo.rma.addr;
    entity->remote_buffer_size = remote_buffer->bufferInfo.rma.size;
    entity->remote_token_value_udf = remote_buffer->bufferInfo.rma.protectionInfo.memInfo.ub.tokenValue;
    auto* sq_context = jetty->sqContextAddr + ASCCOMM_URMA_DEFAULT_QP_IDX;
    // tpId occupies bits [23:0] and remoteTokenId bits [51:32]; numSges is OR-ed in per post.
    entity->tp_id_num_sges_remote_token_id =
        static_cast<uint64_t>(sq_context->contextInfo.ubJfs.tpID) |
        (static_cast<uint64_t>(remote_buffer->bufferInfo.rma.protectionInfo.memInfo.ub.tokenId) << 32U);
    auto* remote_eid = reinterpret_cast<const uint32_t*>(sq_context->contextInfo.ubJfs.remoteEID);
    entity->remote_eid[0] = static_cast<uint64_t>(remote_eid[0]) | (static_cast<uint64_t>(remote_eid[1]) << 32U);
    entity->remote_eid[1] = static_cast<uint64_t>(remote_eid[2]) | (static_cast<uint64_t>(remote_eid[3]) << 32U);
    valid = true;
}

__aicore__ inline asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::asccomm_work_queue_impl(
    __ubuf__ work_queue* wq_buff, GM_ADDR channels, uint32_t channel_idx)
    : jetty_info(wq_buff)
{
    ASCCOMM_DEBUG_TRAP_IF(wq_buff == nullptr || channels == nullptr, "wq_buff or channels is nullptr\n");
    auto* table = reinterpret_cast<__gm__ uint64_t*>(channels);
    uint64_t jetty_value = ReadGmBypassDCache(table + channel_idx);
    ASCCOMM_DEBUG_TRAP_IF(jetty_value == 0U, "channels[%u] is 0\n", channel_idx);
    auto* jetty = reinterpret_cast<__gm__ ChannelEntity*>(jetty_value);
    ASCCOMM_DEBUG_TRAP_IF(
        jetty->sqContextAddr == nullptr || jetty->cqContextAddr == nullptr, "jetty info is nullptr\n");
    auto* sq_context = jetty->sqContextAddr + ASCCOMM_URMA_DEFAULT_QP_IDX;
    auto* cq_context = jetty->cqContextAddr + ASCCOMM_URMA_DEFAULT_QP_IDX;
    jetty_info->channel_addr = jetty_value;
    jetty_info->pending_tail_wqebbs = 0U;
    jetty_info->sq_base_addr = sq_context->contextInfo.ubJfs.sqVa;
    jetty_info->sq_head_addr = sq_context->contextInfo.ubJfs.headAddr;
    jetty_info->sq_tail_addr = sq_context->contextInfo.ubJfs.tailAddr;
    jetty_info->sq_doorbell_addr = sq_context->contextInfo.ubJfs.dbVa;
    jetty_info->cq_base_addr = cq_context->contextInfo.ubJfc.scqVa;
    jetty_info->cq_tail_addr = cq_context->contextInfo.ubJfc.tailAddr;
    jetty_info->cq_doorbell_addr = cq_context->contextInfo.ubJfc.dbVa;
    // Initial ownership may follow a different kernel/AIV; load the persisted descriptor once.
    jetty_info->packed_head = ReadGmBypassDCache(reinterpret_cast<__gm__ uint64_t*>(jetty_info->sq_head_addr));
    jetty_info->cq_tail = ReadGmBypassDCache(reinterpret_cast<__gm__ uint32_t*>(jetty_info->cq_tail_addr));
    jetty_info->sq_tail = ReadGmBypassDCache(reinterpret_cast<__gm__ uint32_t*>(jetty_info->sq_tail_addr));
    jetty_info->num_wqebb_bytes = sq_context->contextInfo.ubJfs.wqeSize;
    jetty_info->num_cqe_bytes = cq_context->contextInfo.ubJfc.cqeSize;
    jetty_info->sq_depth = sq_context->contextInfo.ubJfs.sqDepth;
    jetty_info->cq_depth = cq_context->contextInfo.ubJfc.cqDepth;
    valid = true;
}

template <asccomm_urma_op_code op_code, auto const& config, typename T>
__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::fill_sqe_header(
    const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR remote_addr, uint32_t reduce_data_type,
    uint32_t reduce_opcode, GM_ADDR notify_addr, T value)
{
    static_assert(config.cqe == 1, "asccomm_work_queue requires cqe=1");
    auto* info = peer.entity;
    constexpr bool with_reduce = op_code == asccomm_urma_op_code::READ_WITH_REDUCE;
    constexpr bool with_notify = op_code == asccomm_urma_op_code::WRITE_WITH_NOTIFY;
    constexpr bool with_inline = asccomm_config_inline_en(config) != 0U;
    const uint32_t inline_msg_len = with_inline ? sizeof(T) : 0U;
    // The UDF flag marks the reduce parameters riding inline in word4; without it the hardware
    // executes a plain READ and the initial values never participate.
    const uint32_t flag = with_reduce ? (asccomm_jetty_pack_sqe_flag(config) | ASCCOMM_URMA_UDF_FLAG) :
                                        asccomm_jetty_pack_sqe_flag(config);
    // READ_WITH_REDUCE is a software-side tag: the wire opcode is READ, and the reduce is expressed
    // by the UDF flag in the flag byte plus the inline reduce fields in word4.
    // Keep SQE owner (bit 31) zero, matching the SIMT header; SQ wrap does not toggle it.
    // CQE owner/phase checks in poll_cq remain required for detecting new completions.
    __ubuf__ uint64_t* sqe_words = reinterpret_cast<__ubuf__ uint64_t*>(ubuf_wqe);
    sqe_words[0] = (static_cast<uint64_t>(flag & 0xFFU) << 16U) | (1U << 28U) | (1U << 29U) |
                   (static_cast<uint64_t>(with_reduce ? asccomm_urma_op_code::READ : op_code) << 40U) |
                   (static_cast<uint64_t>(inline_msg_len) << 54U);
    // tpId and remoteTokenId already share one word in the peer descriptor, so a single load
    // covers both; numSges is not stored and is OR-ed in here.
    sqe_words[1] = info->tp_id_num_sges_remote_token_id | (static_cast<uint64_t>(with_inline ? 0U : 1U) << 24U);
    sqe_words[2] = info->remote_eid[0];
    sqe_words[3] = info->remote_eid[1];
    if constexpr (with_reduce) {
        // udf_type stays 0 (inline reduce); reduce_data_type is bits [43:40], reduce_opcode bits [47:44].
        sqe_words[4] = info->remote_token_value_udf | (static_cast<uint64_t>(reduce_data_type) << 40U) |
                       (static_cast<uint64_t>(reduce_opcode) << 44U);
    } else {
        sqe_words[4] = info->remote_token_value_udf;
    }
    sqe_words[5] = reinterpret_cast<uint64_t>(remote_addr);
    // Payload between the header and the SGE region: WRITE_WITH_NOTIFY carries the notify ctx,
    // the inline config carries the typed value.
    __ubuf__ uint64_t* payload_words = reinterpret_cast<__ubuf__ uint64_t*>(ubuf_wqe + sizeof(asccomm_urma_sqe_ctx));
    if constexpr (with_notify) {
        fill_notify_ctx(payload_words, peer, notify_addr, value);
    } else if constexpr (with_inline) {
        *reinterpret_cast<__ubuf__ T*>(payload_words) = value;
    }
}

// asccomm_urma_notify_ctx wire layout fill: 16B, one 64-bit store per word — token pack, addr, data, rsv.
__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::fill_notify_ctx(
    __ubuf__ uint64_t* ctx_words, const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR notify_addr,
    uint64_t notify_value)
{
    ctx_words[0] = ((peer.entity->tp_id_num_sges_remote_token_id >> 32U) & 0xFFFFFU) |
                   ((peer.entity->remote_token_value_udf & 0xFFFFFFFFULL) << 32U);
    ctx_words[1] = reinterpret_cast<uint64_t>(notify_addr);
    ctx_words[2] = notify_value;
    ctx_words[3] = 0U;
}

template <asccomm_urma_op_code op_code, auto const& config, typename T>
__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::build_sqe(
    const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR remote_addr, GM_ADDR local_addr, uint64_t num_bytes,
    GM_ADDR notify_addr, T value, uint32_t reduce_data_type, uint32_t reduce_opcode)
{
    fill_sqe_header<op_code, config, T>(peer, remote_addr, reduce_data_type, reduce_opcode, notify_addr, value);
    if constexpr (asccomm_config_inline_en(config) == 0U) {
        // asccomm_urma_sge_ctx wire layout: 16B, one 64-bit store per word — word0 len, word1 local va.
        __ubuf__ uint64_t* sge_words = reinterpret_cast<__ubuf__ uint64_t*>(
            ubuf_wqe + sizeof(asccomm_urma_sqe_ctx) +
            (op_code == asccomm_urma_op_code::WRITE_WITH_NOTIFY ? sizeof(asccomm_urma_notify_ctx) : 0U));
        sge_words[0] = static_cast<uint64_t>(static_cast<uint32_t>(num_bytes));
        sge_words[1] = reinterpret_cast<uint64_t>(local_addr);
    }
}

__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::copy_wqe_to_sq_nbi(
    uint32_t current_head, uint32_t num_wqebbs, uint32_t sq_depth, uint32_t wqebb_bytes, uint64_t sq_base)
{
    const uint32_t sq_idx = current_head & (sq_depth - 1U);
    const uint32_t first = num_wqebbs < sq_depth - sq_idx ? num_wqebbs : sq_depth - sq_idx;
    sync_action<PIPE_S, PIPE_MTE3>(sync_event_id);
    asc_copy_ub2gm_align(
        reinterpret_cast<__gm__ uint8_t*>(sq_base + static_cast<uint64_t>(wqebb_bytes) * sq_idx), ubuf_wqe, 1,
        wqebb_bytes * first, asc_store_l2_cache_mode::NOTALLOC_CLEAN, 0, 0);
    if (first < num_wqebbs) {
        asc_copy_ub2gm_align(
            reinterpret_cast<__gm__ uint8_t*>(sq_base), ubuf_wqe + wqebb_bytes * first, 1,
            wqebb_bytes * (num_wqebbs - first), asc_store_l2_cache_mode::NOTALLOC_CLEAN, 0, 0);
    }
}

__aicore__ inline uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::get_sq_pi() const
{
    return jetty_info->sq_head;
}

__aicore__ inline uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::get_sq_ci() const
{
    return jetty_info->sq_tail;
}

__aicore__ inline uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::get_sq_depth() const
{
    return jetty_info->sq_depth;
}

__aicore__ inline uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::get_cq_pi() const
{
    return jetty_info->expected_cq_head;
}

__aicore__ inline uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::get_cq_ci() const
{
    return jetty_info->cq_tail;
}

__aicore__ inline uint32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::get_cq_depth() const
{
    return jetty_info->cq_depth;
}

// The post path already holds the advanced head: post_send derives it from the prefetched
// descriptor and reuses the same value for the SQ doorbell.
__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::advance_sq(
    uint32_t new_head, uint64_t sq_head_addr)
{
    // packed_head keeps the head in its low 32 bits and the expected CQE count in the high 32.
    // The two counters wrap independently, so they cannot be advanced with one 64-bit add: a
    // head wrapping past 0xFFFFFFFF would carry into the CQE count.
    const uint32_t expected_cqe_cnt = jetty_info->expected_cq_head + 1U;
    jetty_info->packed_head = static_cast<uint64_t>(new_head) | (static_cast<uint64_t>(expected_cqe_cnt) << 32U);
    WriteGmBypassDCache(reinterpret_cast<__gm__ uint64_t*>(sq_head_addr), jetty_info->packed_head);
    asc_sync_data_barrier(mem_dsb_t::DSB_DDR);
}

__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::advance_sq(uint32_t num_wqebbs)
{
    advance_sq(jetty_info->sq_head + num_wqebbs, jetty_info->sq_head_addr);
}

__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::ring_doorbell()
{
    // A SIMD publication also consumes any tail finalized in the shared descriptor.
    jetty_info->pending_tail_wqebbs = 0U;
    WriteGmBypassDCache(reinterpret_cast<__gm__ uint32_t*>(jetty_info->sq_doorbell_addr), jetty_info->sq_head);
}

template <auto const& config>
__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::write_nop_nbi(uint32_t sq_pi)
{
    static_assert(!config.auto_poll_cq, "positioned NOP requires caller-managed CQ polling");
    static_assert(!config.inline_en, "NOP carries no inline data");
    static_assert(!config.se, "NOP does not support solicited events");
    // Resolve metadata only for explicit padding. A reserved slot can be the first entry in an empty SQ.
    auto* channel = reinterpret_cast<__gm__ ChannelEntity*>(jetty_info->channel_addr);
    ASCCOMM_DEBUG_TRAP_IF(
        channel == nullptr || channel->remoteBufferNum == 0U || channel->remoteBufferAddr == nullptr ||
            channel->sqContextAddr == nullptr,
        "invalid channel or remote buffer for asccomm_work_queue padding\n");
    auto* remote = channel->remoteBufferAddr + (channel->remoteBufferNum - 1U);
    auto* token = &remote->bufferInfo.rma.protectionInfo.memInfo.ub;
    auto* sq = channel->sqContextAddr + ASCCOMM_URMA_DEFAULT_QP_IDX;
    auto* eid = reinterpret_cast<const uint32_t*>(sq->contextInfo.ubJfs.remoteEID);
    const uint64_t routing =
        (sq->contextInfo.ubJfs.tpID & 0xFFFFFFU) | (static_cast<uint64_t>(token->tokenId & 0xFFFFFU) << 32U);
    constexpr uint64_t header = (static_cast<uint64_t>(asccomm_urma_op_code::WRITE) << 40U) | (1ULL << 28U) |
                                (1ULL << 29U) | (static_cast<uint64_t>(config.odr) << 16U) |
                                (static_cast<uint64_t>(config.fence) << 19U) |
                                (static_cast<uint64_t>(config.cqe) << 21U);
    const uint64_t control = header | (sq_pi & 0xFFFFU);
    const uint64_t eid_lo = static_cast<uint64_t>(eid[0]) | (static_cast<uint64_t>(eid[1]) << 32U);
    const uint64_t eid_hi = static_cast<uint64_t>(eid[2]) | (static_cast<uint64_t>(eid[3]) << 32U);
    const uint64_t token_value = token->tokenValue;
    if (ubuf_wqe != nullptr) {
        auto* words = reinterpret_cast<__ubuf__ uint64_t*>(ubuf_wqe);
        words[0] = control;
        words[1] = routing;
        words[2] = eid_lo;
        words[3] = eid_hi;
        words[4] = token_value;
        words[5] = 0U;
        words[6] = 1U;
        words[7] = 0U;
        copy_wqe_to_sq_nbi(sq_pi, 1U, jetty_info->sq_depth, jetty_info->num_wqebb_bytes, jetty_info->sq_base_addr);
        sync_action<PIPE_MTE3, PIPE_S>(sync_event_id);
        return;
    }
    // A positioned caller can publish without binding SIMD staging.
    const uint32_t slot = sq_pi & (jetty_info->sq_depth - 1U);
    auto* dst = reinterpret_cast<__gm__ uint64_t*>(
        jetty_info->sq_base_addr + static_cast<uint64_t>(slot) * jetty_info->num_wqebb_bytes);
    WriteGmBypassDCache(dst + 1U, routing);
    WriteGmBypassDCache(dst + 2U, eid_lo);
    WriteGmBypassDCache(dst + 3U, eid_hi);
    WriteGmBypassDCache(dst + 4U, token_value);
    WriteGmBypassDCache(dst + 5U, uint64_t{0});
    WriteGmBypassDCache(dst + 6U, uint64_t{1});
    WriteGmBypassDCache(dst + 7U, uint64_t{0});
    WriteGmBypassDCache(dst, control);
}

__aicore__ inline void asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::ring_doorbell(
    uint32_t end_sq_pi, uint32_t num_cqe)
{
    // SIMT can fill the next batch while SIMD publishes this one. The shared UB cursors track
    // publication; they do not record which WQEs in each batch requested a CQE. Advance the
    // expected CQ head by the caller's count for [previous sq_head, end_sq_pi) so drain waits
    // only for completions from published WQEs.
    if (jetty_info->sq_head != end_sq_pi) {
        jetty_info->expected_cq_head += num_cqe;
    }
    jetty_info->sq_head = end_sq_pi;
    WriteGmBypassDCache(reinterpret_cast<__gm__ uint64_t*>(jetty_info->sq_head_addr), jetty_info->packed_head);
    asc_sync_data_barrier(mem_dsb_t::DSB_DDR);
    ring_doorbell();
}

template <uint64_t timeout_cycles>
__aicore__ inline int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::poll_cq_when_sq_overflow()
{
    constexpr uint32_t reclaim_batch = 100U;
    uint32_t completions = jetty_info->expected_cq_head;
    const uint32_t tail = jetty_info->cq_tail;
    const uint32_t outstanding = completions - tail;
    // Use the full documented CQ capacity: reclaim before posting when all cq_depth entries are outstanding.
    if (outstanding >= jetty_info->cq_depth) {
        return poll_cq<timeout_cycles>(tail + (outstanding < reclaim_batch ? outstanding : reclaim_batch));
    }
    return ASCCOMM_SUCCESS;
}

template <uint64_t timeout_cycles>
__aicore__ inline int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::poll_cq(uint32_t expected_tail)
{
    // SIMD and SIMT share these consumer cursors in the same UB descriptor.
    uint32_t current_tail = jetty_info->cq_tail;
    uint32_t released = jetty_info->sq_tail;
    const uint32_t sq_mask = jetty_info->sq_depth - 1U;
    while (current_tail != expected_tail) {
        auto* cqe = reinterpret_cast<__gm__ uint32_t*>(
            jetty_info->cq_base_addr +
            static_cast<uint64_t>(jetty_info->num_cqe_bytes) * (current_tail & (jetty_info->cq_depth - 1U)));
        uint32_t phase = (current_tail / jetty_info->cq_depth) & 1U;
        uint64_t start = static_cast<uint64_t>(asc_get_system_cycle());
        uint32_t header;
        do {
            header = ReadGmBypassDCache(cqe);
            if (((header >> ASCCOMM_JETTY_CQE_OWNER_BIT) & 1U) != phase) {
                break;
            }
            if (asc_get_system_cycle() - start >= timeout_cycles) {
                ASCCOMM_KERNEL_LOG(
                    KERNEL_ERROR, "asccomm_work_queue poll_cq timeout, cqTail=%u, expectedTail=%u, cqe phase=%u\n",
                    current_tail, expected_tail, phase);
                trap();
            }
            Nop<300>();
        } while (true);
        if (((header >> ASCCOMM_JETTY_CQE_SUBSTATUS_BIT) & ASCCOMM_JETTY_CQE_FIELD_MASK) != 0U ||
            ((header >> ASCCOMM_JETTY_CQE_STATUS_BIT) & ASCCOMM_JETTY_CQE_FIELD_MASK) != 0U) {
            return ASCCOMM_FAILED;
        }
        // The CQE identifies the last completed SQ block, including preceding WQEs without CQEs.
        const uint32_t completed = ReadGmBypassDCache(cqe + 1) & sq_mask;
        released += ((completed - released) & sq_mask) + 1U;
        ++current_tail;
    }
    jetty_info->sq_tail = released;
    jetty_info->cq_tail = current_tail;
    WriteGmBypassDCache(reinterpret_cast<__gm__ uint32_t*>(jetty_info->cq_tail_addr), current_tail);
    WriteGmBypassDCache(
        reinterpret_cast<__gm__ uint32_t*>(jetty_info->cq_doorbell_addr),
        current_tail & ASCCOMM_JETTY_CQ_DOORBELL_MASK);
    WriteGmBypassDCache(reinterpret_cast<__gm__ uint32_t*>(jetty_info->sq_tail_addr), released);
    asc_sync_data_barrier(mem_dsb_t::DSB_DDR);
    return ASCCOMM_SUCCESS;
}

__aicore__ inline bool asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::ready()
{
    return valid && jetty_info != nullptr && jetty_info->sq_depth != 0U && jetty_info->cq_depth != 0U;
}

template <bool do_commit, asccomm_urma_op_code op_code, auto const& config, typename T>
__aicore__ inline int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::post_send(
    const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR remote_addr, GM_ADDR local_addr, uint64_t num_bytes,
    GM_ADDR notify_addr, T value, uint32_t reduce_data_type, uint32_t reduce_opcode)
{
    static_assert(!config.auto_poll_cq || do_commit, "auto_poll_cq requires do_commit=true");
    constexpr bool with_notify = op_code == asccomm_urma_op_code::WRITE_WITH_NOTIFY;
    constexpr uint32_t num_wqebbs = with_notify ? detail::num_wqebbs_extended : detail::num_wqebbs_standard;
    ASCCOMM_DEBUG_TRAP_IF(!ready() || ubuf_wqe == nullptr, "asccomm_work_queue post on an unready work queue\n");
    ASCCOMM_DEBUG_TRAP_IF(
        num_bytes == 0U || num_bytes > ASCCOMM_URMA_MAX_TRANSFER_BYTES,
        "asccomm_work_queue post failed: num_bytes=%llu valid_range=[1, %u] bytes\n", num_bytes,
        ASCCOMM_URMA_MAX_TRANSFER_BYTES);
    // Prefetch every descriptor field this post needs before the UB stores in build_sqe.
    const uint32_t head = jetty_info->sq_head;
    const uint32_t new_head = head + num_wqebbs;
    const uint32_t sq_depth = jetty_info->sq_depth;
    const uint32_t wqebb_bytes = jetty_info->num_wqebb_bytes;
    const uint64_t sq_base = jetty_info->sq_base_addr;
    const uint64_t sq_head_addr = jetty_info->sq_head_addr;
    const uint64_t sq_db_addr = jetty_info->sq_doorbell_addr;
    build_sqe<op_code, config, T>(
        peer, remote_addr, local_addr, num_bytes, notify_addr, value, reduce_data_type, reduce_opcode);
    // A failed completion leaves the CQ full. Do not publish another WQE against it.
    if (poll_cq_when_sq_overflow<ASCCOMM_POLLCQ_CYCLES>() != ASCCOMM_SUCCESS) {
        return ASCCOMM_FAILED;
    }
    copy_wqe_to_sq_nbi(head, num_wqebbs, sq_depth, wqebb_bytes, sq_base);
    advance_sq(new_head, sq_head_addr);
    sync_action<PIPE_MTE3, PIPE_S>(sync_event_id);
    if constexpr (do_commit) {
        jetty_info->pending_tail_wqebbs = 0U;
        WriteGmBypassDCache(reinterpret_cast<__gm__ uint32_t*>(sq_db_addr), new_head);
    }
    if constexpr (config.auto_poll_cq) {
        if (poll_cq<ASCCOMM_POLLCQ_CYCLES>(jetty_info->expected_cq_head) != ASCCOMM_SUCCESS) {
            ASCCOMM_KERNEL_LOG(
                KERNEL_ERROR, "asccomm_work_queue auto_poll_cq: CQE error, expectedTail=%u\n",
                jetty_info->expected_cq_head);
            trap();
        }
    }
    return ASCCOMM_SUCCESS;
}

template <uint64_t timeout_cycles>
__aicore__ inline int32_t asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP>::drain()
{
    ASCCOMM_DEBUG_TRAP_IF(
        !ready() || jetty_info->num_cqe_bytes == 0U, "asccomm_work_queue drain on an unready work queue\n");
    return poll_cq<timeout_cycles>(jetty_info->expected_cq_head);
}

} // namespace asc

#endif
