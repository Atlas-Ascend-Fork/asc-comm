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
 * \file asccomm_simt_urma.h
 * \brief asccomm SIMT URMA implementation
 */

#if !defined(ASCCOMM_INCLUDE_INTERNAL_HEADERS)
#pragma message("This is an internal asccomm header. Please include public asccomm headers instead.")
#define ASCCOMM_INCLUDE_INTERNAL_HEADERS
#define ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_SIMT_URMA_H
#endif

#ifndef IMPL_COMM_API_AICORE_ASCCOMM_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_H
#define IMPL_COMM_API_AICORE_ASCCOMM_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_H

#include "asccomm_simt_urma_def.h"

#include "../../common/asccomm_simt_inner_def.h"
#include "../../common/asccomm_simt_utils.h"

namespace asc::simt {

// Bit layout of asccomm_urma_sqe_ctx::flag, matching the SIMD path's expression in
// asccomm_urma_fill_sqe_ctx.
template <auto const& config>
__simt_callee__ inline uint32_t asccomm_simt_urma_flag()
{
    return (config.odr & 0x7U) | ((config.fence & 0x1U) << 3U) | ((config.se & 0x1U) << 4U) |
           ((config.cqe & 0x1U) << 5U) | ((asccomm_config_inline_en(config) & 0x1U) << 6U);
}

static_assert(sizeof(asccomm_urma_sqe_ctx) == 48U, "Packed SIMT SQE assumes a 48-byte SQE context");
static_assert(sizeof(asccomm_urma_notify_ctx) == 32U, "Packed SIMT Notify assumes a 32-byte notify context");
static_assert(sizeof(asccomm_urma_sge_ctx) == 16U, "Packed SIMT SQE assumes a 16-byte SGE context");

// Word offsets of the URMA WQE areas. Every layout below writes whole 64-bit words rather
// than struct bit-fields, so these offsets are the single description of the WQE layout.
constexpr uint32_t ASCCOMM_SIMT_WQE_WORDS = ASCCOMM_URMA_DWQE_SIZE / sizeof(uint64_t);
constexpr uint32_t ASCCOMM_SIMT_DWQE_LANES = ASCCOMM_SIMT_WQE_WORDS;

// Static queue/Jetty fields and the accumulated producer cursor are shared by all lanes. The
// second 128-byte workspace block holds the final publisher WQE used to ring DWQE.
struct alignas(sizeof(ulonglong2)) asccomm_simt_batch_static_context {
    uint64_t head_addr;
    uint64_t sq_tail_addr;
    uint64_t cq_tail_addr;
    uint64_t dwqe_addr;
    uint64_t sq_base_addr;
    uint64_t word1Base;
    uint64_t remote_eid_l;
    uint64_t remote_eid_h;
    uint64_t token_word;
    uint64_t reserved_head; // Packed SQ and CQ counters advanced by group reservations before commit.

    uint32_t sq_wqe_size;
    uint32_t sq_depth;
    uint32_t cq_depth;
    uint32_t cached_sq_tail;
    uint32_t cached_cq_tail;

