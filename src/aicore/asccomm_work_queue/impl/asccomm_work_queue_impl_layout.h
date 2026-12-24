/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_ASCCOMM_WORK_QUEUE_IMPL_LAYOUT_H
#define IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_ASCCOMM_WORK_QUEUE_IMPL_LAYOUT_H

#include <cstddef>
#include <type_traits>

namespace asc {

namespace detail {
// Only operations with an implemented URMA layout participate in size overloads.
// READ reduction reuses the READ layout; WRITE reduction reuses WRITE plus UDF bits.
template <asccomm_urma_op_code op>
inline constexpr bool is_work_queue_sge_op =
    op == asccomm_urma_op_code::WRITE || op == asccomm_urma_op_code::READ ||
    op == asccomm_urma_op_code::WRITE_WITH_NOTIFY || op == asccomm_urma_op_code::WRITE_WITH_REDUCE;

template <asccomm_urma_op_code op>
inline constexpr bool is_work_queue_fixed_op =
    op == asccomm_urma_op_code::FAA || op == asccomm_urma_op_code::CAS || op == asccomm_urma_op_code::NOP;
} // namespace detail

// The primary templates are declared by the public asccomm_work_queue.h before this internal
// layout header is included. Keep this header focused on the protocol-specific layouts.

template <>
struct alignas(8) asccomm_peer_entity<COMM_PROTOCOL_UB_CTP> {
    // Packed to match the SQE wire layout so building a WQE header is a single 64-bit read:
    // tpId in bits [23:0], num_sges in bits [31:24] (filled per-post, not stored here) and
    // remoteTokenId in bits [51:32].
    uint64_t tp_id_num_sges_remote_token_id;
    uint64_t remote_eid[2];
    uint64_t remote_token_value_udf;
    uint64_t remote_base_addr;
    uint64_t remote_buffer_size;
};

static_assert(sizeof(asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>) == 48U, "UB_CTP peer entity must be 48 bytes");
static_assert(
    offsetof(asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>, remote_eid) == sizeof(uint64_t),
    "unexpected UB_CTP peer entity layout");
static_assert(
    offsetof(asccomm_peer_entity<COMM_PROTOCOL_UB_CTP>, remote_token_value_udf) == 3U * sizeof(uint64_t),
    "unexpected UB_CTP peer entity layout");

// Protocol-specific work-queue metadata. Like the peer descriptor, this layout is shared by the
// AIV and SIMT implementations and is allocated by callers in UB.
template <>
struct alignas(8) asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP> {
    uint64_t sq_base_addr;     // SQ base address in device memory.
    uint64_t sq_head_addr;     // Address of the packed 64-bit SQ head in GM.
    uint64_t sq_tail_addr;     // Address of the cumulative 32-bit count of WQEBBs reclaimed by CQ polling.
    uint64_t sq_doorbell_addr; // SQ doorbell address.
    uint64_t cq_base_addr;     // CQ base address in device memory.
    uint64_t cq_tail_addr;     // Address of the 32-bit CQ tail.
    uint64_t cq_doorbell_addr; // CQ doorbell address.
    // UB mirror of the GM producer state; both counters accumulate across batches.
    union {
        struct {
            uint32_t sq_head;          // SQ producer position in WQEBBs, modulo 2^32.
            uint32_t expected_cq_head; // Expected cumulative CQ producer position after requested completions.
        };
        uint64_t packed_head; // Publish both counters with one 64-bit store.
    };
    uint32_t num_wqebb_bytes;     // WQEBB size in bytes.
    uint32_t num_cqe_bytes;       // CQE size in bytes.
    uint32_t sq_depth;            // SQ depth in WQEBBs.
    uint32_t cq_depth;            // CQ depth in CQEs.
    uint32_t sq_tail;             // WQEBBs reclaimed by the consumer of this shared UB descriptor.
    uint32_t cq_tail;             // CQEs consumed by that same consumer.
    uint64_t channel_addr;        // Resolve the padding peer after set_wq_buff, including a SIMT-initialized queue.
    uint32_t pending_tail_wqebbs; // Finalized SIMT tail, cleared by either SIMD or SIMT publication.
};

static_assert(
    sizeof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>) == 104U, "UB_CTP work-queue info must be 104 bytes");
static_assert(
    offsetof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>, packed_head) == 56U,
    "SIMT/SIMD packed head offset mismatch");
static_assert(
    offsetof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>, sq_head) == 56U &&
        offsetof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>, expected_cq_head) == 60U,
    "packed producer counters must retain low/high 32-bit offsets");
static_assert(
    offsetof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>, num_wqebb_bytes) == 64U,
    "UB_CTP work-queue scalar fields offset mismatch");

} // namespace asc

#endif // IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_ASCCOMM_WORK_QUEUE_IMPL_LAYOUT_H
