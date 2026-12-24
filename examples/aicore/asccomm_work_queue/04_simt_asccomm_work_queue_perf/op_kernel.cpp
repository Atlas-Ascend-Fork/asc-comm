/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file op_kernel.cpp
 * \brief SIMT work_queue 四接口性能样例设备侧。
 *        按「协作粒度 × 提交方式 × 接口」拆成多个小 kernel（单个 VF 函数
 *        代码量受 16 位大小域约束），host 侧 launch 分派；kernel 内再按段数/值宽分派。
 *        单 case 内 warmup / lat（纯提交窗）/ bw（端到端窗）三段：final 模式
 *        warmup/lat 在窗外、bw 在窗内各一次 ring_doorbell 收批；inline 模式每条自带
 *        门铃。窗边界用 coop.sync() 对齐，group
 *        模式段间控制流全体一致，预热失败时全组退出。
 */

#include <type_traits>
#include "kernel_operator.h"
#include "simt_api/asc_simt.h"
#include "simt_api/device_atomic_functions.h"

#include "asccomm/asccomm_simt.h"
#include "asccomm_work_queue/asccomm_work_queue.h"
#include "asccomm_work_queue/asccomm_work_queue_simt.h"

#include "simt_work_queue_api_perf_def.h"

namespace {

using namespace simt_wq_api_perf;

using wq_t = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_t = asc::simt::asccomm_peer<asc::COMM_PROTOCOL_UB_CTP>;

// UB 布局：队列信息、对端信息和多 warp 共用的批量记账区。
struct alignas(16) wq_perf_ub_layout {
    asc::asccomm_work_queue_info<asc::COMM_PROTOCOL_UB_CTP> wq_info;
    asc::asccomm_peer_entity<asc::COMM_PROTOCOL_UB_CTP> peer_info;
    alignas(16) uint64_t stage[16];
    uint32_t post_failed; // 任一 warp 失败即退出，整个 kernel 只需清零一次。
};
constexpr uint32_t UB_LAYOUT_WORDS = sizeof(wq_perf_ub_layout) / sizeof(uint64_t);

// 单次提交：API/N 编译期分派到 write_nbi / write_nbi(SGE) / write_value_nbi / write_with_notify_nbi
template <bool COMMIT, uint32_t API, uint32_t N, typename Coop>
__simt_callee__ __forceinline__ int32_t post_once(
    const wq_t& wq, const Coop& coop, const peer_t& peer, __gm__ uint8_t* dst, __gm__ uint8_t* src,
    __gm__ uint8_t* flag_addr, uint64_t bytes, uint64_t pattern, const asc::simt::asccomm_sge* sges)
{
    if constexpr (API == API_ID_WRITE) {
        return wq.template write_nbi<COMMIT>(coop, peer, dst, src, bytes);
    } else if constexpr (API == API_ID_SGE) {
        return wq.template write_nbi<N, COMMIT>(coop, peer, dst, sges);
    } else if constexpr (API == API_ID_VALUE) {
        if constexpr (N == 4U) {
            return wq.template write_value_nbi<uint32_t, COMMIT>(coop, peer, dst, static_cast<uint32_t>(pattern));
        } else if constexpr (N == 8U) {
            return wq.template write_value_nbi<uint64_t, COMMIT>(coop, peer, dst, pattern);
        } else {
            const value16_t v{pattern, pattern};
            return wq.template write_value_nbi<value16_t, COMMIT>(coop, peer, dst, v);
        }
    } else {
        return wq.template write_with_notify_nbi<COMMIT>(coop, peer, dst, src, bytes, flag_addr, NOTIFY_VAL_BASE);
    }
}

// thread 模式只让物理 lane 0 进入整个提交循环，随后全 warp 共享结果和发布决策。
template <typename PostCoop, bool COMMIT, uint32_t API, uint32_t N, typename PublishCoop>
__simt_callee__ __forceinline__ int32_t post_batch(
    const wq_t& wq, const PublishCoop& coop, const peer_t& peer, __gm__ uint8_t* dst, __gm__ uint8_t* src,
    __gm__ uint8_t* flag, uint64_t bytes, uint64_t pattern, const asc::simt::asccomm_sge* sges, uint32_t rounds)
{
    int32_t status = 0;
    if constexpr (std::is_same_v<PostCoop, asc::simt::asccomm_coop_thread>) {
        static_assert(!COMMIT && API != API_ID_SGE, "thread posts require final publication and a single source");
        if (coop.thread_rank() == 0U) {
            const PostCoop thread{};
            for (uint32_t i = 0U; i < rounds; ++i) {
                status = post_once<false, API, N>(wq, thread, peer, dst, src, flag, bytes, pattern, sges);
                if (status != 0) {
                    break;
                }
            }
        }
        return asc_shfl(status, 0, WARP_SIZE);
    } else {
        for (uint32_t i = 0U; i < rounds; ++i) {
            status |= post_once<COMMIT, API, N>(wq, coop, peer, dst, src, flag, bytes, pattern, sges);
        }
        return status;
    }
}

// 仅单跑 group + final + SGE8 时补等一次，用于区分首次超时和持续失败。
// drain 仅在首个 warp 内广播，全组必须先统一决定是否再次调用集合操作。
template <typename Coop>
__simt_callee__ __forceinline__ bool should_retry_drain(
    __gm__ kernel_context* ctx, const Coop& coop, bool leader, bool failed)
{
    if (leader) {
        ctx->retry_drain = failed ? 2 : 1;
        asc_threadfence();
    }
    coop.sync();
    const bool retry = ctx->retry_drain == 2;
    coop.sync();
    return retry;
}

// 单个 warp 内的提交结果已广播。多 warp 在发布前汇总，成功路径不执行原子写。
template <bool COMMIT, typename Coop>
__simt_callee__ __forceinline__ bool finish_post_batch(
    __gm__ kernel_context* ctx, const Coop& coop, const wq_t& wq, __ubuf__ uint32_t* failed, int32_t status,
    uint32_t index, kernel_result code)
{
    if constexpr (std::is_same_v<Coop, asc::simt::asccomm_coop_group>) {
        if (status != 0 && coop.thread_rank() % WARP_SIZE == 0U) {
            asc_atomic_exch(failed, 1U);
        }
        coop.sync();
        status = *failed != 0U ? -1 : 0;
    }
    if (status == 0) {
        if constexpr (!COMMIT) {
            wq.template ring_doorbell(coop);
        }
        return true;
    }
    if constexpr (COMMIT) {
        // inline 可能已发布部分请求，退出前等待这些请求，保留提交错误。
        (void)wq.template drain<POLL_TIMEOUT_CYCLES>(coop);
    }
    if (coop.thread_rank() == 0U) {
        ctx->diag_errors[index] = status;
        ctx->timing[WARMUP_METRIC_INDEX] = static_cast<uint32_t>(status);
        ctx->result = code;
    }
    return false;
}

// warmup → lat 窗 → bw 窗。协作组内必须保持一致的控制流。
template <typename PostCoop, bool COMMIT, uint32_t API, uint32_t N, typename Coop>
__simt_callee__ __forceinline__ void run_case(
    __gm__ kernel_context* ctx, const Coop& coop, const wq_t& wq, const peer_t& peer, __ubuf__ uint32_t* failed)
{
    __gm__ uint8_t* local = reinterpret_cast<__gm__ uint8_t*>(ctx->local_buffer_addr);
    __gm__ uint8_t* remote = reinterpret_cast<__gm__ uint8_t*>(ctx->remote_buffer_addr);
    const uint64_t bytes = ctx->msg_bytes;
    const uint32_t warp = coop.thread_rank() / WARP_SIZE;
    const uint64_t warp_offset = warp * bytes;
    __gm__ uint8_t* dst = remote + DEST_BASE + warp_offset;
    __gm__ uint8_t* bw_dst = dst + ctx->bw_offset;
    __gm__ uint8_t* src = local + SOURCE_BASE;
    __gm__ uint8_t* flag_addr = remote + FLAG_BASE + warp * sizeof(uint64_t);
    constexpr uint32_t SGE_ARR = (API == API_ID_SGE) ? N : 1U;
    asc::simt::asccomm_sge sges[SGE_ARR] = {};
    if constexpr (API == API_ID_SGE) {
        const uint32_t seg_bytes = static_cast<uint32_t>(ctx->msg_bytes / N);
        const uint32_t remainder = static_cast<uint32_t>(ctx->msg_bytes % N);
        uint64_t offset = 0U;
        for (uint32_t i = 0U; i < N; ++i) {
            sges[i].addr = reinterpret_cast<uint64_t>(src + offset);
            sges[i].len = seg_bytes + static_cast<uint32_t>(i < remainder);
            offset += sges[i].len;
        }
    }
    const uint64_t pattern = ctx->value_pattern;
    const bool leader = coop.thread_rank() == 0;

    // warmup：一批 post +（final：一次门铃）+ 一次 drain，不进计时窗
    __gm__ uint8_t* warm_dst = remote + WARMUP_BASE + warp_offset;
    __gm__ uint8_t* warm_flag = remote + WARMUP_FLAG_BASE + warp * sizeof(uint64_t);
    const int32_t err_warm_post = post_batch<PostCoop, COMMIT, API, N>(
        wq, coop, peer, warm_dst, src, warm_flag, bytes, pattern, sges, ctx->warmup);
    if (!finish_post_batch<COMMIT>(ctx, coop, wq, failed, err_warm_post, 0U, KERNEL_WARMUP_FAILED)) {
        return;
    }
    const int32_t err_warm_drain = wq.template drain<POLL_TIMEOUT_CYCLES>(coop);
    // drain 只在 warp 内广播。全组读取 leader 记录的预热结果，统一决定是否进入正式测试。
    if (leader) {
        ctx->diag_errors[1] = err_warm_drain;
        if (err_warm_drain != 0) {
            ctx->timing[WARMUP_METRIC_INDEX] = static_cast<uint32_t>(err_warm_drain);
            ctx->result = KERNEL_WARMUP_FAILED;
        }
        asc_threadfence();
    }
    coop.sync();
    if (ctx->diag_errors[1] != 0) {
        return;
    }

    // lat 窗包含提交和组同步，final 的门铃与 drain 在窗外
    int32_t err_lat_drain = 0;
    if ((ctx->metric_mask & METRIC_LAT) != 0U && ctx->lat_rounds != 0U) {
        coop.sync();
        const uint64_t t0 = clock();
        const int32_t err_lat_post = post_batch<PostCoop, COMMIT, API, N>(
            wq, coop, peer, dst, src, flag_addr, bytes, pattern, sges, ctx->lat_rounds);
        // deferred WRITE 各 warp 独立提交，计时须覆盖最后完成的 warp。
        coop.sync();
        const uint64_t t1 = clock();
        if (!finish_post_batch<COMMIT>(ctx, coop, wq, failed, err_lat_post, 2U, KERNEL_LAT_POST_FAILED)) {
            return;
        }
        err_lat_drain = wq.template drain<POLL_TIMEOUT_CYCLES>(coop);
        if constexpr (!COMMIT && API == API_ID_SGE && N == 8U) {
            if (ctx->retry_on_failure != 0U && should_retry_drain(ctx, coop, leader, err_lat_drain != 0)) {
                const int32_t again = wq.template drain<POLL_TIMEOUT_CYCLES>(coop);
                // 保留首次失败，跳过后续提交。
                if (leader) {
                    ctx->retry_drain = again;
                    ctx->timing[WARMUP_METRIC_INDEX] = static_cast<uint32_t>(err_lat_drain);
                    ctx->completed = ctx->lat_rounds;
                    ctx->diag_errors[3] = err_lat_drain;
                    ctx->result = KERNEL_LAT_DRAIN_FAILED;
                }
                return;
            }
        }
        if (leader) {
            ctx->timing[LAT_CYCLES_INDEX] = t1 - t0;
            ctx->completed = ctx->lat_rounds;
        }
    }

    // bw 窗：端到端（窗内含 final 门铃 + drain / inline 逐条门铃 + 末次 drain）
    int32_t err_bw_drain = 0;
    if ((ctx->metric_mask & METRIC_BW) != 0U && ctx->bw_rounds != 0U) {
        coop.sync();
        const uint64_t t0 = clock();
        const int32_t err_bw_post = post_batch<PostCoop, COMMIT, API, N>(
            wq, coop, peer, bw_dst, src, flag_addr, bytes, pattern, sges, ctx->bw_rounds);
        if (!finish_post_batch<COMMIT>(ctx, coop, wq, failed, err_bw_post, 4U, KERNEL_BW_POST_FAILED)) {
            return;
        }
        err_bw_drain = wq.template drain<POLL_TIMEOUT_CYCLES>(coop);
        const uint64_t t1 = clock();
        int32_t retry_drain = 1;
        if constexpr (!COMMIT && API == API_ID_SGE && N == 8U) {
            if (ctx->retry_on_failure != 0U &&
                should_retry_drain(ctx, coop, leader, err_lat_drain == 0 && err_bw_drain != 0)) {
                retry_drain = wq.template drain<POLL_TIMEOUT_CYCLES>(coop);
            }
        }
        coop.sync();
        if (leader) {
            ctx->retry_drain = retry_drain;
            ctx->timing[BW_CYCLES_INDEX] = t1 - t0;
        }
    }

    if (leader) {
        ctx->diag_errors[3] = err_lat_drain;
        ctx->diag_errors[5] = err_bw_drain;
        uint32_t code = KERNEL_SUCCESS;
        int32_t first_err = 0;
        if (err_lat_drain != 0) {
            code = KERNEL_LAT_DRAIN_FAILED;
            first_err = err_lat_drain;
        } else if (err_bw_drain != 0) {
            code = KERNEL_BW_DRAIN_FAILED;
            first_err = err_bw_drain;
        }
        ctx->timing[WARMUP_METRIC_INDEX] = static_cast<uint64_t>(static_cast<uint32_t>(first_err));
        ctx->result = code;
    }
}

// 只读取初始游标和容量，不提交 WQE。num_slots 返回的占用不含门铃发布额外占用的 2 个 WQEBB。
__simt_vf__ __launch_bounds__(WARP_SIZE) inline void query_queue_vf(
    __gm__ uint8_t* table, __gm__ queue_snapshot* out, __ubuf__ uint64_t* ub_words)
{
    auto* ub = reinterpret_cast<__ubuf__ wq_perf_ub_layout*>(ub_words);
    const asc::simt::asccomm_coop_warp coop{};
    wq_t wq(&ub->wq_info, reinterpret_cast<__ubuf__ uint8_t*>(ub->stage), table, 0U);
    coop.sync();
    if (coop.thread_rank() != 0U) {
        return;
    }
    using op = asc::asccomm_urma_op_code;
    out->sq_depth = wq.get_sq_depth();
    out->sq_pi = wq.get_sq_pi();
    out->sq_ci = wq.get_sq_ci();
    out->cq_pi = wq.get_cq_pi();
    out->cq_ci = wq.get_cq_ci();
    for (uint32_t n = 1U; n <= MAX_CASE_SGES; ++n) {
        out->write_bbs[n] = wq_t::num_slots<op::WRITE>(n);
    }
    out->notify_bbs = wq_t::num_slots<op::WRITE_WITH_NOTIFY>(1U);
    out->value4_bbs = wq_t::num_slots<op::WRITE, uint32_t>();
    out->value8_bbs = wq_t::num_slots<op::WRITE, uint64_t>();
    out->value16_bbs = wq_t::num_slots<op::WRITE, value16_t>();
}

// vf 主体：构造协作组/凭证/队列后按接口分派（段数/值宽运行时小分派）
template <typename Coop, bool COMMIT, uint32_t API>
__simt_vf__ __launch_bounds__(GROUP_BLOCK_THREADS) inline void simt_wq_api_perf_vf(
    __gm__ void* ctx_v, __ubuf__ uint64_t* ub_words)
{
    __gm__ kernel_context* ctx = reinterpret_cast<__gm__ kernel_context*>(ctx_v);
    auto* ub = reinterpret_cast<__ubuf__ wq_perf_ub_layout*>(ub_words);
    // lane 0 的 wq 保留单线程预留状态，由同一 lane 在 warp 发布时完成收尾。
    using PublishCoop =
        std::conditional_t<std::is_same_v<Coop, asc::simt::asccomm_coop_thread>, asc::simt::asccomm_coop_warp, Coop>;
    const PublishCoop coop{};
    if constexpr (std::is_same_v<Coop, asc::simt::asccomm_coop_group>) {
        if (coop.thread_rank() == 0U) {
            ub->post_failed = 0U;
        }
    }
    peer_t peer(&ub->peer_info, reinterpret_cast<__gm__ uint8_t*>(ctx->jetty_table_addr), 0U);
    wq_t wq(
        &ub->wq_info, reinterpret_cast<__ubuf__ uint8_t*>(ub->stage),
        reinterpret_cast<__gm__ uint8_t*>(ctx->jetty_table_addr), 0U);
    coop.sync();
    if constexpr (API == API_ID_SGE) {
        switch (ctx->sge_num) {
            case 1U:
                run_case<Coop, COMMIT, API_ID_SGE, 1U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            case 2U:
                run_case<Coop, COMMIT, API_ID_SGE, 2U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            case 4U:
                run_case<Coop, COMMIT, API_ID_SGE, 4U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            case 8U:
                run_case<Coop, COMMIT, API_ID_SGE, 8U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            case 12U:
                run_case<Coop, COMMIT, API_ID_SGE, 12U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            default:
                if (coop.thread_rank() == 0U) {
                    ctx->result = KERNEL_INVALID_ARGS;
                }
                break;
        }
    } else if constexpr (API == API_ID_VALUE) {
        switch (static_cast<uint32_t>(ctx->msg_bytes)) {
            case 4U:
                run_case<Coop, COMMIT, API_ID_VALUE, 4U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            case 8U:
                run_case<Coop, COMMIT, API_ID_VALUE, 8U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            case 16U:
                run_case<Coop, COMMIT, API_ID_VALUE, 16U>(ctx, coop, wq, peer, &ub->post_failed);
                break;
            default:
                if (coop.thread_rank() == 0U) {
                    ctx->result = KERNEL_INVALID_ARGS;
                }
                break;
        }
    } else {
        run_case<Coop, COMMIT, API, 1U>(ctx, coop, wq, peer, &ub->post_failed);
    }
}

} // namespace