    uint32_t round_start; // SQ counter before the current group reservation.
    // Different lanes initialize, publish and clear this field. Keep the UB accesses explicit
    // across group.sync(), including when BiSheng inlines single-warp tile synchronization.
    volatile uint32_t item_bb; // WQE width in basic blocks; zero when a collective batch is empty.
    uint32_t group_size;
    int32_t reservation_status; // Result of the latest reservation attempt.
};
static_assert(
    sizeof(asccomm_simt_batch_static_context) <= ASCCOMM_SIMT_BATCH_CONTEXT_BYTES,
    "The shared SIMT batch context must fit in the public UB workspace");

// Keep the second BB's original index and owner. The padding WRITE requests no CQE.
__simt_callee__ inline uint64_t asccomm_simt_inline_padding_header(uint32_t next_head, uint32_t sq_depth)
{
    const uint64_t owner = (next_head & sq_depth) == 0U ? 1U : 0U;
    return static_cast<uint64_t>((next_head + 1U) & 0xFFFFU) | (1ULL << 28U) | (1ULL << 29U) | (owner << 31U) |
           (static_cast<uint64_t>(asccomm_urma_op_code::WRITE) << 40U);
}

__simt_callee__ inline void asccomm_simt_load_batch_static_post(
    __ubuf__ asccomm_simt_batch_static_context* context, asccomm_simt_resolved_post& post)
{
    post.head_addr = reinterpret_cast<__gm__ uint64_t*>(context->head_addr);
    post.sq_tail_addr = reinterpret_cast<__gm__ uint32_t*>(context->sq_tail_addr);
    post.dwqe_addr = reinterpret_cast<__gm__ uint8_t*>(context->dwqe_addr);
    post.sq_base_addr = context->sq_base_addr;
    post.sq_wqe_size = context->sq_wqe_size;
    post.meta.sq_depth = context->sq_depth;
}

__simt_callee__ inline __ubuf__ uint64_t* asccomm_simt_batch_publisher_words(
    __ubuf__ asccomm_simt_batch_static_context* context)
{
    return reinterpret_cast<__ubuf__ uint64_t*>(
        reinterpret_cast<__ubuf__ uint8_t*>(context) + ASCCOMM_SIMT_BATCH_CONTEXT_BYTES);
}

template <asccomm_urma_op_code op_code, auto const& config>
__simt_callee__ inline uint64_t asccomm_simt_batch_sqe_word0(
    const __ubuf__ asccomm_simt_batch_static_context* context, uint32_t cur_head, uint32_t next_head,
    uint32_t inline_msg_len = 0U)
{
    const uint64_t owner = (cur_head & context->sq_depth) == 0U ? 1U : 0U;
    return static_cast<uint64_t>(next_head & 0xFFFFU) |
           (static_cast<uint64_t>(asccomm_simt_urma_flag<config>() & 0xFFU) << 16U) | (1ULL << 28U) | (1ULL << 29U) |
           (owner << 31U) | (static_cast<uint64_t>(static_cast<uint32_t>(op_code) & 0xFFU) << 40U) |
           (static_cast<uint64_t>(inline_msg_len & 0x3FFU) << 54U);
}

// Batch Emit constructs each final 32-byte SQ vector directly. Publisher vectors are mirrored
// into the shared UB image as they are produced, avoiding a lane-local 128-byte staging array and
// a second pass over it. Inline padding uses both vectors of the second BB.
template <bool publisher>
__simt_callee__ inline void asccomm_simt_store_batch_vector(
    __ubuf__ asccomm_simt_batch_static_context* context, __gm__ uint8_t* first_bb, __gm__ uint8_t* second_bb,
    uint32_t vector_idx, uint64_t word0, uint64_t word1, uint64_t word2, uint64_t word3)
{
    __gm__ uint8_t* vector_addr = (vector_idx < 2U ? first_bb : second_bb) + (vector_idx % 2U) * sizeof(ulonglong4);
    asc_stcg(reinterpret_cast<__gm__ ulonglong4*>(vector_addr), make_ulonglong4(word0, word1, word2, word3));
    if constexpr (publisher) {
        __ubuf__ uint64_t* publisher_words = asccomm_simt_batch_publisher_words(context) + vector_idx * 4U;
        publisher_words[0] = word0;
        publisher_words[1] = word1;
        publisher_words[2] = word2;
        publisher_words[3] = word3;
    }
}

__simt_callee__ inline uint32_t asccomm_simt_batch_total_bb(uint32_t group_size, uint32_t item_bb)
{
    return group_size * item_bb + (item_bb == ASCCOMM_URMA_WQE_BB_CNT ? ASCCOMM_URMA_WQE_BB_CNT : 0U);
}

// Check capacity at the private producer cursor without publishing it. The cached tail is sufficient on the
// normal path; it is refreshed from GM only when the cached free range has been exhausted.
__simt_callee__ inline bool asccomm_simt_has_batch_sq_space(
    __ubuf__ asccomm_simt_batch_static_context* context, uint64_t head_val, uint32_t item_bb)
{
    const uint32_t total_bb = asccomm_simt_batch_total_bb(context->group_size, item_bb);
    const uint32_t head = asccomm_simt_head_idx(head_val);
    uint32_t used_bb = head - context->cached_sq_tail;
    if (used_bb > context->sq_depth || total_bb > context->sq_depth - used_bb) {
        asc_dcci_single(reinterpret_cast<__gm__ void*>(context->sq_tail_addr));
        context->cached_sq_tail = *reinterpret_cast<__gm__ uint32_t*>(context->sq_tail_addr);
        used_bb = head - context->cached_sq_tail;
    }
    return used_bb <= context->sq_depth && total_bb <= context->sq_depth - used_bb;
}

// Re-plan the batch at the supplied head.
__simt_callee__ inline bool asccomm_simt_plan_batch_from_head(
    __ubuf__ asccomm_simt_batch_static_context* context, uint64_t head_val, uint32_t item_bb = 0U)
{
    const uint32_t planned_item_bb = item_bb == 0U ? context->item_bb : item_bb;
    if (planned_item_bb == 0U) {
        context->reservation_status = ASCCOMM_FAILED;
        return false;
    }
    const bool has_space = asccomm_simt_has_batch_sq_space(context, head_val, planned_item_bb);
    context->reserved_head = head_val;
    context->reservation_status = has_space ? ASCCOMM_SUCCESS : ASCCOMM_FAILED;
    return has_space;
}

__simt_callee__ inline bool asccomm_simt_has_batch_cq_space(__ubuf__ asccomm_simt_batch_static_context* context)
{
    // Count reserved CQEs, including pending rounds. Unsigned subtraction handles counter wrap.
    const uint32_t cq_head = asccomm_simt_wqe_cnt(context->reserved_head);
    uint32_t used_cq = cq_head - context->cached_cq_tail;
    if (used_cq > context->cq_depth || context->group_size > context->cq_depth - used_cq) {
        auto cq_tail = reinterpret_cast<__gm__ uint32_t*>(context->cq_tail_addr);
        asc_dcci_single(cq_tail);
        context->cached_cq_tail = *cq_tail;
        used_cq = cq_head - context->cached_cq_tail;
    }
    return used_cq <= context->cq_depth && context->group_size <= context->cq_depth - used_cq;
}

__simt_callee__ inline asccomm_impl<COMM_PROTOCOL_UB_CTP>::asccomm_impl() {}

__simt_callee__ inline asccomm_impl<COMM_PROTOCOL_UB_CTP>::~asccomm_impl() {}

__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::init(__ubuf__ uint8_t* buff, uint32_t len)
{
    (void)buff;
    (void)len;
    return ASCCOMM_SUCCESS;
}

__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::resolve_post(
    ChannelHandle channel, asccomm_simt_resolved_post& post)
{
    __gm__ asccomm_simt_channel_entity* channel_entity = reinterpret_cast<__gm__ asccomm_simt_channel_entity*>(channel);
    __gm__ RegedBufferEntity* remote_buffers =
        reinterpret_cast<__gm__ RegedBufferEntity*>(channel_entity->remoteBufferAddr);
    __gm__ RegedBufferEntity* remote_mem_info = &remote_buffers[ASCCOMM_URMA_DEFAULT_BUFFER_IDX];

    // The 64-byte used range (offset 8..71) crosses a cache line, and bulk-reading it as an
    // indexed array costs more instructions than direct field access because the layout has holes.
    // The per-field reads are grouped tightly so the compiler can see the locality.
    __gm__ SqContext* sq_contexts = reinterpret_cast<__gm__ SqContext*>(channel_entity->sqContextAddr);
    __gm__ SqContext* sq_ctx = &sq_contexts[ASCCOMM_URMA_DEFAULT_QP_IDX];
    uint64_t sqVa = sq_ctx->contextInfo.ubJfs.sqVa;
    uint64_t head_addr = sq_ctx->contextInfo.ubJfs.headAddr;
    uint64_t sq_tail_addr = sq_ctx->contextInfo.ubJfs.tailAddr;
    uint64_t dbVa = sq_ctx->contextInfo.ubJfs.dbVa;
    uint32_t wqeSize = sq_ctx->contextInfo.ubJfs.wqeSize;
    uint32_t sq_depth = sq_ctx->contextInfo.ubJfs.sqDepth;
    uint32_t tpID = sq_ctx->contextInfo.ubJfs.tpID;
    __gm__ uint64_t* remote_eid = reinterpret_cast<__gm__ uint64_t*>(&sq_ctx->contextInfo.ubJfs.remoteEID[0]);
    uint64_t remote_eid_l = remote_eid[0];
    uint64_t remote_eid_h = remote_eid[1];

    post.head_addr = reinterpret_cast<__gm__ uint64_t*>(head_addr);
    post.sq_tail_addr = reinterpret_cast<__gm__ uint32_t*>(sq_tail_addr);
    post.dwqe_addr = reinterpret_cast<__gm__ uint8_t*>(dbVa - ASCCOMM_URMA_DWQE_DB_OFFSET);
    post.sq_base_addr = sqVa;
    post.sq_wqe_size = wqeSize;
    post.meta.sq_depth = sq_depth;
    post.meta.tp_id = tpID;
    post.meta.remote_eid_l = remote_eid_l;
    post.meta.remote_eid_h = remote_eid_h;
    post.meta.remote_token_id = remote_mem_info->bufferInfo.rma.protectionInfo.memInfo.ub.tokenId;
    post.meta.remote_token_value = remote_mem_info->bufferInfo.rma.protectionInfo.memInfo.ub.tokenValue;
    return ASCCOMM_SUCCESS;
}

__simt_callee__ inline ubc_ctp_batch_handle asccomm_impl<COMM_PROTOCOL_UB_CTP>::make_batch_handle(
    ChannelHandle channel, __ubuf__ uint8_t* buff, uint32_t buff_len, uint32_t group_rank, uint32_t group_size)
{
    ubc_ctp_batch_handle batch_handle;
    constexpr uint32_t workspace_bytes = ASCCOMM_SIMT_BATCH_CONTEXT_BYTES + ASCCOMM_SIMT_BATCH_ITEM_BYTES;
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        buff == nullptr || buff_len < workspace_bytes,
        "SIMT URMA make_batch_handle failed: buff_len=%u bytes required=%u bytes\n", buff_len, workspace_bytes);
    __ubuf__ asccomm_simt_batch_static_context* context =
        reinterpret_cast<__ubuf__ asccomm_simt_batch_static_context*>(buff);
    // Initialize the fourth 32-byte vector because the doorbell copies all 128 bytes.
    // Only inline WRITE publishers overwrite this vector with zero-SGE WRITE padding.
    __ubuf__ uint64_t* publisher_words = asccomm_simt_batch_publisher_words(context);
#pragma unroll
    for (uint32_t word = 3U * sizeof(ulonglong4) / sizeof(uint64_t);
         word < ASCCOMM_SIMT_BATCH_ITEM_BYTES / sizeof(uint64_t); ++word) {
        publisher_words[word] = 0U;
    }
    asccomm_simt_resolved_post post;
    const int32_t resolve_status = resolve_post(channel, post);
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        resolve_status != ASCCOMM_SUCCESS, "SIMT URMA make_batch_handle failed to resolve post\n");
    (void)resolve_status;

    context->head_addr = reinterpret_cast<uint64_t>(post.head_addr);
    context->sq_tail_addr = reinterpret_cast<uint64_t>(post.sq_tail_addr);
    context->dwqe_addr = reinterpret_cast<uint64_t>(post.dwqe_addr);
    context->sq_base_addr = post.sq_base_addr;
    context->word1Base = static_cast<uint64_t>(post.meta.tp_id & 0xFFFFFFU) |
                         (static_cast<uint64_t>(post.meta.remote_token_id & 0xFFFFFU) << 32U);
    context->remote_eid_l = post.meta.remote_eid_l;
    context->remote_eid_h = post.meta.remote_eid_h;
    context->token_word = post.meta.remote_token_value;
    context->sq_wqe_size = post.sq_wqe_size;
    context->sq_depth = post.meta.sq_depth;
    asc_dcci_single(post.sq_tail_addr);
    asc_dcci_single(post.head_addr);
    context->cached_sq_tail = *post.sq_tail_addr;
    context->item_bb = 0U;
    context->group_size = group_size;
    // Pre-check capacity with the widest request layout; every appended request re-plans with its actual width.
    asccomm_simt_plan_batch_from_head(context, *post.head_addr, ASCCOMM_URMA_DWQE_BB_CNT);

    batch_handle.channel = channel;
    batch_handle.context = reinterpret_cast<__ubuf__ uint64_t*>(context);
    batch_handle.group_rank = group_rank;
    batch_handle.group_size = group_size;
    return batch_handle;
}

