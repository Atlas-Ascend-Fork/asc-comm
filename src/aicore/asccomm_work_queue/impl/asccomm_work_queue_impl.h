/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_ASCCOMM_WORK_QUEUE_IMPL_H
#define IMPL_COMM_API_AICORE_ASCCOMM_WORK_QUEUE_IMPL_ASCCOMM_WORK_QUEUE_IMPL_H

#if defined(__NPU_ARCH__) && (__NPU_ARCH__ == 3510 || __NPU_ARCH__ == 9201 || __NPU_ARCH__ == 9202)
#include "platform_v310/asccomm_aiv_urma_work_queue.h"
#endif

namespace asc {

template <CommProtocol comm_protocol>
__aicore__ inline uint32_t asccomm_work_queue<comm_protocol>::get_sq_pi() const
{
    return impl.get_sq_pi();
}

template <CommProtocol comm_protocol>
__aicore__ inline uint32_t asccomm_work_queue<comm_protocol>::get_sq_ci() const
{
    return impl.get_sq_ci();
}

template <CommProtocol comm_protocol>
__aicore__ inline uint32_t asccomm_work_queue<comm_protocol>::get_sq_depth() const
{
    return impl.get_sq_depth();
}

template <CommProtocol comm_protocol>
__aicore__ inline uint32_t asccomm_work_queue<comm_protocol>::get_cq_pi() const
{
    return impl.get_cq_pi();
}

template <CommProtocol comm_protocol>
__aicore__ inline uint32_t asccomm_work_queue<comm_protocol>::get_cq_ci() const
{
    return impl.get_cq_ci();
}

template <CommProtocol comm_protocol>
__aicore__ inline uint32_t asccomm_work_queue<comm_protocol>::get_cq_depth() const
{
    return impl.get_cq_depth();
}

template <CommProtocol comm_protocol>
__aicore__ inline asccomm_work_queue<comm_protocol>::asccomm_work_queue(
    __ubuf__ work_queue* wq_buff, GM_ADDR channels, uint32_t channel_idx)
    : impl(wq_buff, channels, channel_idx)
{}

template <CommProtocol comm_protocol>
__aicore__ inline __ubuf__ typename asccomm_work_queue<comm_protocol>::work_queue*
asccomm_work_queue<comm_protocol>::get_wq_buff() const
{
    return impl.get_wq_buff();
}

template <CommProtocol comm_protocol>
__aicore__ inline void asccomm_work_queue<comm_protocol>::set_wq_buff(__ubuf__ work_queue* buffer)
{
    impl.set_wq_buff(buffer);
}

template <CommProtocol comm_protocol>
__aicore__ inline __ubuf__ uint8_t* asccomm_work_queue<comm_protocol>::get_wqe_buff() const
{
    return impl.get_wqe_buff();
}

template <CommProtocol comm_protocol>
__aicore__ inline void asccomm_work_queue<comm_protocol>::set_wqe_buff(__ubuf__ uint8_t* buffer, event_t event_id)
{
    impl.set_wqe_buff(buffer, event_id);
}

template <CommProtocol comm_protocol>
template <bool do_commit, auto const& config>
__aicore__ inline int32_t asccomm_work_queue<comm_protocol>::write_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes)
{
    static_assert(asccomm_config_inline_en(config) == 0, "SGE writes require inline_en=0");
    return impl.template post_send<do_commit, asccomm_urma_op_code::WRITE, config>(peer, dst_addr, src_addr, num_bytes);
}

template <CommProtocol comm_protocol>
template <typename T, bool do_commit, auto const& config>
__aicore__ inline int32_t asccomm_work_queue<comm_protocol>::write_value_nbi(
    const peer_info& peer, GM_ADDR dst_addr, T value)
{
    static_assert(
        sizeof(T) <= detail::num_wqebbs_standard * 64U - sizeof(asccomm_urma_sqe_ctx),
        "write_value value is too large for one WQEBB");
    static_assert(asccomm_config_inline_en(config) == 1, "value writes require inline_en=1");
    return impl.template post_send<do_commit, asccomm_urma_op_code::WRITE, config, T>(
        peer, dst_addr, dst_addr, sizeof(T), nullptr, value);
}

template <CommProtocol comm_protocol>
template <bool do_commit, auto const& config>
__aicore__ inline int32_t asccomm_work_queue<comm_protocol>::write_with_notify_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes, GM_ADDR notify_addr,
    uint64_t notify_value)
{
    static_assert(asccomm_config_inline_en(config) == 0, "SGE writes require inline_en=0");
    return impl.template post_send<do_commit, asccomm_urma_op_code::WRITE_WITH_NOTIFY, config, uint64_t>(
        peer, dst_addr, src_addr, num_bytes, notify_addr, notify_value);
}