extern "C" __global__ __vector__ void simt_wq_query_queue(__gm__ void* table, __gm__ void* out)
{
    alignas(128) __ubuf__ uint64_t ub_words[UB_LAYOUT_WORDS];
    asc_vf_call<query_queue_vf>(
        dim3(WARP_SIZE), reinterpret_cast<__gm__ uint8_t*>(table), reinterpret_cast<__gm__ queue_snapshot*>(out),
        ub_words);
}

void launch_queue_query(void* stream, void* table, void* out) { simt_wq_query_queue<<<1, 0, stream>>>(table, out); }

// kernel 形态：thread(32，仅 lane 0 入队) / warp(32) / group(128，仅 final)。
// 每个 kernel 的 vf 只含一个接口的少量 case 体，受 VF 16 位
// 代码大小域约束。
#define DEFINE_WQ_API_PERF_KERNEL(coop_sfx, commit_sfx, api_sfx, coop_type, threads, commit, api)                  \
    extern "C" __global__ __vector__ void simt_wq_api_perf_##coop_sfx##_##commit_sfx##_##api_sfx(__gm__ void* ctx) \
    {                                                                                                              \
        alignas(128) __ubuf__ uint64_t ub_words[UB_LAYOUT_WORDS];                                                  \
        asc_vf_call<simt_wq_api_perf_vf<coop_type, commit, api>>(dim3(threads), ctx, ub_words);                    \
    }