template <typename coop_group>
__simt_callee__ inline ubc_ctp_batch_handle asccomm_impl<COMM_PROTOCOL_UB_CTP>::make_batch_handle(
    ChannelHandle channel, __ubuf__ uint8_t* buff, uint32_t buff_len, const coop_group& group)
{
    ubc_ctp_batch_handle batch_handle;
    constexpr uint32_t workspace_bytes = ASCCOMM_SIMT_BATCH_CONTEXT_BYTES + ASCCOMM_SIMT_BATCH_ITEM_BYTES;
    const uint32_t size = static_cast<uint32_t>(group.size());
    // All lanes must supply the same arguments; reject invalid storage before any lane reads it.
    ASCCOMM_SIMT_DEBUG_TRAP_IF(
        buff == nullptr || buff_len < workspace_bytes || size < ASCCOMM_SIMT_DWQE_LANES,
        "SIMT URMA group make_batch_handle failed: buff_len=%u bytes required=%u bytes size=%u\n", buff_len,
        workspace_bytes, size);
    const uint32_t rank = static_cast<uint32_t>(group.thread_rank());
    __ubuf__ asccomm_simt_batch_static_context* context =
        reinterpret_cast<__ubuf__ asccomm_simt_batch_static_context*>(buff);
    if (rank == 0U) {
        (void)make_batch_handle(channel, buff, buff_len, 0U, size);
        const uint32_t tid = threadIdx.x + blockDim.x * (threadIdx.y + blockDim.y * threadIdx.z);
        // With consecutive hardware lanes in rank order, this keeps all DWQE writers in one half warp.
        ASCCOMM_SIMT_DEBUG_TRAP_IF(
            tid % ASCCOMM_SIMT_DWQE_LANES != 0U, "SIMT URMA group make_batch_handle failed: misaligned first lane\n");
        auto entity = reinterpret_cast<__gm__ asccomm_simt_channel_entity*>(channel);
        auto cq = reinterpret_cast<__gm__ CqContext*>(entity->cqContextAddr);
        const auto& jfc = cq[ASCCOMM_URMA_DEFAULT_QP_IDX].contextInfo.ubJfc;
        auto cq_tail = reinterpret_cast<__gm__ uint32_t*>(jfc.tailAddr);
        context->cq_tail_addr = jfc.tailAddr;
        context->cq_depth = jfc.cqDepth;
        asc_dcci_single(cq_tail);
        context->cached_cq_tail = *cq_tail;
    }
    group.sync();

    batch_handle.channel = channel;
    batch_handle.context = reinterpret_cast<__ubuf__ uint64_t*>(context);
    batch_handle.group_rank = rank;
    batch_handle.group_size = size;
    return batch_handle;
}

