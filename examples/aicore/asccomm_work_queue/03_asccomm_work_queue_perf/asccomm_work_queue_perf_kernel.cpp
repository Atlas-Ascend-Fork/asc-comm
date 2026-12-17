/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License");
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file asccomm_work_queue_perf_kernel.cpp
 * \brief Device side of the Jetty work-queue performance example.
 */

#include "kernel_operator.h"
#include "asccomm_work_queue/asccomm_work_queue.h"

#include "asccomm_work_queue_perf_def.h"

namespace asccomm_work_queue_perf_example {

// MODE_* 同时是 timing 第一维槽位（与 def.h 的 API_*_IDX 同值），
// static_assert 编译期钉死这个 ABI。
enum test_api : int32_t {
    MODE_WRITE = 0,  // write_nbi
    MODE_READ = 1,   // read_nbi
    MODE_NOTIFY = 2, // write_with_notify_nbi
    MODE_VALUE = 3   // write_value_nbi
};

static_assert(
    MODE_WRITE == static_cast<int32_t>(API_WRITE_IDX) && MODE_READ == static_cast<int32_t>(API_READ_IDX) &&
        MODE_VALUE == static_cast<int32_t>(API_VALUE_IDX) && MODE_NOTIFY == static_cast<int32_t>(API_NOTIFY_IDX),
    "MODE_* values must match API_*_IDX timing slots");

constexpr int64_t CQE_POLL_TIMEOUT_CYCLES = 1000000000;

class kernel_asccomm_work_queue_perf {
    using work_queue = asc::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
    using peer_info = work_queue::peer_info;
    using peer_entity = peer_info::peer_entity;
    using work_queue_info = work_queue::work_queue;

public:
    __aicore__ inline void init(GM_ADDR context)
    {
        this->context = reinterpret_cast<__gm__ kernel_context*>(context);
        this->local_base = reinterpret_cast<GM_ADDR>(this->context->local_buffer_addr);
        this->remote_base = reinterpret_cast<GM_ADDR>(this->context->remote_buffer_addr);
    }

    __aicore__ inline void process()
    {
        context->result = KERNEL_SUCCESS;
        const uint32_t rounds = context->rounds;
        const uint32_t api_mask = context->api_mask;
        const uint32_t metric_mask = context->metric_mask;
        const uint32_t value_bytes = context->value_bytes;
        const uint64_t len = context->msg_bytes;

        // 一次 launch 依次测选中的接口 × 提交方式；每个接口各自构造 peer / work queue。
        // write_value 只允许单独跑（参数解析阶段保证），与 write/notify 互斥。
        // commit / mode / value_t 都是模板参数：commit 由 host 指定（单次运行只选一种），
        // 这里按运行时值一次分派到编译期路径（对齐 channel 12 号性能样例）。
        const bool commit = context->commit_final == 0U;
        if ((api_mask & API_WRITE) != 0U) {
            if (commit ? !run_api<true, MODE_WRITE, uint64_t>(rounds, metric_mask, len) :
                         !run_api<false, MODE_WRITE, uint64_t>(rounds, metric_mask, len)) {
                return;
            }
        }
        if ((api_mask & API_READ) != 0U) {
            if (commit ? !run_api<true, MODE_READ, uint64_t>(rounds, metric_mask, len) :
                         !run_api<false, MODE_READ, uint64_t>(rounds, metric_mask, len)) {
                return;
            }
        }
        if ((api_mask & API_NOTIFY) != 0U) {
            if (commit ? !run_api<true, MODE_NOTIFY, uint64_t>(rounds, metric_mask, len) :
                         !run_api<false, MODE_NOTIFY, uint64_t>(rounds, metric_mask, len)) {
                return;
            }
        }
        if ((api_mask & API_VALUE) != 0U) {
            if (commit ? !run_value<true>(rounds, metric_mask, value_bytes) :
                         !run_value<false>(rounds, metric_mask, value_bytes)) {
                return;
            }
        }
    }

private:
    // write_value 的宽度分派：value_bytes 由 host 逐次 launch 指定，这里展开成 5 个模板实例。
    template <bool commit>
    __aicore__ inline bool run_value(uint32_t rounds, uint32_t metric_mask, uint32_t value_bytes)
    {
        switch (value_bytes) {
            case 1U:
                return run_api<commit, MODE_VALUE, uint8_t>(rounds, metric_mask, 0U);
            case 2U:
                return run_api<commit, MODE_VALUE, uint16_t>(rounds, metric_mask, 0U);
            case 4U:
                return run_api<commit, MODE_VALUE, uint32_t>(rounds, metric_mask, 0U);
            case 8U:
                return run_api<commit, MODE_VALUE, uint64_t>(rounds, metric_mask, 0U);
            default:
                return run_api<commit, MODE_VALUE, __uint128_t>(rounds, metric_mask, 0U);
        }
    }

