/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// 任务内部账本：下发时记账，错误回传时按 taskId 查账。仓内私有，环形覆盖。
#ifndef ASCCOMM_TASK_LEDGER_H
#define ASCCOMM_TASK_LEDGER_H

#include <stdint.h>

// 取值：与 hcomm TaskParamTypeVal 语义一致的沿用其值，其余取 27+ 避开 hcomm 表（0~26）
enum : uint8_t {
    ASCCOMM_TASK_KIND_SDMA = 0,
    ASCCOMM_TASK_KIND_REDUCE_INLINE = 2,
    ASCCOMM_TASK_KIND_NOTIFY_RECORD = 4,
    ASCCOMM_TASK_KIND_NOTIFY_WAIT = 5,
    ASCCOMM_TASK_KIND_ADDR_NOTIFY_WAIT = 27,
    ASCCOMM_TASK_KIND_ADDR_NOTIFY_RECORD = 28,
    ASCCOMM_TASK_KIND_WRITE_VALUE = 32,
    ASCCOMM_TASK_KIND_UB = 16,
};

// 任务账目：taskId 为对账键，其余为错误报告所需参数
struct AsccommTaskRecord {
    uint32_t sqId;   // RTSQ 队列号
    uint32_t taskId; // 32 位全量 taskId（对账键，低 16 位含 streamId）
    uint8_t taskKind;
    uint8_t reduceOp;  // reduce 类任务的规约算子（Asc::ReduceOp 底层值）
    uint32_t notifyId; // notify 类任务的 notifyId；非 notify 类 0
    uint64_t srcAddr;  // 搬运类任务源地址；非搬运类 0
    uint64_t dstAddr;  // 搬运类任务目的地址；非搬运类 0
    uint64_t size;     // 搬运字节数；非搬运类 0
    uint32_t jettyId;  // UB 门铃 jetty；非 UB 类 0
};

// 记账（build 之后、launch 之前调用），best-effort 不阻断提交
void asccomm_ledger_record(const AsccommTaskRecord& record);

// 按 taskId 查账，命中拷出返回 true（拷贝规避覆盖竞态）
bool asccomm_ledger_lookup(uint32_t taskId, AsccommTaskRecord& out);

// 打印出错任务的前 count 条前序任务（最新在前，notify 超时诊断用）
void asccomm_ledger_print_preceding(uint32_t taskId, uint32_t count);

#endif // ASCCOMM_TASK_LEDGER_H