template <bool commit_flag, asccomm_urma_op_code op_code, auto const& config>
struct asccomm_simt_data_desc {
    static constexpr bool commit = commit_flag;
    static constexpr uint32_t sge_num = commit_flag ? 2U : 1U;
    static constexpr uint32_t bb_cnt = commit_flag ? ASCCOMM_URMA_DWQE_BB_CNT : ASCCOMM_URMA_WQE_BB_CNT;
    static constexpr uint32_t cqe_cnt = config.cqe;

    __gm__ uint8_t* remote_addr;
    __gm__ uint8_t* local_addr;
    uint64_t target_len;
};

template <bool commit_flag, auto const& config>
struct asccomm_simt_notify_desc {
    static constexpr bool commit = commit_flag;
    static constexpr uint32_t bb_cnt = ASCCOMM_URMA_DWQE_BB_CNT;
    static constexpr uint32_t cqe_cnt = config.cqe;

    __gm__ uint8_t* remote_addr;
    __gm__ uint8_t* local_addr;
    uint64_t target_len;
    __gm__ uint8_t* notify_addr;
    uint64_t notify_val;
};

template <typename T, bool commit_flag, auto const& config>
struct asccomm_simt_inline_desc {
    static constexpr bool commit = commit_flag;
    // A committed inline WRITE adds one zero-SGE WRITE to fill the 128B DWQE window.
    static constexpr uint32_t bb_cnt = commit ? ASCCOMM_URMA_DWQE_BB_CNT : ASCCOMM_URMA_WQE_BB_CNT;
    static constexpr uint32_t cqe_cnt = config.cqe;

    __gm__ uint8_t* remote_addr;
    T value;
};

template <typename T, bool commit_flag, asccomm_urma_op_code op_code, auto const& config>
struct asccomm_simt_atomic_desc {
    static constexpr bool commit = commit_flag;
    static constexpr uint32_t bb_cnt = ASCCOMM_URMA_DWQE_BB_CNT;
    static constexpr uint32_t cqe_cnt = config.cqe;

    __gm__ uint8_t* remote_addr;
    __gm__ uint8_t* fetch_addr;
    T value;
    T cond;
};