    // write_value 的内联值：窄宽度取 VALUE_MAGIC 的低 N 字节，16B 用编译器内置 __uint128_t
    // （与 J4 一致），低 / 高 64 位各承载一个 magic，便于 host 侧分段校验。
    template <typename value_t>
    __aicore__ inline value_t value_word()
    {
        if constexpr (sizeof(value_t) == 16U) {
            return (static_cast<__uint128_t>(VALUE_MAGIC_HI) << 64U) | static_cast<__uint128_t>(VALUE_MAGIC);
        } else {
            return static_cast<value_t>(VALUE_MAGIC);
        }
    }

    // 一个接口的完整测试：mode / commit 都是模板参数，编译期分派（对齐 channel 12 号性能样例）。
    // write_value 的 value_t 由外层模板决定（uint64_t / __uint128_t），其余接口固定 uint64_t 占位。
    template <bool commit, int mode, typename value_t = uint64_t>
    __aicore__ inline int32_t post(
        work_queue& wq, const peer_info& peer, uint64_t len, GM_ADDR remote_addr, GM_ADDR flag_addr)
    {
        if constexpr (mode == MODE_WRITE) {
            if constexpr (commit) {
                return wq.template write_nbi(peer, remote_addr, local_base, len);
            } else {
                return wq.template write_nbi<false>(peer, remote_addr, local_base, len);
            }
        } else if constexpr (mode == MODE_READ) {
            // read 的方向与 write 相反：remote_addr 是对端 source 区，本地落点固定在 READ_BASE。
            if constexpr (commit) {
                return wq.template read_nbi(peer, local_base + READ_BASE, remote_addr, len);
            } else {
                return wq.template read_nbi<false>(peer, local_base + READ_BASE, remote_addr, len);
            }
        } else if constexpr (mode == MODE_VALUE) {
            if constexpr (commit) {
                return wq.template write_value_nbi<value_t>(peer, remote_addr, value_word<value_t>());
            } else {
                return wq.template write_value_nbi<value_t, false>(peer, remote_addr, value_word<value_t>());
            }
        } else {
            if constexpr (commit) {
                return wq.template write_with_notify_nbi(
                    peer, remote_addr, local_base, len, flag_addr, NOTIFY_VAL_BASE);
            } else {
                return wq.template write_with_notify_nbi<false>(
                    peer, remote_addr, local_base, len, flag_addr, NOTIFY_VAL_BASE);
            }
        }
    }