DEFINE_WQ_API_PERF_KERNEL(thread, final, write, asc::simt::asccomm_coop_thread, WARP_SIZE, false, API_ID_WRITE)
DEFINE_WQ_API_PERF_KERNEL(thread, final, value, asc::simt::asccomm_coop_thread, WARP_SIZE, false, API_ID_VALUE)
DEFINE_WQ_API_PERF_KERNEL(thread, final, notify, asc::simt::asccomm_coop_thread, WARP_SIZE, false, API_ID_NOTIFY)
DEFINE_WQ_API_PERF_KERNEL(warp, inline, write, asc::simt::asccomm_coop_warp, WARP_SIZE, true, API_ID_WRITE)
DEFINE_WQ_API_PERF_KERNEL(warp, inline, sge, asc::simt::asccomm_coop_warp, WARP_SIZE, true, API_ID_SGE)
DEFINE_WQ_API_PERF_KERNEL(warp, inline, value, asc::simt::asccomm_coop_warp, WARP_SIZE, true, API_ID_VALUE)
DEFINE_WQ_API_PERF_KERNEL(warp, inline, notify, asc::simt::asccomm_coop_warp, WARP_SIZE, true, API_ID_NOTIFY)
DEFINE_WQ_API_PERF_KERNEL(warp, final, write, asc::simt::asccomm_coop_warp, WARP_SIZE, false, API_ID_WRITE)
DEFINE_WQ_API_PERF_KERNEL(warp, final, sge, asc::simt::asccomm_coop_warp, WARP_SIZE, false, API_ID_SGE)
DEFINE_WQ_API_PERF_KERNEL(warp, final, value, asc::simt::asccomm_coop_warp, WARP_SIZE, false, API_ID_VALUE)
DEFINE_WQ_API_PERF_KERNEL(warp, final, notify, asc::simt::asccomm_coop_warp, WARP_SIZE, false, API_ID_NOTIFY)
DEFINE_WQ_API_PERF_KERNEL(group, final, write, asc::simt::asccomm_coop_group, GROUP_BLOCK_THREADS, false, API_ID_WRITE)
DEFINE_WQ_API_PERF_KERNEL(group, final, sge, asc::simt::asccomm_coop_group, GROUP_BLOCK_THREADS, false, API_ID_SGE)
DEFINE_WQ_API_PERF_KERNEL(group, final, value, asc::simt::asccomm_coop_group, GROUP_BLOCK_THREADS, false, API_ID_VALUE)
DEFINE_WQ_API_PERF_KERNEL(
    group, final, notify, asc::simt::asccomm_coop_group, GROUP_BLOCK_THREADS, false, API_ID_NOTIFY)