template <bool publisher, bool commit_flag, asccomm_urma_op_code op_code, auto const& config>
__simt_callee__ inline void asccomm_simt_emit_final_batch_wqe(
    __ubuf__ asccomm_simt_batch_static_context* context, __gm__ uint8_t* first_bb, __gm__ uint8_t* second_bb,
    uint32_t cur_head, const asccomm_simt_data_desc<commit_flag, op_code, config>& desc)
{
    constexpr uint32_t sge_num = publisher ? 2U : asccomm_simt_data_desc<commit_flag, op_code, config>::sge_num;
    const uint32_t next_head = cur_head + (publisher ? ASCCOMM_URMA_DWQE_BB_CNT : context->item_bb);
    const uint64_t word0 = asccomm_simt_batch_sqe_word0<op_code, config>(context, cur_head, next_head);
    const uint64_t word1 = context->word1Base | (static_cast<uint64_t>(sge_num) << 24U);
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 0U, word0, word1, context->remote_eid_l, context->remote_eid_h);
    if constexpr (publisher) {
        const uint32_t first_len = static_cast<uint32_t>(desc.target_len >> 1U);
        const uint32_t last_len = static_cast<uint32_t>(desc.target_len - first_len);
        asccomm_simt_store_batch_vector<true>(
            context, first_bb, second_bb, 1U, context->token_word, reinterpret_cast<uint64_t>(desc.remote_addr),
            first_len, reinterpret_cast<uint64_t>(desc.local_addr));
        asccomm_simt_store_batch_vector<true>(
            context, first_bb, second_bb, 2U, last_len, reinterpret_cast<uint64_t>(desc.local_addr + first_len), 0U,
            0U);
    } else {
        asccomm_simt_store_batch_vector<false>(
            context, first_bb, second_bb, 1U, context->token_word, reinterpret_cast<uint64_t>(desc.remote_addr),
            static_cast<uint32_t>(desc.target_len), reinterpret_cast<uint64_t>(desc.local_addr));
    }
}

template <bool publisher, bool commit_flag, auto const& config>
__simt_callee__ inline void asccomm_simt_emit_final_batch_wqe(
    __ubuf__ asccomm_simt_batch_static_context* context, __gm__ uint8_t* first_bb, __gm__ uint8_t* second_bb,
    uint32_t cur_head, const asccomm_simt_notify_desc<commit_flag, config>& desc)
{
    const uint32_t next_head = cur_head + ASCCOMM_URMA_DWQE_BB_CNT;
    const uint64_t word0 =
        asccomm_simt_batch_sqe_word0<asccomm_urma_op_code::WRITE_WITH_NOTIFY, config>(context, cur_head, next_head);
    const uint64_t word1 = context->word1Base | (1ULL << 24U);
    const uint64_t notify_token =
        static_cast<uint64_t>((word1 >> 32U) & 0xFFFFFU) | ((context->token_word & 0xFFFFFFFFULL) << 32U);
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 0U, word0, word1, context->remote_eid_l, context->remote_eid_h);
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 1U, context->token_word, reinterpret_cast<uint64_t>(desc.remote_addr),
        notify_token, reinterpret_cast<uint64_t>(desc.notify_addr));
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 2U, desc.notify_val, 0U, static_cast<uint32_t>(desc.target_len),
        reinterpret_cast<uint64_t>(desc.local_addr));
}

template <bool publisher, typename T, bool commit_flag, auto const& config>
__simt_callee__ inline void asccomm_simt_emit_final_batch_wqe(
    __ubuf__ asccomm_simt_batch_static_context* context, __gm__ uint8_t* first_bb, __gm__ uint8_t* second_bb,
    uint32_t cur_head, const asccomm_simt_inline_desc<T, commit_flag, config>& desc)
{
    static_assert(asccomm_config_inline_en(config) == 1, "write_value_nbi requires inline data in WQE");
    static_assert(
        sizeof(T) <= ASCCOMM_URMA_WQE_BB_SIZE - sizeof(asccomm_urma_sqe_ctx),
        "WriteValue<T>: sizeof(T) must be less equal than primitive type");
    const uint32_t next_head = cur_head + (publisher ? ASCCOMM_URMA_DWQE_BB_CNT : context->item_bb);
    const uint64_t word0 =
        asccomm_simt_batch_sqe_word0<asccomm_urma_op_code::WRITE, config>(context, cur_head, next_head, sizeof(T));
    uint64_t payload[2] = {0U, 0U};
    const uint8_t* value_addr = reinterpret_cast<const uint8_t*>(&desc.value);
#pragma unroll
    for (uint32_t byte = 0U; byte < sizeof(T); ++byte) {
        payload[byte / sizeof(uint64_t)] |= static_cast<uint64_t>(value_addr[byte]) << ((byte % sizeof(uint64_t)) * 8U);
    }
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 0U, word0, context->word1Base, context->remote_eid_l, context->remote_eid_h);
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 1U, context->token_word, reinterpret_cast<uint64_t>(desc.remote_addr), payload[0],
        payload[1]);
    if constexpr (publisher) {
        const uint64_t header = asccomm_simt_inline_padding_header(next_head, context->sq_depth);
        asccomm_simt_store_batch_vector<true>(
            context, first_bb, second_bb, 2U, header, context->word1Base, context->remote_eid_l, context->remote_eid_h);
        asccomm_simt_store_batch_vector<true>(context, first_bb, second_bb, 3U, context->token_word, 0U, 1U, 0U);
    }
}

template <bool publisher, typename T, bool commit_flag, asccomm_urma_op_code op_code, auto const& config>
__simt_callee__ inline void asccomm_simt_emit_final_batch_wqe(
    __ubuf__ asccomm_simt_batch_static_context* context, __gm__ uint8_t* first_bb, __gm__ uint8_t* second_bb,
    uint32_t cur_head, const asccomm_simt_atomic_desc<T, commit_flag, op_code, config>& desc)
{
    const uint32_t next_head = cur_head + ASCCOMM_URMA_DWQE_BB_CNT;
    const uint64_t word0 = asccomm_simt_batch_sqe_word0<op_code, config>(context, cur_head, next_head);
    const uint64_t word1 = context->word1Base | (1ULL << 24U);
    uint64_t operand0 = static_cast<uint64_t>(desc.value);
    uint64_t operand1 = op_code == asccomm_urma_op_code::CAS ? static_cast<uint64_t>(desc.cond) : 0U;
    if constexpr (sizeof(T) == sizeof(uint32_t)) {
        operand0 = static_cast<uint64_t>(static_cast<uint32_t>(desc.value)) |
                   (static_cast<uint64_t>(
                        static_cast<uint32_t>(op_code == asccomm_urma_op_code::CAS ? desc.cond : static_cast<T>(0)))
                    << 32U);
        operand1 = 0U;
    }
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 0U, word0, word1, context->remote_eid_l, context->remote_eid_h);
    asccomm_simt_store_batch_vector<publisher>(
        context, first_bb, second_bb, 1U, context->token_word, reinterpret_cast<uint64_t>(desc.remote_addr), sizeof(T),
        reinterpret_cast<uint64_t>(desc.fetch_addr));
    asccomm_simt_store_batch_vector<publisher>(context, first_bb, second_bb, 2U, operand0, operand1, 0U, 0U);
}