    // 一个接口的完整测试：构造 peer / work queue → warmup → lat → bw。
    // commit / mode / value_t 都是模板参数；write_value 的 value_t 决定写入宽度，len 不参与。
    template <bool commit, int mode, typename value_t = uint64_t>
    __aicore__ inline bool run_api(uint32_t rounds, uint32_t metric_mask, uint64_t len)
    {
        // write/value/notify 的落点在 send 对端；read 的源在 recv 对端（ring 下两者不同）。
        GM_ADDR remote_addr = remote_base;
        uint32_t channel_idx = context->send_channel_idx;
        if constexpr (mode == MODE_VALUE) {
            remote_addr += VALUE_BASE;
        } else if constexpr (mode == MODE_READ) {
            remote_addr = reinterpret_cast<GM_ADDR>(context->recv_remote_buffer_addr) + SOURCE_BASE;
            channel_idx = context->recv_channel_idx;
        } else if constexpr (mode == MODE_WRITE) {
            remote_addr += WRITE_BASE;
        } else {
            remote_addr += NOTIFY_BASE;
        }
        GM_ADDR flag_addr = 0;
        if constexpr (mode == MODE_NOTIFY) {
            flag_addr = remote_base + FLAG_BASE;
        }

        __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
        __ubuf__ uint8_t work_queue_buf[sizeof(work_queue_info)];
        __ubuf__ uint8_t wqe_buf[128U];
        auto peer_entity_ptr = reinterpret_cast<__ubuf__ peer_entity*>(peer_buf);
        auto work_queue_info_ptr = reinterpret_cast<__ubuf__ work_queue_info*>(work_queue_buf);
        GM_ADDR jetty_table = reinterpret_cast<GM_ADDR>(context->jetty_table);

        const peer_info peer(peer_entity_ptr, jetty_table, channel_idx);
        work_queue wq(work_queue_info_ptr, jetty_table, channel_idx);
        wq.set_wqe_buff(wqe_buf, EVENT_ID0);

        // final 模式整批不敲门铃，CQE 在 drain 前不会回收；post_send 在 outstanding 达到 cq_depth 时
        // 会等待本批 CQE，而设备尚未收到门铃，最终 trap。进入计时前按 SQ/CQ 容量校验 rounds。
        // write_with_notify 携带 notify ctx，每条占 2 个 WQEBB，其余接口占 1 个。
        if constexpr (!commit) {
            const uint32_t wqebbs_per_req = (mode == MODE_NOTIFY) ? 2U : 1U;
            const uint32_t cap_by_sq = wq.get_sq_depth() / wqebbs_per_req;
            const uint32_t queue_cap = cap_by_sq < wq.get_cq_depth() ? cap_by_sq : wq.get_cq_depth();
            if (rounds > queue_cap) {
                context->result = KERNEL_ROUNDS_EXCEED_QUEUE;
                context->timing[mode][WARMUP_METRIC_INDEX] = queue_cap;
                return false;
            }
        }

        const uint32_t warmups = rounds < WARMUPS ? rounds : WARMUPS;
        if (!warmup<commit, mode, value_t>(wq, peer, warmups, len, remote_addr, flag_addr)) {
            return false;
        }
        if ((metric_mask & METRIC_LAT) != 0U &&
            !run_latency<commit, mode, value_t>(wq, peer, rounds, len, remote_addr, flag_addr)) {
            return false;
        }
        if ((metric_mask & METRIC_BW) != 0U &&
            !run_bandwidth<commit, mode, value_t>(wq, peer, rounds, len, remote_addr, flag_addr)) {
            return false;
        }
        return true;
    }

    // warmup 固定走 inline 提交，不受 final 的 SQ 深度约束。
    template <bool commit, int mode, typename value_t>
    __aicore__ inline bool warmup(
        work_queue& wq, const peer_info& peer, uint32_t warmups, uint64_t len, GM_ADDR remote_addr, GM_ADDR flag_addr)
    {
        for (uint32_t i = 0; i < warmups; ++i) {
            const int32_t ret = post<true, mode, value_t>(wq, peer, len, remote_addr, flag_addr);
            if (ret != asc::ASCCOMM_SUCCESS) {
                context->result = KERNEL_WARMUP_FAILED;
                context->timing[mode][WARMUP_METRIC_INDEX] = static_cast<uint64_t>(ret);
                return false;
            }
        }
        const int32_t ret = wq.template drain<CQE_POLL_TIMEOUT_CYCLES>();
        context->drain_ret = static_cast<uint32_t>(ret);
        if (ret != asc::ASCCOMM_SUCCESS) {
            context->result = KERNEL_WARMUP_FAILED;
            context->timing[mode][WARMUP_METRIC_INDEX] = static_cast<uint64_t>(ret);
            return false;
        }
        return true;
    }

