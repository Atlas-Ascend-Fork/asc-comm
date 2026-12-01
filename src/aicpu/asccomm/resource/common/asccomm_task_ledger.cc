/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// 任务内部账本实现：taskId 分桶环形队列，桶内互斥

#include <mutex>

#include "asccomm_task_ledger.h"
#include "asccomm_log.h"

namespace {

constexpr uint32_t LEDGER_BUCKET_CNT = 32;    // 桶数（taskId 哈希取模）
constexpr uint32_t LEDGER_BUCKET_DEPTH = 128; // 每桶容量，写满绕回覆盖

struct LedgerBucket {
    std::mutex mtx;
    uint32_t head = 0; // 下一个写入位置
    AsccommTaskRecord records[LEDGER_BUCKET_DEPTH] = {};
};

inline uint32_t BucketIndexOf(uint32_t taskId) { return taskId % LEDGER_BUCKET_CNT; }

const char* LedgerTaskKindName(uint8_t kind)
{
    switch (kind) {
        case ASCCOMM_TASK_KIND_SDMA:
            return "SDMA";
        case ASCCOMM_TASK_KIND_REDUCE_INLINE:
            return "REDUCE_INLINE";
        case ASCCOMM_TASK_KIND_NOTIFY_RECORD:
            return "NOTIFY_RECORD";
        case ASCCOMM_TASK_KIND_NOTIFY_WAIT:
            return "NOTIFY_WAIT";
        case ASCCOMM_TASK_KIND_ADDR_NOTIFY_WAIT:
            return "ADDR_NOTIFY_WAIT";
        case ASCCOMM_TASK_KIND_ADDR_NOTIFY_RECORD:
            return "ADDR_NOTIFY_RECORD";
        case ASCCOMM_TASK_KIND_WRITE_VALUE:
            return "WRITE_VALUE";
        case ASCCOMM_TASK_KIND_UB:
            return "UB";
        default:
            return "UNKNOWN";
    }
}

LedgerBucket g_buckets[LEDGER_BUCKET_CNT];

} // namespace

void asccomm_ledger_record(const AsccommTaskRecord& record)
{
    LedgerBucket& bucket = g_buckets[BucketIndexOf(record.taskId)];
    std::lock_guard<std::mutex> lock(bucket.mtx);
    bucket.records[bucket.head] = record;
    bucket.head = (bucket.head + 1) % LEDGER_BUCKET_DEPTH;
}

bool asccomm_ledger_lookup(uint32_t taskId, AsccommTaskRecord& out)
{
    LedgerBucket& bucket = g_buckets[BucketIndexOf(taskId)];
    std::lock_guard<std::mutex> lock(bucket.mtx);
    // 逆向扫描（最新优先）：head-1 为最新记录，依次回退
    for (uint32_t i = 0; i < LEDGER_BUCKET_DEPTH; ++i) {
        const uint32_t idx = (bucket.head + LEDGER_BUCKET_DEPTH - 1 - i) % LEDGER_BUCKET_DEPTH;
        const AsccommTaskRecord& rec = bucket.records[idx];
        if (rec.taskId == taskId) {
            out = rec;
            return true;
        }
    }
    return false;
}

void asccomm_ledger_print_preceding(uint32_t taskId, uint32_t count)
{
    LedgerBucket& bucket = g_buckets[BucketIndexOf(taskId)];
    std::lock_guard<std::mutex> lock(bucket.mtx);
    // 找到出错任务的槽位
    int foundIdx = -1;
    for (uint32_t i = 0; i < LEDGER_BUCKET_DEPTH; ++i) {
        const uint32_t idx = (bucket.head + LEDGER_BUCKET_DEPTH - 1 - i) % LEDGER_BUCKET_DEPTH;
        if (bucket.records[idx].taskId == taskId) {
            foundIdx = static_cast<int>(idx);
            break;
        }
    }
    if (foundIdx < 0) {
        return;
    }
    // 从出错位置向前走 count 条（最新在前）
    for (uint32_t i = 1; i <= count; ++i) {
        const uint32_t idx = (foundIdx + LEDGER_BUCKET_DEPTH - i) % LEDGER_BUCKET_DEPTH;
        const AsccommTaskRecord& rec = bucket.records[idx];
        if (rec.taskId == 0) {
            break; // 空槽（桶未写满或覆盖后到底）
        }
        ASCCOMM_INFO(
            "[asccomm task context] #%u kind[%s] taskId[%u] srcAddr[0x%llx] dstAddr[0x%llx] size[%llu]", i,
            LedgerTaskKindName(rec.taskKind), rec.taskId, static_cast<unsigned long long>(rec.srcAddr),
            static_cast<unsigned long long>(rec.dstAddr), static_cast<unsigned long long>(rec.size));
    }
}