// Preserve any successfully appended rounds if the next round cannot be reserved.
template <typename post_desc>
__simt_callee__ inline void asccomm_simt_plan_group_batch_append(__ubuf__ asccomm_simt_batch_static_context* context)
{
    context->reservation_status = ASCCOMM_FAILED;
    if ((context->item_bb != 0U && context->item_bb != post_desc::bb_cnt) ||
        !asccomm_simt_has_batch_sq_space(context, context->reserved_head, post_desc::bb_cnt) ||
        !asccomm_simt_has_batch_cq_space(context)) {
        return;
    }
    context->round_start = asccomm_simt_head_idx(context->reserved_head);
    context->item_bb = post_desc::bb_cnt;
    // Reserve the final lane's DWQE in the SQ on every round so it can end the batch if the next round fails.
    context->reserved_head = asccomm_simt_advance_head(
        context->reserved_head, asccomm_simt_batch_total_bb(context->group_size, context->item_bb),
        context->group_size);
    context->reservation_status = ASCCOMM_SUCCESS;
}

// Emits one lane's WQE from the shared plan. The caller guarantees that the plan has been
// published to every lane, so the check below sees the same item_bb and reservation_status on all
// lanes and the append decision is uniform across the group.
template <bool collective, typename post_desc>
__simt_callee__ inline int32_t asccomm_simt_append_planned_batch_wqe(
    __ubuf__ asccomm_simt_batch_static_context* context, uint32_t rank, uint32_t size, const post_desc& desc)
{
    static_assert(post_desc::cqe_cnt == 1U, "SIMT batch requests require CQE");
    if (context->reservation_status != ASCCOMM_SUCCESS || context->item_bb != post_desc::bb_cnt) {
        return ASCCOMM_FAILED;
    }
    asccomm_simt_resolved_post post;
    asccomm_simt_load_batch_static_post(context, post);
    const bool publisher = rank + 1U == size;
    const uint32_t round_start = collective ? context->round_start : asccomm_simt_head_idx(context->reserved_head);
    const uint32_t cur_head = round_start + rank * context->item_bb;
    __gm__ uint8_t* first_bb =
        reinterpret_cast<__gm__ uint8_t*>(post.sq_base_addr + post.sq_wqe_size * (cur_head % post.meta.sq_depth));
    __gm__ uint8_t* second_bb = (cur_head % post.meta.sq_depth) + 1U == post.meta.sq_depth ?
                                    reinterpret_cast<__gm__ uint8_t*>(post.sq_base_addr) :
                                    first_bb + ASCCOMM_URMA_WQE_BB_SIZE;
    if (publisher) {
        asccomm_simt_emit_final_batch_wqe<true>(context, first_bb, second_bb, cur_head, desc);
    } else {
        asccomm_simt_emit_final_batch_wqe<false>(context, first_bb, second_bb, cur_head, desc);
    }
    return ASCCOMM_SUCCESS;
}

// Collective append: rank 0 re-plans with the appended request's width and the sync publishes the
// plan, so every lane reads the same item_bb and reservation_status before deciding whether to
// write its WQE. The closing sync keeps the plan stable until all lanes have finished.
// Each lane orders its accumulated SQ stores at commit, before the publisher advances GM head.
template <typename post_desc, typename coop_group>
__simt_callee__ inline int32_t asccomm_simt_append_final_batch_wqe(
    __ubuf__ asccomm_simt_batch_static_context* context, uint32_t rank, uint32_t size, const post_desc& desc,
    const coop_group& group)
{
    if (rank == 0U) {
        asccomm_simt_plan_group_batch_append<post_desc>(context);
    }
    group.sync();
    const int32_t status = asccomm_simt_append_planned_batch_wqe<true>(context, rank, size, desc);
    group.sync();
    return status;
}

