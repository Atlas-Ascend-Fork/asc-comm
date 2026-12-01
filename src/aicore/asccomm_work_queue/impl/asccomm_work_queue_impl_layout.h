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

namespace asc {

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
    uint64_t sq_base_addr;         // SQ base address in device memory.
    uint64_t sq_head_addr;         // Address of the packed 64-bit SQ head in GM.
    uint64_t completion_tail_addr; // Address of the 32-bit SQ completion tail published by the hardware.
    uint64_t sq_doorbell_addr;     // SQ doorbell address.
    uint64_t cq_base_addr;         // CQ base address in device memory.
    uint64_t cq_tail_addr;         // Address of the 32-bit CQ tail.
    uint64_t cq_doorbell_addr;     // CQ doorbell address.
    uint64_t packed_head;          // Producer state mirroring the GM SQ head: low 32 bits are the head
                                   // in WQEBBs, high 32 bits the expected CQE count. Kept packed so
                                   // publishing is a single 64-bit store.
    uint32_t num_wqebb_bytes;      // WQEBB size in bytes.
    uint32_t num_cqe_bytes;        // CQE size in bytes.
    uint32_t sq_depth;             // SQ depth in WQEBBs.
    uint32_t cq_depth;             // CQ depth in CQEs.
};

static_assert(sizeof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>) == 80U, "UB_CTP work-queue info must be 80 bytes");
static_assert(
    offsetof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>, packed_head) == 56U,
    "SIMT/SIMD packed head offset mismatch");
static_assert(
    offsetof(asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>, num_wqebb_bytes) == 64U,
    "UB_CTP work-queue scalar fields offset mismatch");

} // namespace asc

#endif // IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_ASCCOMM_WORK_QUEUE_IMPL_LAYOUT_H
