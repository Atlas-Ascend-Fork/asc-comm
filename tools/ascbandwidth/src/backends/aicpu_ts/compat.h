/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// Adapted from cann/asc-comm aicpu_ts_direct/utils/aicpu_timing.h and udma_perftest.
// Keep all direct entity access here until asc-comm exposes a checked completion API.
#pragma once

#include <driver/ascend_hal.h>
#include <hcomm/hcomm_res_entity_defs.h>
#if __has_include(<base/dlog_pub.h>)
#include <base/dlog_pub.h>
#endif
#include "kernel_args.h"

namespace abw::ts {
inline void trace(bool enabled, const char* stage, int32_t rc = 0)
{
#if __has_include(<base/dlog_pub.h>)
    if (enabled && DlogRecord)
        DlogRecord(HCCL | RUN_LOG_MASK, DLOG_INFO, "[ascbandwidth] TS %s rc=%d", stage, rc);
#else
    (void)enabled;
    (void)stage;
    (void)rc;
#endif
}

inline uint64_t counter()
{
    uint64_t value;
    asm volatile("isb; mrs %0, cntvct_el0" : "=r"(value)::"memory");
    return value;
}

inline uint64_t frequency()
{
    uint64_t value;
    asm volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return value;
}

// HCOMM can normalize COMM_ENGINE_AICPU_TS to COMM_ENGINE_AICPU + THREAD_TYPE_TS.
inline bool isAicpu(CommEngine engine) { return engine == COMM_ENGINE_AICPU_TS || engine == COMM_ENGINE_AICPU; }

// A UDMA drain with unpopulated reserved slots can return success without a wait.
inline bool hasDrainResources(ChannelHandle handle)
{
    const auto* c = reinterpret_cast<const ChannelEntity*>(handle);
    if (!c || c->abiHeader.version != HCOMM_CHANNEL_ENTITY_VERSION ||
        c->abiHeader.magicWord != HCOMM_CHANNEL_ENTITY_MAGIC_WORD || c->abiHeader.size < sizeof(*c) ||
        !isAicpu(c->engine) || c->protocol != COMM_PROTOCOL_UB_CTP || !c->localNotifyNum || !c->localNotifyAddr ||
        !c->remoteBufferNum || !c->remoteBufferAddr) {
        return false;
    }
    const auto& notify = c->localNotifyAddr[0];
    const auto& buffer = c->remoteBufferAddr[0];
    return notify.type == REGED_NOTIFY_RMA_RT && notify.notifyInfo.rmaRt.size && buffer.type == REGED_BUFFER_RMA &&
           buffer.bufferInfo.rma.size;
}

class Completion {
public:
    int32_t initialize(const Args& args, Report& report)
    {
        const auto* t = reinterpret_cast<const HcommThreadEntity*>(args.thread);
        if (!t || t->abiHeader.version != HCOMM_THREAD_ENTITY_VERSION ||
            t->abiHeader.magicWord != HCOMM_THREAD_ENTITY_MAGIC_WORD || t->abiHeader.size < sizeof(*t) ||
            !isAicpu(t->engine) || t->threadType != THREAD_TYPE_TS || !t->sqContextAddr ||
            t->sqContextAddr->type != HCOMM_THREAD_SQ_CONTEXT_TYPE_RTSQ) {
            return -1;
        }
        if (args.op != Operation::Copy && !hasDrainResources(args.channel))
            return -2;
        auto& p = report.probe;
        p.physical = t->devInfo.devPhyId;
        driverStatus = drvGetLocalDevIDByHostDevID(p.physical, &device_);
        if (driverStatus != 0)
            return -3;
        const auto& context = t->sqContextAddr->contextInfo.rtsqContext;
        queue_ = context.sqId;
        p.local = device_;
        p.stream = context.streamId;
        p.queue = queue_;
        p.publishedDepth = context.sqDepth;
        // Match HCOMM RtsqBase construction. Query only this thread's assigned
        // queue. Collect all four statuses before returning a preflight error.
        uint32_t lo = 0, hi = 0;
        p.headRc = query(DRV_SQCQ_PROP_SQ_HEAD, p.head);
        p.tailRc = query(DRV_SQCQ_PROP_SQ_TAIL, p.tail);
        p.depthRc = query(DRV_SQCQ_PROP_SQ_DEPTH, p.depth);
        p.baseRc = query(DRV_SQCQ_PROP_SQ_BASE, lo, &hi);
        if (p.headRc || p.tailRc || p.depthRc || p.baseRc) {
            int32_t failure = p.headRc ? -5 : p.tailRc ? -4 : p.depthRc ? -10 : -8;
            driverStatus = p.headRc ? p.headRc : p.tailRc ? p.tailRc : p.depthRc ? p.depthRc : p.baseRc;
            report.unsupported = knownUnavailable(p.headRc) && knownUnavailable(p.tailRc) &&
                                 knownUnavailable(p.depthRc) && knownUnavailable(p.baseRc);
            return failure;
        }
        // Never use another process's virtual address, even when its queue
        // head and tail happen to be readable.
        const uint64_t base = (static_cast<uint64_t>(hi) << 32) | lo;
        if (!base || (context.sqBaseAddr && context.sqBaseAddr != base)) {
            report.unsupported = base != 0 && context.sqBaseAddr != base;
            return -9;
        }
        if (!p.depth || (p.publishedDepth && p.depth != p.publishedDepth) || p.head >= p.depth || p.tail >= p.depth)
            return -11;
        if (args.op == Operation::Copy) {
            if (!fitsBatch(args, p.depth))
                return -12;
        } else {
            const auto& channel = *reinterpret_cast<const ChannelEntity*>(args.channel);
            if (!channel.sqNum || !channel.sqContextAddr || channel.sqContextAddr[0].type != SQ_CONTEXT_TYPE_UB_JFS)
                return -12;
            const auto& q = channel.sqContextAddr[0].contextInfo.ubJfs;
            report.jfsDepth = q.sqDepth;
            const auto limit = args.op == Operation::Read ? q.maxReadSize : q.maxWriteSize;
            if (!fitsBatch(
                    args, p.depth, q.sqDepth, limit, q.maxReadSize, channel.remoteBufferAddr[0].bufferInfo.rma.size))
                return -12;
        }
        start_ = counter();
        budget_ = report.frequency * args.timeout;
        return 0;
    }