template <bool refresh_cache>
__simt_callee__ inline uint32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::poll_cq(ChannelHandle channel, uint32_t expect_idx)
{
    __gm__ asccomm_simt_channel_entity* channel_entity = reinterpret_cast<__gm__ asccomm_simt_channel_entity*>(channel);
    __gm__ CqContext* cq_contexts = reinterpret_cast<__gm__ CqContext*>(channel_entity->cqContextAddr);
    __gm__ CqContext* cq_ctx = &cq_contexts[ASCCOMM_URMA_DEFAULT_QP_IDX];
    __gm__ uint32_t* tail_addr = (__gm__ uint32_t*)cq_ctx->contextInfo.ubJfc.tailAddr;
    if constexpr (refresh_cache) {
        asc_dcci_single(tail_addr);
    }
    uint32_t cur_tail = *tail_addr;
    // The expected CQ index can wrap to zero with completions still pending.
    if (cur_tail == expect_idx) {
        return ASCCOMM_SUCCESS;
    }

    __gm__ SqContext* sq_contexts = reinterpret_cast<__gm__ SqContext*>(channel_entity->sqContextAddr);
    __gm__ SqContext* sq_ctx = &sq_contexts[ASCCOMM_URMA_DEFAULT_QP_IDX];
    __gm__ uint32_t* sq_tail_addr = (__gm__ uint32_t*)sq_ctx->contextInfo.ubJfs.tailAddr;
    if constexpr (refresh_cache) {
        asc_dcci_single(sq_tail_addr);
    }
    uint32_t sq_tail = *sq_tail_addr;
    uint32_t sq_depth = sq_ctx->contextInfo.ubJfs.sqDepth;

    uint64_t cq_base_addr = cq_ctx->contextInfo.ubJfc.scqVa;
    uint32_t cqe_size = cq_ctx->contextInfo.ubJfc.cqeSize;
    uint32_t cq_depth = cq_ctx->contextInfo.ubJfc.cqDepth;
    // Both depths are powers of two (see the owner-bit computation in asccomm_simt_batch_sqe_word0),
    // so the wrap arithmetic below uses masks instead of modulo. Depth is loop-invariant, so the
    // masks are computed once here.
    uint32_t cq_mask = cq_depth - 1U;
    uint32_t sq_mask = sq_depth - 1U;
    while (cur_tail != expect_idx) {
        // Read the CQE header as raw 32-bit words instead of through the bitfield struct. This
        // lets the compiler see the reads are contiguous and generate tighter code. owner sits at
        // bit 2 of word 0, status/substatus at bits 24/16, entry_idx in the low 16 bits of word 1.
        __gm__ uint32_t* cqe_words = (__gm__ uint32_t*)(cq_base_addr + cqe_size * (cur_tail & cq_mask));
        uint32_t valid_owner = (cur_tail / cq_depth) & 1U;
        uint32_t retry = 0U;
        if constexpr (refresh_cache) {
            asc_dcci_single(cqe_words);
        }
        while ((((cqe_words[0] >> 2U) & 1U) == valid_owner) && retry < ASCCOMM_SIMT_MAX_CQ_RETRY) {
            asc_threadfence();
            asc_dcci_single(cqe_words);
            ++retry;
        }
        if (retry >= ASCCOMM_SIMT_MAX_CQ_RETRY) {
            // No CQE arrived: the WQE was never consumed.
            return 0xFFU;
        }
        uint32_t cqe_head = cqe_words[0];
        uint32_t status = (cqe_head >> 24U) & 0xFFU;
        uint32_t sub_status = (cqe_head >> 16U) & 0xFFU;
        if (status != 0U || sub_status != 0U) {
            constexpr uint8_t status_shift = 8U;
            return (status << status_shift) | sub_status;
        }
        if constexpr (refresh_cache) {
            if (sq_depth == 0U) {
                return 0xFFU;
            }
        }
        uint32_t sq_tail_slot = sq_tail & sq_mask;
        uint32_t completed_slot = (cqe_words[1] & 0xFFFFU) & sq_mask;
        // The parentheses matter: & binds looser than +, so `x & sq_mask + 1U` would compute
        // `x & (sq_mask + 1U)` -- a single-bit test against sq_depth rather than a wrap-around
        // distance. The distance from the current tail slot to the completed slot, plus one for
        // the completed block itself, is how far the tail advances.
        sq_tail += ((completed_slot + sq_depth - sq_tail_slot) & sq_mask) + 1U;
        ++cur_tail;
    }

    *tail_addr = cur_tail;
    __gm__ uint32_t* cq_db_addr = (__gm__ uint32_t*)cq_ctx->contextInfo.ubJfc.dbVa;
    *cq_db_addr = cur_tail & 0xFFFFFFU;

    *sq_tail_addr = sq_tail;
    if constexpr (refresh_cache) {
        asc_threadfence();
        asc_dcci_single(tail_addr);
        asc_dcci_single(sq_tail_addr);
        asc_threadfence();
    }
    return ASCCOMM_SUCCESS;
}

template <typename post_desc, typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::batch_post_wqe(
    ubc_ctp_batch_handle& batch_handle, const post_desc& desc, const coop_group& group)
{
    __ubuf__ asccomm_simt_batch_static_context* context =
        reinterpret_cast<__ubuf__ asccomm_simt_batch_static_context*>(batch_handle.context);
    ASCCOMM_SIMT_DEBUG_TRAP_IF(context == nullptr, "SIMT URMA group batch_post failed with null batch context\n");
    return asccomm_simt_append_final_batch_wqe(context, batch_handle.group_rank, batch_handle.group_size, desc, group);
}

template <auto const& config, typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::write_nbi(
    ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* src, uint64_t len, const coop_group& group)
{
    return batch_post_wqe(
        batch_handle,
        asccomm_simt_data_desc<false, asccomm_urma_op_code::WRITE, config>{
            reinterpret_cast<__gm__ uint8_t*>(dst), reinterpret_cast<__gm__ uint8_t*>(src), len},
        group);
}

template <typename T, auto const& config, typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::write_value_nbi(
    ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, T value, const coop_group& group)
{
    return batch_post_wqe(
        batch_handle, asccomm_simt_inline_desc<T, false, config>{reinterpret_cast<__gm__ uint8_t*>(dst), value}, group);
}

// Read swaps dst/src relative to Write: src is the remote address, dst the local one.
template <auto const& config, typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::read_nbi(
    ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* src, uint64_t len, const coop_group& group)
{
    return batch_post_wqe(
        batch_handle,
        asccomm_simt_data_desc<false, asccomm_urma_op_code::READ, config>{
            reinterpret_cast<__gm__ uint8_t*>(src), reinterpret_cast<__gm__ uint8_t*>(dst), len},
        group);
}

