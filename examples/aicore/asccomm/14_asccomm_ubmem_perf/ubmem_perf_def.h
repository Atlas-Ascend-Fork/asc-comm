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
 * \file ubmem_perf_def.h
 * \brief Definitions shared by the UB_MEM DataCopy performance example host and device code.
 */

#ifndef EXAMPLES_ASCCOMM_UBMEM_PERF_DEF_H
#define EXAMPLES_ASCCOMM_UBMEM_PERF_DEF_H

#include <cstdint>

namespace ubmem_perf_example {

constexpr uint64_t MIB = 1ULL << 20;

// ---------------- 操作选择（api_bit） ----------------
constexpr uint32_t API_READ = 1U << 0;  // 对端 HCCL Buffer -> 本地内存
constexpr uint32_t API_WRITE = 1U << 1; // 本地内存 -> 对端 HCCL Buffer

// ---------------- 性能口径（metric_mask 位） ----------------
constexpr uint32_t METRIC_LAT = 1U << 0; // 时延：每次搬运后同步，取单次均值
constexpr uint32_t METRIC_BW = 1U << 1; // 带宽：rounds 次搬运依次执行，每次等写回完成，不额外同步
constexpr uint32_t METRIC_ALL = METRIC_LAT | METRIC_BW;

// ---------------- 运行期维度默认值（命令行可覆盖） ----------------
constexpr uint32_t DEFAULT_ROUNDS = 1000U;
constexpr uint32_t WARMUPS = 100U;      // warmup 固定 min(100, rounds) 次
constexpr uint64_t DEFAULT_MIN_EXP = 3; // 数据量 = 2^exp，默认 3 17 即 8B~128KB
constexpr uint64_t DEFAULT_MAX_EXP = 17;
constexpr uint64_t MAX_EXP = 28;

// ---------------- 数据搬运与校验 ----------------
// 每个 block 搬运 DataSize 字节，block 之间按 max(DataSize, BLOCK_STRIDE_BYTES) 排列。
// DataSize 小于 512B 时，block 之间固定留 512B 间隔。
constexpr uint64_t BLOCK_STRIDE_BYTES = 512;

// 校验数据：32 字节块内每 8 字节重复 (块号 << 1 | rank) + PATTERN_BASE，
// 用来区分块号和 rank；PATTERN_BASE 让第 0 块、rank 0 的数据不是全 0。
constexpr uint32_t PATTERN_BLOCK_BYTES = 32U;
constexpr uint64_t PATTERN_BASE = 100ULL;

// Host 下发给 kernel 的上下文；后面紧跟 block_dim 个 uint64_t，存各 block 的 cycles。
struct kernel_context {
    uint64_t src;       // 搬运源地址（read 为对端映射地址，write 为本地地址）
    uint64_t dst;       // 搬运目的地址（read 为本地地址，write 为对端映射地址）
    uint64_t bytes;     // 单个 block 一次搬运的字节数（DataSize）
    uint32_t rounds;    // 计时搬运次数
    uint32_t warmups;   // 计时前的预热搬运次数
    uint32_t block_dim; // block 数，block b 搬运 [b * stride, b * stride + bytes)
    uint32_t sync_each; // 1 = 每次搬运后再做一次全流水同步（时延口径），0 = 不额外同步（带宽口径）
};

} // namespace ubmem_perf_example

#endif // EXAMPLES_ASCCOMM_UBMEM_PERF_DEF_H
