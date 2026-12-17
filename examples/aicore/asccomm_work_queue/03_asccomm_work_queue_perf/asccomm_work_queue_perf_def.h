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
 * \file asccomm_work_queue_perf_def.h
 * \brief Definitions shared by the Jetty work-queue performance example host and device code.
 */

#ifndef EXAMPLES_ASCCOMM_WORK_QUEUE_PERF_DEF_H
#define EXAMPLES_ASCCOMM_WORK_QUEUE_PERF_DEF_H

#include <cstdint>

#include "hccl/hccl.h"

namespace asccomm_work_queue_perf_example {

// ---------------- 注册内存布局（2304MB+8B，各档共用，每档重铺初值；比例对齐 channel 12 号样例） ----------------
//   [0, 256MB)        source —— 本卡发送源（write/notify 的源、read 的对端读源），与最大传输长度 256MB 对齐
//   之后每 512MB 依次为 write / read / value / notify 四个落点区，末尾 8B 为 notify flag。
//   落点区取 512MB 而不是 256MB：最大档 256MB 的窗口只占区域前半，留出余量；
//   write 基址同时移出对端 source 保留区（见 J4 记录的落点重定向问题）
constexpr uint64_t MIB = 1ULL << 20;
constexpr uint64_t SOURCE_BASE = 0;
constexpr uint64_t SOURCE_BYTES = 256ULL * MIB;
constexpr uint64_t REGION_BYTES = 512ULL * MIB;
constexpr uint64_t WRITE_BASE = SOURCE_BASE + SOURCE_BYTES;
constexpr uint64_t READ_BASE = WRITE_BASE + REGION_BYTES;
constexpr uint64_t VALUE_BASE = READ_BASE + REGION_BYTES;
constexpr uint64_t NOTIFY_BASE = VALUE_BASE + REGION_BYTES;
constexpr uint64_t FLAG_BASE = NOTIFY_BASE + REGION_BYTES;
constexpr uint64_t BUFFER_BYTES = FLAG_BASE + sizeof(uint64_t);
static_assert(BUFFER_BYTES == 2304ULL * MIB + sizeof(uint64_t), "layout must stay in sync with the README");

// ---------------- 接口选择（api_mask 位）与计时槽 ----------------
// 位定义与公共 utils/perf_result.h 的 PERF_ROW_API_* 对齐：write = bit0、read = bit1、notify = bit2。
// write_value 不参与 exponent 长度扫描（len 恒为 sizeof(T)），独占 bit3，且只允许单独跑。
constexpr uint32_t API_WRITE = 1U << 0;  // write_nbi
constexpr uint32_t API_READ = 1U << 1;   // read_nbi
constexpr uint32_t API_NOTIFY = 1U << 2; // write_with_notify_nbi
constexpr uint32_t API_VALUE = 1U << 3;  // write_value_nbi（独立档位，不能与 write/read/notify 混跑）
// --api all 的默认值：write + read + notify（write_value 不参与 exponent 长度扫描，需 --api value 单独跑）
constexpr uint32_t API_ALL = API_WRITE | API_READ | API_NOTIFY;
// API 位 → timing 第一维下标：--api all 时各接口的计时写各自的槽，互不覆盖
constexpr uint32_t API_WRITE_IDX = 0U;
constexpr uint32_t API_READ_IDX = 1U;
constexpr uint32_t API_VALUE_IDX = 3U;
constexpr uint32_t API_NOTIFY_IDX = 2U;
constexpr uint32_t API_IDX_COUNT = 4U;

// ---------------- 提交方式（单次运行只选一种，与 channel 12 号性能样例一致） ----------------
enum commit_mode : uint32_t {
    COMMIT_INLINE = 0U, // do_commit=true，每次提交即敲 DB
    COMMIT_FINAL = 1U,  // do_commit=false，按批 ring_doorbell
};
constexpr commit_mode COMMIT_DEFAULT = COMMIT_INLINE;

// ---------------- 性能口径（metric_mask 位） ----------------
constexpr uint32_t METRIC_LAT = 1U << 0; // 时延：计时段内只提交，不含 drain
constexpr uint32_t METRIC_BW = 1U << 1;  // 带宽：计时段内含 drain（端到端）
constexpr uint32_t METRIC_ALL = METRIC_LAT | METRIC_BW;

// ---------------- write_value 的 inline 值宽度（value_type_mask 位） ----------------
// 与 J4 功能用例对齐：1B / 2B / 4B / 8B / 16B 五档，16B 为 SQE inline 上限。
constexpr uint32_t VALUE_U8 = 1U << 0;   // uint8_t，1B
constexpr uint32_t VALUE_U16 = 1U << 1;  // uint16_t，2B
constexpr uint32_t VALUE_U32 = 1U << 2;  // uint32_t，4B
constexpr uint32_t VALUE_U64 = 1U << 3;  // uint64_t，8B
constexpr uint32_t VALUE_U128 = 1U << 4; // __uint128_t，16B
constexpr uint32_t VALUE_ALL = VALUE_U8 | VALUE_U16 | VALUE_U32 | VALUE_U64 | VALUE_U128;

// ---------------- 运行期维度默认值（命令行可覆盖） ----------------
constexpr uint32_t DEFAULT_ROUNDS = 1000U;
constexpr uint64_t DEFAULT_MIN_EXP = 3; // 数据量 = 2^exp，默认 3..17 即 8B~128KB
constexpr uint64_t DEFAULT_MAX_EXP = 17;
constexpr uint32_t WARMUPS = 100U; // warmup 固定 min(100, rounds) 次

// ---------------- 数据 pattern ----------------
constexpr int32_t SRC_PATTERN_BASE = 100; // source 区填 100+rank（int32）
constexpr uint64_t NOTIFY_VAL_BASE = 300; // notify flag 固定值（单槽并发写，只校验 == 常量）
constexpr uint64_t VALUE_MAGIC = 0x5A5AA5A5A5A5A5A5ULL;    // write_value 的 8B 内联值
constexpr uint64_t VALUE_MAGIC_HI = 0xA5A5A5A5A5A5A5A5ULL; // 16B 值的高 8B

constexpr uint32_t WARMUP_METRIC_INDEX = 0U; // timing[api_idx][0]：失败码（无计时值）
constexpr uint32_t LAT_CYCLES_INDEX = 1U;    // timing[api_idx][1]：时延档 cycles
constexpr uint32_t BW_CYCLES_INDEX = 2U;     // timing[api_idx][2]：带宽档 cycles
constexpr uint32_t TIMING_WORDS = 3U;

// kernel 只上报原始 cycles，均值与派生列由 host 侧计算。
// write_value_nbi 的 DataSize 按实际 value 字节数计（u64 = 8B、u128 = 16B）；write / notify 按实际 len 计。
// timing[api][metric]：commit 和 value 宽度都由 host 侧逐次 launch 承担，与 channel 12 号一致。
// 第二维：[0]=失败码 [1]=lat cycles [2]=bw cycles。
struct kernel_context {
    uint64_t jetty_table;      // device 侧 ChannelHandle 表（send 通道在 [0]，recv 通道在 [1]）
    uint32_t send_channel_idx; // write/notify 用 channel 在表中的下标
    uint32_t recv_channel_idx; // read 用 channel 在表中的下标
    uint64_t local_buffer_addr;
    uint64_t remote_buffer_addr;      // send 对端的注册内存基址（write/value/notify 落点）
    uint64_t recv_remote_buffer_addr; // recv 对端的注册内存基址（read 的远端源）
    uint64_t msg_bytes;
    uint32_t rounds;
    uint32_t api_mask;
    uint32_t metric_mask;
    uint32_t commit_final; // 1=final / 0=inline（单次运行只选一种，与 channel 12 号一致）
    uint32_t value_bytes;  // write_value 本次 launch 的宽度（1/2/4/8/16），write / notify 不使用
    uint64_t timing[API_IDX_COUNT][TIMING_WORDS];
    uint32_t drain_ret; // 最后一次 drain 返回码（0=成功）
    uint32_t result;    // kernel_result
};

enum kernel_result : uint32_t {
    KERNEL_SUCCESS = 0U,
    KERNEL_WARMUP_FAILED,
    KERNEL_LAT_POST_FAILED,
    KERNEL_LAT_DRAIN_FAILED,
    KERNEL_BW_POST_FAILED,
    KERNEL_BW_DRAIN_FAILED,
    KERNEL_ROUNDS_EXCEED_QUEUE, // final 模式下 rounds 超过单批可驻留的队列容量
};

inline const char* kernel_result_name(kernel_result result)
{
    switch (result) {
        case KERNEL_SUCCESS:
            return "success";
        case KERNEL_WARMUP_FAILED:
            return "warmup failed";
        case KERNEL_LAT_POST_FAILED:
            // 典型原因：时延档计时段内不 drain，rounds 个请求须全部驻留 SQ，超深度即 post 失败
            return "latency-window post failed (SQ may be full: reduce --rounds)";
        case KERNEL_LAT_DRAIN_FAILED:
            return "latency-window drain failed";
        case KERNEL_BW_POST_FAILED:
            return "bandwidth-window post failed";
        case KERNEL_BW_DRAIN_FAILED:
            return "bandwidth-window drain failed";
        case KERNEL_ROUNDS_EXCEED_QUEUE:
            // timing[api][WARMUP_METRIC_INDEX] 记录容量上限，Host 侧据此提示减小 --rounds
            return "rounds exceed queue capacity for final commit (reduce --rounds)";
        default:
            return "unknown kernel error";
    }
}

} // namespace asccomm_work_queue_perf_example

#endif // EXAMPLES_ASCCOMM_WORK_QUEUE_PERF_DEF_H