template <auto const& config, typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::write_with_notify_nbi(
    ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* src, uint64_t len, __gm__ void* notify_addr,
    uint64_t notify_val, const coop_group& group)
{
    return batch_post_wqe(
        batch_handle,
        asccomm_simt_notify_desc<true, config>{
            reinterpret_cast<__gm__ uint8_t*>(dst), reinterpret_cast<__gm__ uint8_t*>(src), len,
            reinterpret_cast<__gm__ uint8_t*>(notify_addr), notify_val},
        group);
}

template <typename T, auto const& config, typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::atomic_faa_nbi(
    ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* fetch_addr, T add_val, const coop_group& group)
{
    return batch_post_wqe(
        batch_handle,
        asccomm_simt_atomic_desc<T, true, asccomm_urma_op_code::FAA, config>{
            reinterpret_cast<__gm__ uint8_t*>(dst), reinterpret_cast<__gm__ uint8_t*>(fetch_addr), add_val,
            static_cast<T>(0)},
        group);
}

template <typename T, auto const& config, typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::atomic_cas_nbi(
    ubc_ctp_batch_handle& batch_handle, __gm__ void* dst, __gm__ void* fetch_addr, T compare_val, T swap_val,
    const coop_group& group)
{
    return batch_post_wqe(
        batch_handle,
        asccomm_simt_atomic_desc<T, true, asccomm_urma_op_code::CAS, config>{
            reinterpret_cast<__gm__ uint8_t*>(dst), reinterpret_cast<__gm__ uint8_t*>(fetch_addr), swap_val,
            compare_val},
        group);
}

template <typename coop_group>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::batch_commit(
    ubc_ctp_batch_handle& batch_handle, const coop_group& group)
{
    const uint32_t rank = static_cast<uint32_t>(group.thread_rank());
    const uint32_t size = static_cast<uint32_t>(group.size());
    __ubuf__ asccomm_simt_batch_static_context* context =
        reinterpret_cast<__ubuf__ asccomm_simt_batch_static_context*>(batch_handle.context);
    ASCCOMM_SIMT_DEBUG_TRAP_IF(context == nullptr, "SIMT URMA group batch_commit failed with null batch context\n");
    // A successful append sets item_bb to the WQE width. A failed append leaves it unchanged.
    const bool has_pending_batch = context->item_bb != 0U;
    if (has_pending_batch) {
        // The NIC may fall back to SQ, so every producer must order its own SQ stores before DWQE.
        asc_threadfence();
    }
    // Finish reading item_bb and ordering SQ stores before publishing the head or reusing the batch.
    group.sync();
    if (!has_pending_batch) {
        return ASCCOMM_FAILED;
    }

    const bool is_last_lane = rank + 1U == size;
    if (is_last_lane) {
        auto head = reinterpret_cast<__gm__ uint64_t*>(context->head_addr);
        *head = context->reserved_head;
        asc_dcci_single(head);
        asc_threadfence();
        context->item_bb = 0U;
    }
    // Wait for the SQ head update before the first 16 lanes write the DWQE.
    group.sync();

    // Each of the first 16 lanes writes one word using the same warp store instruction.
    if (rank < ASCCOMM_SIMT_DWQE_LANES) {
        auto dwqe = reinterpret_cast<__gm__ uint64_t*>(context->dwqe_addr);
        asc_stcg(dwqe + rank, asccomm_simt_batch_publisher_words(context)[rank]);
        // Order this lane's DWQE store before the group can reuse the workspace.
        asc_threadfence();
    }
    group.sync();
    return ASCCOMM_SUCCESS;
}

template <bool refresh_cache, auto pipe>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::drain_channel(ChannelHandle channel)
{
    (void)pipe;
    __gm__ asccomm_simt_channel_entity* channel_entity = reinterpret_cast<__gm__ asccomm_simt_channel_entity*>(channel);
    __gm__ SqContext* sq_contexts = reinterpret_cast<__gm__ SqContext*>(channel_entity->sqContextAddr);
    __gm__ SqContext* sq_ctx = &sq_contexts[ASCCOMM_URMA_DEFAULT_QP_IDX];
    __gm__ uint64_t* head_addr = (__gm__ uint64_t*)sq_ctx->contextInfo.ubJfs.headAddr;

    // wqe_cnt counts only CQE-producing WQEs, so it is directly comparable with the CQ tail.
    if constexpr (refresh_cache) {
        asc_dcci_single(head_addr);
    }
    uint64_t head_val = *head_addr;
    uint32_t wqe_cnt = asccomm_simt_wqe_cnt(head_val);
    uint32_t poll_ret = poll_cq<refresh_cache>(channel, wqe_cnt);
    return poll_ret == ASCCOMM_SUCCESS ? ASCCOMM_SUCCESS : ASCCOMM_FAILED;
}

template <auto pipe>
__simt_callee__ inline int32_t asccomm_impl<COMM_PROTOCOL_UB_CTP>::drain(ubc_ctp_batch_handle& batch_handle)
{
    return drain_channel<true, pipe>(batch_handle.channel);
}

} // namespace asc::simt

#endif // IMPL_COMM_API_AICORE_ASCCOMM_IMPL_PLATFORM_V310_ASCCOMM_SIMT_URMA_H
#if defined(ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_SIMT_URMA_H)
#undef ASCCOMM_INCLUDE_INTERNAL_HEADERS
#undef ASCCOMM_UNDEF_INCLUDE_INTERNAL_HEADERS_ASCCOMM_SIMT_URMA_H
#endif
