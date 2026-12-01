/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_PERFTEST_AICPU_TIMING_H
#define ASCCOMM_PERFTEST_AICPU_TIMING_H

#include <cstdint>
#include <ctime>
#include <asccomm/asccomm_result.h>
#include <driver/ascend_hal.h>
#include <hcomm/hcomm_res_entity_defs.h>
#include "common.h"

namespace asccomm_perftest {
inline uint64_t NowNs()
{
    timespec ts = {};
    (void)clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + static_cast<uint64_t>(ts.tv_nsec);
}

static inline void AsmCntvc(uint64_t& tick) { asm volatile("mrs %0, cntvct_el0" : "=r"(tick)); }

static inline void AsmCntfrq(uint64_t& freqHz) { asm volatile("mrs %0, cntfrq_el0" : "=r"(freqHz)); }

inline asccomm_result WaitForLocalRtsq(const HcommThreadEntity& thread)
{
    uint32_t devId = 0;
    const auto ret = drvGetLocalDevIDByHostDevID(thread.devInfo.devPhyId, &devId);
    if (ret != 0) {
        HCCL_ERROR("[AICPU_PERFTEST] resolve device[%u] failed, ret[%d]", thread.devInfo.devPhyId, ret);
        return ASCCOMM_E_INTERNAL;
    }

    halSqCqQueryInfo query{};
    query.sqId = thread.sqContextAddr->contextInfo.rtsqContext.sqId;
    query.type = DRV_NORMAL_TYPE;
    query.prop = DRV_SQCQ_PROP_SQ_TAIL;
    const auto querySq = [&]() -> asccomm_result {
        const auto status = halSqCqQuery(devId, &query);
        if (status != 0) {
            HCCL_ERROR(
                "[AICPU_PERFTEST] query device[%u] sqId[%u] prop[%u] failed, ret[%d]", devId, query.sqId, query.prop,
                status);
            return ASCCOMM_E_INTERNAL;
        }
        return ASCCOMM_SUCCESS;
    };
    CHK_RET(querySq());
    const uint32_t tail = query.value[0];
    query.prop = DRV_SQCQ_PROP_SQ_HEAD;
    const uint64_t deadline = NowNs() + CUSTOM_TIMEOUT * 1000000000ULL;
    do {
        CHK_RET(querySq());
        if (query.value[0] == tail) {
            return ASCCOMM_SUCCESS;
        }
    } while (NowNs() < deadline);
    HCCL_ERROR(
        "[AICPU_PERFTEST] local RTSQ timeout, device[%u] sqId[%u] head[%u] tail[%u]", devId, query.sqId, query.value[0],
        tail);
    return ASCCOMM_E_TIMEOUT;
}
} // namespace asccomm_perftest
#endif