#undef DEFINE_WQ_API_PERF_KERNEL

// host 侧分派：协作粒度 → 提交方式 → 接口（kernel 内再按段数/值宽分派）。
// group 分支只发 final 形态。
void launch_simt_wq_api_perf(void* stream, void* context, uint32_t coop_mode, uint32_t commit_inline, uint32_t api_id)
{
    if (coop_mode == COOP_THREAD) {
        switch (api_id) {
            case API_ID_WRITE:
                simt_wq_api_perf_thread_final_write<<<1, 0, stream>>>(context);
                break;
            case API_ID_VALUE:
                simt_wq_api_perf_thread_final_value<<<1, 0, stream>>>(context);
                break;
            case API_ID_NOTIFY:
                simt_wq_api_perf_thread_final_notify<<<1, 0, stream>>>(context);
                break;
        }
    } else if (coop_mode == COOP_WARP) {
        if (commit_inline != 0U) {
            switch (api_id) {
                case API_ID_WRITE:
                    simt_wq_api_perf_warp_inline_write<<<1, 0, stream>>>(context);
                    break;
                case API_ID_SGE:
                    simt_wq_api_perf_warp_inline_sge<<<1, 0, stream>>>(context);
                    break;
                case API_ID_VALUE:
                    simt_wq_api_perf_warp_inline_value<<<1, 0, stream>>>(context);
                    break;
                default:
                    simt_wq_api_perf_warp_inline_notify<<<1, 0, stream>>>(context);
                    break;
            }
        } else {
            switch (api_id) {
                case API_ID_WRITE:
                    simt_wq_api_perf_warp_final_write<<<1, 0, stream>>>(context);
                    break;
                case API_ID_SGE:
                    simt_wq_api_perf_warp_final_sge<<<1, 0, stream>>>(context);
                    break;
                case API_ID_VALUE:
                    simt_wq_api_perf_warp_final_value<<<1, 0, stream>>>(context);
                    break;
                default:
                    simt_wq_api_perf_warp_final_notify<<<1, 0, stream>>>(context);
                    break;
            }
        }
    } else {
        switch (api_id) {
            case API_ID_WRITE:
                simt_wq_api_perf_group_final_write<<<1, 0, stream>>>(context);
                break;
            case API_ID_SGE:
                simt_wq_api_perf_group_final_sge<<<1, 0, stream>>>(context);
                break;
            case API_ID_VALUE:
                simt_wq_api_perf_group_final_value<<<1, 0, stream>>>(context);
                break;
            default:
                simt_wq_api_perf_group_final_notify<<<1, 0, stream>>>(context);
                break;
        }
    }
}