    // Query only after publishing this group. UDMA has an explicit channel drain
    // on this same queue, so the tail includes its completion wait.
    int32_t wait()
    {
        uint32_t head = 0, tail = 0;
        driverStatus = query(DRV_SQCQ_PROP_SQ_TAIL, tail);
        if (driverStatus != 0)
            return -4;
        while (counter() - start_ < budget_) {
            driverStatus = query(DRV_SQCQ_PROP_SQ_HEAD, head);
            if (driverStatus != 0)
                return -5;
            if (head == tail)
                return 0;
        }
        return -6;
    }

    int32_t driverStatus{};

private:
    static bool knownUnavailable(int32_t rc)
    {
        return rc == DRV_ERROR_NONE || rc == DRV_ERROR_NOT_SUPPORT || rc == DRV_ERROR_OPER_NOT_PERMITTED ||
               rc == DRV_ERROR_RUN_IN_ILLEGAL_CPU;
    }

    int32_t query(drvSqCqPropType_t property, uint32_t& low, uint32_t* high = nullptr) const
    {
        halSqCqQueryInfo q{};
        q.type = DRV_NORMAL_TYPE;
        q.tsId = 0;
        q.cqId = 0;
        q.sqId = queue_;
        q.prop = property;
        const int32_t rc = halSqCqQuery(device_, &q);
        if (!rc) {
            low = q.value[0];
            if (high)
                *high = q.value[1];
        }
        return rc;
    }

    uint32_t device_{}, queue_{};
    uint64_t start_{}, budget_{};
};
} // namespace abw::ts
