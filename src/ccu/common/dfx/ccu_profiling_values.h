/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ASC_COMM_CCU_PROFILING_VALUES_H
#define ASC_COMM_CCU_PROFILING_VALUES_H

#include <cstdint>

namespace asc::ccu_profiling::common {

// msprof 上报协议中的无效值与固定模式值。1.0 数据面与 2.0 runtime 必须使用同一份定义，
// 协议变更时只改这里。
//
// 拿不到来源的字段一律填无效值，不填 0：0 会被 msprof 当成真实的编号，
// 导致时间线关联到错误的任务。
constexpr uint32_t kInvalidU32 = 0xFFFFFFFFU;           // 无来源 uint32 字段
constexpr uint64_t kInvalidU64 = 0xFFFFFFFFFFFFFFFFULL; // 无来源 uint64 字段
constexpr uint16_t kInvalidU16 = 0xFFFFU;               // 无来源 uint16 字段
constexpr uint8_t kInvalidU8 = 0xFFU;                   // 无来源 uint8 字段

constexpr uint8_t kWorkFlowModeOpBase = 1U; // 单算子直调模式

// msprof 附加信息的明细类型（MSPROF_REPORT_HCCL_NODE_LEVEL 下）。
// 类型名与编号是 msprof 侧解析 payload 的键，两处必须同时一致。
constexpr uint32_t kCcuTaskInfo = 14U;       // "ccu_task_info"
constexpr uint32_t kCcuWaitSignalInfo = 15U; // "ccu_wait_signal_info"
constexpr uint32_t kCcuGroupInfo = 16U;      // "ccu_group_info"
constexpr uint32_t kHcclTaskInfo = 0U;       // "hccl_info"

} // namespace asc::ccu_profiling::common

#endif // ASC_COMM_CCU_PROFILING_VALUES_H
