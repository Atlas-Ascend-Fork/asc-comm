/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "kernel_operator.h"
#include "simt_api/asc_simt.h"

#include "asccomm/asccomm_simt.h"
#include "asccomm_work_queue/asccomm_work_queue.h"
#include "asccomm_work_queue/asccomm_work_queue_simt.h"

#include "simt_work_queue_common.h"

namespace {

using namespace simt_work_queue;

struct alignas(16) simt_work_queue_ub_layout {
    asc::asccomm_work_queue_info<asc::COMM_PROTOCOL_UB_CTP> work_queue_info;
    asc::asccomm_peer_entity<asc::COMM_PROTOCOL_UB_CTP> peer_info;
    alignas(16) uint64_t dwqe_stage[128U] = {};
};

__simt_callee__ __forceinline__ __ubuf__ simt_work_queue_ub_layout* get_simt_work_queue_ub_layout()
{
    return reinterpret_cast<__ubuf__ simt_work_queue_ub_layout*>(0);
}

template <bool multi_sge>
__simt_callee__ inline void simt_work_queue_warp_write_impl(
    uint64_t channel, uint32_t send_buf_idx, uint32_t recv_buf_idx,
    const asc::simt::asccomm_peer<asc::COMM_PROTOCOL_UB_CTP>& peer,
    asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>& work_queue)
{
    const asc::simt::asccomm_coop_warp warp{};
    __gm__ uint8_t* local_src = asc::simt::get_local_buffer_addr(channel, send_buf_idx);
    __gm__ uint8_t* remote_dst = asc::simt::get_remote_buffer_addr(channel, recv_buf_idx);
    if constexpr (multi_sge) {
        asc::simt::asccomm_sge sges[CONFIGURED_SGE_NUM] = {};
        for (uint32_t sge_idx = 0U; sge_idx < CONFIGURED_SGE_NUM; ++sge_idx) {
            sges[sge_idx].addr = reinterpret_cast<uint64_t>(local_src) + static_cast<uint64_t>(sge_idx) * SLOT_BYTES;
            sges[sge_idx].len = SLOT_BYTES;
        }
        work_queue.template write_nbi<CONFIGURED_SGE_NUM>(warp, peer, remote_dst, sges);
    } else {
        work_queue.template write_nbi(warp, peer, remote_dst, local_src, CONFIGURED_SGE_NUM * SLOT_BYTES);
    }
    work_queue.template drain<1000000>(warp);
}

__simt_callee__ inline void simt_work_queue_fetch(
    uint32_t mode, __gm__ uint8_t* local, __gm__ uint8_t* remote,
    const asc::simt::asccomm_peer<asc::COMM_PROTOCOL_UB_CTP>& peer, const asc::simt::asccomm_work_queue<>& queue)
{
    const asc::simt::asccomm_coop_warp warp{};
    constexpr uint64_t timeout = 1000000U;
    const uint32_t cq_begin = queue.get_cq_pi();
    if (mode == MODE_READ) {
        if (queue.read_nbi(warp, peer, local, remote, SLOT_BYTES) != 0 || queue.drain<timeout>(warp) != 0 ||
            queue.read_nbi(warp, peer, local + SLOT_BYTES, remote + SLOT_BYTES, SLOT_BYTES) != 0 ||
            queue.drain<timeout>(warp) != 0) {
            __asc_simt_vf::__trap();
            return;
        }
        if (queue.read_nbi<false>(warp, peer, local + 2U * SLOT_BYTES, remote + 2U * SLOT_BYTES, SLOT_BYTES) != 0 ||
            queue.read_nbi<false>(warp, peer, local + 3U * SLOT_BYTES, remote + 3U * SLOT_BYTES, SLOT_BYTES) != 0) {
            __asc_simt_vf::__trap();
            return;
        }
    } else {
        if (queue.atomic_faa_nbi(warp, peer, remote, local, FAA_ADD_U64) != 0 || queue.drain<timeout>(warp) != 0 ||
            queue.atomic_faa_nbi(warp, peer, remote + SLOT_BYTES, local + SLOT_BYTES, FAA_ADD_I64) != 0 ||
            queue.drain<timeout>(warp) != 0) {
            __asc_simt_vf::__trap();
            return;
        }
        if (queue.atomic_faa_nbi<uint32_t, false>(
                warp, peer, remote + 2U * SLOT_BYTES, local + 2U * SLOT_BYTES, FAA_ADD_U32) != 0 ||
            queue.atomic_faa_nbi<int32_t, false>(
                warp, peer, remote + 3U * SLOT_BYTES, local + 3U * SLOT_BYTES, FAA_ADD_I32) != 0) {
            __asc_simt_vf::__trap();
            return;
        }
    }
    // The immediate requests are drained. The deferred batch requests one tail CQE when published.
    if (queue.get_cq_pi() != cq_begin + 2U || queue.get_cq_ci() != cq_begin + 2U) {
        __asc_simt_vf::__trap();
        return;
    }
    queue.ring_doorbell(warp);
    if (queue.get_cq_pi() != cq_begin + 3U || queue.drain<timeout>(warp) != 0 || queue.get_cq_ci() != cq_begin + 3U) {
        __asc_simt_vf::__trap();
    }
}

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_vf(
    uint64_t channel, __gm__ void* work_queue_ptr_table, uint32_t send_buf_idx, uint32_t recv_buf_idx,
    uint32_t iterations, uint32_t mode)
{
    const asc::simt::asccomm_coop_warp warp{};
    auto* ub_layout = get_simt_work_queue_ub_layout();
    auto* channels = reinterpret_cast<__gm__ uint8_t*>(work_queue_ptr_table);
    if (warp.thread_rank() == 0) {
        asc::simt::asccomm_peer<asc::COMM_PROTOCOL_UB_CTP> peer(&ub_layout->peer_info, channels, 0);
        asc::simt::asccomm_work_queue<> queue(
            &ub_layout->work_queue_info, reinterpret_cast<__ubuf__ uint8_t*>(ub_layout->dwqe_stage), channels, 0);
    }
    warp.sync();
    asc::simt::asccomm_peer<asc::COMM_PROTOCOL_UB_CTP> peer(&ub_layout->peer_info);
    asc::simt::asccomm_work_queue<> queue(
        &ub_layout->work_queue_info, reinterpret_cast<__ubuf__ uint8_t*>(ub_layout->dwqe_stage));

    for (uint32_t i = 0U; i < iterations; ++i) {
        if (mode == MODE_WRITE) {
            simt_work_queue_warp_write_impl<false>(channel, send_buf_idx, recv_buf_idx, peer, queue);
        } else if (mode == MODE_WRITE_SGE) {
            simt_work_queue_warp_write_impl<true>(channel, send_buf_idx, recv_buf_idx, peer, queue);
        } else {
            simt_work_queue_fetch(
                mode, asc::simt::get_local_buffer_addr(channel, send_buf_idx),
                asc::simt::get_remote_buffer_addr(channel, recv_buf_idx), peer, queue);
        }
    }
}

} // namespace

extern "C" __global__ __vector__ void simt_work_queue_kernel(
    uint64_t channel, __gm__ void* work_queue_ptr_table, uint32_t send_buf_idx, uint32_t recv_buf_idx,
    uint32_t iterations, uint32_t mode)
{
    asc_vf_call<simt_work_queue_vf>(
        dim3(32), channel, work_queue_ptr_table, send_buf_idx, recv_buf_idx, iterations, mode);
}

void launch_simt_work_queue(
    void* stream, uint64_t channel, void* work_queue_ptr_table, uint32_t send_buf_idx, uint32_t recv_buf_idx,
    uint32_t mode, uint32_t iterations)
{
    simt_work_queue_kernel<<<1, 0, stream>>>(
        channel, work_queue_ptr_table, send_buf_idx, recv_buf_idx, iterations, mode);
}
