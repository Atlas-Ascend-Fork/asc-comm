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
 * \file simt_work_queue_api_perf_def.h
 * \brief SIMT work_queue 四接口性能样例：Host 与 Kernel 共享定义
 */

#ifndef EXAMPLES_ASCCOMM_SIMT_WORK_QUEUE_API_PERF_DEF_H
#define EXAMPLES_ASCCOMM_SIMT_WORK_QUEUE_API_PERF_DEF_H

#include <cstdint>

namespace simt_wq_api_perf {

// ---------------- kernel 分发 id ----------------
constexpr uint32_t API_ID_WRITE = 0U;
constexpr uint32_t API_ID_SGE = 1U;
constexpr uint32_t API_ID_VALUE = 2U;
constexpr uint32_t API_ID_NOTIFY = 3U;

// ---------------- 协作粒度 ----------------
constexpr uint32_t COOP_THREAD = 0U; // lane 0 入队，warp 发布
constexpr uint32_t COOP_WARP = 1U;   // 单 warp 32 lane 发起
constexpr uint32_t COOP_GROUP = 2U;  // 128 线程块（4 warp）协作发起
constexpr uint32_t WARP_SIZE = 32U;
constexpr uint32_t GROUP_BLOCK_THREADS = 128U;
constexpr uint32_t POSTS_PER_ROUND_GROUP = GROUP_BLOCK_THREADS / WARP_SIZE;

// 每个 warp 最多写 256 MiB，预热与正式阶段分别保留数据区和通知槽。
constexpr uint64_t MIB = 1ULL << 20;
constexpr uint64_t SOURCE_BASE = 0;
constexpr uint64_t SOURCE_BYTES = 256ULL * MIB;
constexpr uint64_t DEST_BASE = SOURCE_BASE + SOURCE_BYTES;
constexpr uint64_t DEST_BYTES = POSTS_PER_ROUND_GROUP * SOURCE_BYTES;
constexpr uint64_t WARMUP_BASE = DEST_BASE + DEST_BYTES;
constexpr uint64_t FLAG_BASE = WARMUP_BASE + DEST_BYTES;
constexpr uint64_t FLAG_BYTES = POSTS_PER_ROUND_GROUP * sizeof(uint64_t);
constexpr uint64_t WARMUP_FLAG_BASE = FLAG_BASE + FLAG_BYTES;
constexpr uint64_t BUFFER_BYTES = WARMUP_FLAG_BASE + FLAG_BYTES;

// ---------------- 性能口径 ----------------
// 时延窗包含提交循环和末次协作组同步。inline 逐条发布，SQ 空间不足时可能在预留阶段消费 CQE。
// final 的批末门铃和两种模式的显式 drain 均在时延窗外。
constexpr uint32_t METRIC_LAT = 1U << 0;
// 端到端带宽窗包含提交、门铃发布和 drain。
constexpr uint32_t METRIC_BW = 1U << 1;
constexpr uint32_t METRIC_ALL = METRIC_LAT | METRIC_BW;

// ---------------- 档位与默认值 ----------------
constexpr uint32_t DEFAULT_ROUNDS = 1000U;
constexpr uint32_t DEFAULT_WARMUP = 100U; // warmup = min(100, SQ 容量轮数)
constexpr int64_t POLL_TIMEOUT_CYCLES = 1000000;

constexpr uint32_t LAT_SIZE_EXPS[] = {3U, 20U}; // write/notify 提交时延尺寸
constexpr uint32_t BW_MIN_SIZE_EXP = 3U;        // 8 B
constexpr uint32_t BW_MAX_SIZE_EXP = 28U;       // 256 MiB
constexpr uint32_t BW_BIG_ROUNDS = 10U;         // 总载荷 >= 1 MiB，其余使用 DEFAULT_ROUNDS
constexpr uint32_t BW_SGE_NUMS[] = {4U, 12U};

// 落点校验分级：小档全量逐字比对；大档按 4KB 页抽样（首/1/4/中/3/4/尾）
constexpr uint64_t VALIDATE_FULL_MAX_BYTES = 1ULL * MIB;
constexpr uint64_t VALIDATE_SAMPLE_PAGE = 4096U;

constexpr uint64_t SGE_SEG_BYTES = 4096U;              // SGE 每段 4KB
constexpr uint32_t SGE_NUMS[] = {1U, 2U, 4U, 8U, 12U}; // SGE 段数档位
constexpr uint32_t VALUE_BYTES_LIST[] = {4U, 8U, 16U}; // 值宽档位

// ---------------- 数据 pattern ----------------
constexpr uint64_t SRC_PATTERN_BASE = 100; // 源区种子和内联值 = 100+rank
constexpr uint64_t NOTIFY_VAL_BASE = 300;  // notify flag 固定值（每个 warp 独立校验）

// ---------------- timing 槽（[0]=err [1]=lat [2]=bw） ----------------
constexpr uint32_t WARMUP_METRIC_INDEX = 0U;
constexpr uint32_t LAT_CYCLES_INDEX = 1U;
constexpr uint32_t BW_CYCLES_INDEX = 2U;
constexpr uint32_t TIMING_WORDS = 3U;

// write_value_nbi 的 16B 值类型
struct value16_t {
    uint64_t lo;
    uint64_t hi;
};

// 建链后查询一次。按有效 SGE 数索引 WRITE 的 WQEBB 数，普通写使用 1 段。
constexpr uint32_t MAX_CASE_SGES = 12U;
struct queue_snapshot {
    uint32_t sq_depth;
    uint32_t sq_pi;
    uint32_t sq_ci;
    uint32_t cq_pi;
    uint32_t cq_ci;
    uint32_t write_bbs[MAX_CASE_SGES + 1U];
    uint32_t notify_bbs;
    uint32_t value4_bbs;
    uint32_t value8_bbs;
    uint32_t value16_bbs;
};

// kernel 上下文（GM 单份，host 写入、kernel 回写）
struct kernel_context {
    uint64_t jetty_table_addr;   // GM uint64[1]，[0] = ChannelEntity 地址
    uint64_t local_buffer_addr;  // 本卡注册内存基址
    uint64_t remote_buffer_addr; // 对端注册内存基址
    uint64_t msg_bytes;          // write/notify：字节数；SGE：总长；value：值宽
    uint64_t bw_offset;          // 同次 launch 包含两个计时窗时，带宽落点跳过时延区
    uint64_t value_pattern;      // 100+rank
    uint32_t sge_num;            // SGE 段数，非 SGE 为 0
    uint32_t lat_rounds;         // lat 窗轮数（host 按 SQ 深度裁剪后传入）
    uint32_t bw_rounds;          // bw 窗轮数
    uint32_t warmup;             // 预热轮数
    uint32_t metric_mask;        // METRIC_*
    uint64_t timing[TIMING_WORDS];
    uint32_t completed; // 回显实际执行的 lat 轮数
    uint32_t result;    // kernel_result
    uint32_t retry_on_failure;
    int32_t retry_drain;    // 0 补等成功，-1 补等失败，1 未补等
    int32_t diag_errors[6]; // 按预热、时延、带宽依次记录提交和回收结果
};

enum kernel_result : uint32_t {
    KERNEL_SUCCESS = 0U,
    KERNEL_INVALID_ARGS,
    KERNEL_WARMUP_FAILED,
    KERNEL_LAT_POST_FAILED,
    KERNEL_LAT_DRAIN_FAILED,
    KERNEL_BW_POST_FAILED,
    KERNEL_BW_DRAIN_FAILED,
};

inline const char* kernel_result_name(kernel_result result)
{
    switch (result) {
        case KERNEL_SUCCESS:
            return "success";
        case KERNEL_INVALID_ARGS:
            return "invalid kernel args";
        case KERNEL_WARMUP_FAILED:
            return "warmup failed";
        case KERNEL_LAT_POST_FAILED:
            // 轮数已由 host 按 SQ 深度裁剪，走到这里说明 SQ 裁剪口径与实现不符
            return "latency-window post failed (SQ overflow beyond host-capped rounds)";
        case KERNEL_LAT_DRAIN_FAILED:
            return "latency-window drain failed";
        case KERNEL_BW_POST_FAILED:
            return "bandwidth-window post failed";
        case KERNEL_BW_DRAIN_FAILED:
            return "bandwidth-window drain failed";
        default:
            return "unknown kernel error";
    }
}

} // namespace simt_wq_api_perf

#endif // EXAMPLES_ASCCOMM_SIMT_WORK_QUEUE_API_PERF_DEF_H