    // 时延档：计时段内只提交，ring 与 drain 都在计时段外（对齐 channel 12 号）。
    template <bool commit, int mode, typename value_t>
    __aicore__ inline bool run_latency(
        work_queue& wq, const peer_info& peer, uint32_t rounds, uint64_t len, GM_ADDR remote_addr, GM_ADDR flag_addr)
    {
        int32_t ret_post = asc::ASCCOMM_SUCCESS;
        AscendC::PipeBarrier<PIPE_ALL>();
        const uint64_t t0 = AscendC::GetSystemCycle();
        for (uint32_t i = 0; i < rounds; ++i) {
            ret_post = post<commit, mode, value_t>(wq, peer, len, remote_addr, flag_addr);
        }
        AscendC::PipeBarrier<PIPE_ALL>();
        const uint64_t t1 = AscendC::GetSystemCycle();
        // 计时段结束（以下出窗）
        if (ret_post != asc::ASCCOMM_SUCCESS) {
            context->result = KERNEL_LAT_POST_FAILED;
            context->timing[mode][WARMUP_METRIC_INDEX] = static_cast<uint64_t>(ret_post);
            return false;
        }
        if constexpr (!commit) {
            wq.ring_doorbell();
        }
        const int32_t ret = wq.template drain<CQE_POLL_TIMEOUT_CYCLES>();
        context->drain_ret = static_cast<uint32_t>(ret);
        if (ret != asc::ASCCOMM_SUCCESS) {
            context->result = KERNEL_LAT_DRAIN_FAILED;
            context->timing[mode][WARMUP_METRIC_INDEX] = static_cast<uint64_t>(ret);
            return false;
        }
        context->timing[mode][LAT_CYCLES_INDEX] = t1 - t0;
        return true;
    }

    // 带宽档：计时段内含 ring 与 drain，端到端。
    template <bool commit, int mode, typename value_t>
    __aicore__ inline bool run_bandwidth(
        work_queue& wq, const peer_info& peer, uint32_t rounds, uint64_t len, GM_ADDR remote_addr, GM_ADDR flag_addr)
    {
        int32_t ret_post = asc::ASCCOMM_SUCCESS;
        AscendC::PipeBarrier<PIPE_ALL>();
        const uint64_t t0 = AscendC::GetSystemCycle();
        for (uint32_t i = 0; i < rounds; ++i) {
            ret_post = post<commit, mode, value_t>(wq, peer, len, remote_addr, flag_addr);
        }
        if constexpr (!commit) {
            wq.ring_doorbell();
        }
        const int32_t ret = wq.template drain<CQE_POLL_TIMEOUT_CYCLES>();
        AscendC::PipeBarrier<PIPE_ALL>();
        const uint64_t t1 = AscendC::GetSystemCycle();
        // 计时段结束（以下出窗）
        context->drain_ret = static_cast<uint32_t>(ret);
        if (ret_post != asc::ASCCOMM_SUCCESS) {
            context->result = KERNEL_BW_POST_FAILED;
            context->timing[mode][WARMUP_METRIC_INDEX] = static_cast<uint64_t>(ret_post);
            return false;
        }
        if (ret != asc::ASCCOMM_SUCCESS) {
            context->result = KERNEL_BW_DRAIN_FAILED;
            context->timing[mode][WARMUP_METRIC_INDEX] = static_cast<uint64_t>(ret);
            return false;
        }
        context->timing[mode][BW_CYCLES_INDEX] = t1 - t0;
        return true;
    }

    __gm__ kernel_context* context{nullptr};
    GM_ADDR local_base{nullptr};
    GM_ADDR remote_base{nullptr};
};

} // namespace asccomm_work_queue_perf_example

extern "C" __vector__ __global__ __aicore__ void asccomm_work_queue_perf_kernel(GM_ADDR context)
{
    asccomm_work_queue_perf_example::kernel_asccomm_work_queue_perf op;
    op.init(context);
    op.process();
}

void launch_asccomm_work_queue_perf(void* stream, uint64_t context)
{
    asccomm_work_queue_perf_kernel<<<1, 0, stream>>>(reinterpret_cast<GM_ADDR>(context));
}