template <CommProtocol comm_protocol>
template <bool do_commit, auto const& config>
__aicore__ inline int32_t asccomm_work_queue<comm_protocol>::read_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t num_bytes)
{
    static_assert(asccomm_config_inline_en(config) == 0, "SGE reads require inline_en=0");
    return impl.template post_send<do_commit, asccomm_urma_op_code::READ, config>(peer, src_addr, dst_addr, num_bytes);
}

template <CommProtocol comm_protocol>
template <typename T, asccomm_reduce_op reduce_op, bool do_commit, auto const& config>
__aicore__ inline int32_t asccomm_work_queue<comm_protocol>::read_reduce_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t count)
{
    static_assert(asccomm_config_inline_en(config) == 0, "SGE reads require inline_en=0");
    constexpr uint32_t reduce_data_type = asccomm_urma_reduce_data_type<T>();
    static_assert(
        reduce_data_type != ASCCOMM_JETTY_INVALID_REDUCE_DATA_TYPE,
        "read_reduce_nbi only supports int8_t, int16_t, int32_t, uint32_t, half, float and bfloat16_t");
    static_assert(
        reduce_op == asccomm_reduce_op::MAX || reduce_op == asccomm_reduce_op::MIN ||
            reduce_op == asccomm_reduce_op::SUM,
        "read_reduce_nbi only supports MAX, MIN and SUM");
    ASCCOMM_DEBUG_TRAP_IF(
        count > ASCCOMM_URMA_MAX_TRANSFER_BYTES / sizeof(T),
        "asccomm_work_queue read_reduce count is larger than the 256MB element limit\n");
    return impl.template post_send<do_commit, asccomm_urma_op_code::READ_WITH_REDUCE, config>(
        peer, src_addr, dst_addr, count * sizeof(T), nullptr, {}, reduce_data_type, static_cast<uint32_t>(reduce_op));
}

template <CommProtocol comm_protocol>
template <typename T, asccomm_reduce_op reduce_op, bool do_commit, auto const& config>
__aicore__ inline int32_t asccomm_work_queue<comm_protocol>::write_reduce_nbi(
    const peer_info& peer, GM_ADDR dst_addr, GM_ADDR src_addr, uint64_t count)
{
    static_assert(asccomm_config_inline_en(config) == 0, "SGE writes require inline_en=0");
    constexpr uint32_t reduce_data_type = asccomm_urma_reduce_data_type<T>();
    static_assert(
        reduce_data_type != ASCCOMM_JETTY_INVALID_REDUCE_DATA_TYPE,
        "write_reduce_nbi only supports int8_t, int16_t, int32_t, uint32_t, half, float and bfloat16_t");
    static_assert(
        reduce_op == asccomm_reduce_op::MAX || reduce_op == asccomm_reduce_op::MIN ||
            reduce_op == asccomm_reduce_op::SUM,
        "write_reduce_nbi only supports MAX, MIN and SUM");
    ASCCOMM_DEBUG_TRAP_IF(
        count > ASCCOMM_URMA_MAX_TRANSFER_BYTES / sizeof(T),
        "asccomm_work_queue write_reduce count is larger than the 256MB element limit\n");
    return impl.template post_send<do_commit, asccomm_urma_op_code::WRITE_WITH_REDUCE, config>(
        peer, dst_addr, src_addr, count * sizeof(T), nullptr, {}, reduce_data_type, static_cast<uint32_t>(reduce_op));
}

template <CommProtocol comm_protocol>
template <uint64_t timeout_cycles>
__aicore__ inline int32_t asccomm_work_queue<comm_protocol>::drain()
{
    return impl.template drain<timeout_cycles>();
}

template <CommProtocol comm_protocol>
__aicore__ inline void asccomm_work_queue<comm_protocol>::ring_doorbell()
{
    impl.ring_doorbell();
}

template <CommProtocol comm_protocol>
template <auto const& config>
__aicore__ inline void asccomm_work_queue<comm_protocol>::write_nop_nbi(uint32_t sq_pi)
{
    impl.template write_nop_nbi<config>(sq_pi);
}

template <CommProtocol comm_protocol>
__aicore__ inline void asccomm_work_queue<comm_protocol>::ring_doorbell(uint32_t end_sq_pi, uint32_t num_cqe)
{
    impl.ring_doorbell(end_sq_pi, num_cqe);
}

} // namespace asc

#endif
