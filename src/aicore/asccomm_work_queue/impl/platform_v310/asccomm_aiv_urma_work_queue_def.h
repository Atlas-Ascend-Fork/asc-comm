/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_AIV_URMA_WORK_QUEUE_DEF_H
#define IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_AIV_URMA_WORK_QUEUE_DEF_H

namespace asc {

namespace detail {

// Number of WQEBBs occupied by a WQE whose payload fits the first WQEBB (write/write_value/read/read_reduce).
constexpr uint32_t num_wqebbs_standard = 1U;
// Number of WQEBBs occupied by a WQE carrying an extra payload WQEBB (e.g., the notify ctx of
// write_with_notify, the operand of atomic ops).
constexpr uint32_t num_wqebbs_extended = 2U;

} // namespace detail

template <CommProtocol comm_protocol>
class asccomm_work_queue_impl;

template <>
class asccomm_work_queue_impl<COMM_PROTOCOL_UB_CTP> {
public:
    using work_queue = asccomm_work_queue_info<COMM_PROTOCOL_UB_CTP>;

    __aicore__ inline asccomm_work_queue_impl(__ubuf__ work_queue* wq_buff, GM_ADDR channels, uint32_t channel_idx);

    __aicore__ inline __ubuf__ work_queue* get_wq_buff() const { return jetty_info; }
    __aicore__ inline void set_wq_buff(__ubuf__ work_queue* buffer)
    {
        jetty_info = buffer;
        valid = buffer != nullptr;
    }

    __aicore__ inline __ubuf__ uint8_t* get_wqe_buff() const { return ubuf_wqe; }
    __aicore__ inline void set_wqe_buff(__ubuf__ uint8_t* buffer, event_t event_id)
    {
        ubuf_wqe = buffer;
        sync_event_id = event_id;
    }

    // Submit the WQE already staged in ubuf_wqe: check CQ pressure, advance the head, copy, optionally publish and drain.
    template <bool do_commit, asccomm_urma_op_code op_code, auto const& config, typename T = uint8_t>
    __aicore__ inline int32_t post_send(
        const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR remote_addr, GM_ADDR local_addr, uint64_t num_bytes,
        GM_ADDR notify_addr = nullptr, T value = {}, uint32_t reduce_data_type = 0U, uint32_t reduce_opcode = 0U);

    template <uint64_t timeout_cycles>
    __aicore__ inline int32_t drain();

    __aicore__ inline void advance_sq(uint32_t num_wqebbs);

    __aicore__ inline void ring_doorbell();

    template <auto const& config>
    __aicore__ inline void write_nop_nbi(uint32_t sq_pi);

    __aicore__ inline void ring_doorbell(uint32_t end_sq_pi, uint32_t num_cqe);

    __aicore__ inline uint32_t get_sq_pi() const;
    __aicore__ inline uint32_t get_sq_ci() const;
    __aicore__ inline uint32_t get_sq_depth() const;
    __aicore__ inline uint32_t get_cq_pi() const;
    __aicore__ inline uint32_t get_cq_ci() const;
    __aicore__ inline uint32_t get_cq_depth() const;

private:
    __aicore__ inline bool ready();

    template <asccomm_urma_op_code op_code, auto const& config, typename T = uint8_t>
    __aicore__ inline void build_sqe(
        const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR remote_addr, GM_ADDR local_addr, uint64_t num_bytes,
        GM_ADDR notify_addr = nullptr, T value = {}, uint32_t reduce_data_type = 0U, uint32_t reduce_opcode = 0U);

    template <asccomm_urma_op_code op_code, auto const& config, typename T>
    __aicore__ inline void fill_sqe_header(
        const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR remote_addr, uint32_t reduce_data_type,
        uint32_t reduce_opcode, GM_ADDR notify_addr, T value);

    __aicore__ inline void fill_notify_ctx(
        __ubuf__ uint64_t* ctx_words, const asccomm_peer<COMM_PROTOCOL_UB_CTP>& peer, GM_ADDR notify_addr,
        uint64_t notify_value);

    __aicore__ inline void copy_wqe_to_sq_nbi(
        uint32_t current_head, uint32_t num_wqebbs, uint32_t sq_depth, uint32_t wqebb_bytes, uint64_t sq_base);

    // Publish an already-advanced head; post_send computes it from the prefetched descriptor.
    __aicore__ inline void advance_sq(uint32_t new_head, uint64_t sq_head_addr);

    template <uint64_t timeout_cycles>
    __aicore__ inline int32_t poll_cq(uint32_t expected_tail);

    template <uint64_t timeout_cycles>
    __aicore__ inline int32_t poll_cq_when_sq_overflow();

    __ubuf__ work_queue* jetty_info = nullptr;
    __ubuf__ uint8_t* ubuf_wqe = nullptr;
    event_t sync_event_id = EVENT_ID0;
    bool valid = false;
};

} // namespace asc

#endif // IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_PLATFORM_V310_ASCCOMM_AIV_URMA_WORK_QUEUE_DEF_H
