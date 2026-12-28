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
// Adapted from cann/asc-comm aicpu_ts_direct/{sdma,udma}_perftest.
// The same scheduler runs against the AICPU primitives and a CPU test double.
#pragma once

#include "kernel_args.h"

namespace abw::ts {
template <typename Engine>
int32_t runPhase(const Args& a, Report& r, Engine& engine)
{
    if (!r.frequency || !a.bytes || !a.chunk || a.chunk > a.bytes || !a.rounds || !a.depth || a.depth > MaxDepth ||
        (!a.batch && a.depth != 1) || !a.source || !a.destination || !a.timeout || a.bytes > UINT64_MAX / a.rounds) {
        return -7;
    }
    const uint64_t perRound = divideUp(a.bytes, a.chunk);
    const uint64_t count = perRound * a.rounds;
    int32_t rc = 0;
    const uint64_t start = engine.now();
    while (r.operations < count) {
        if (a.batch) {
            rc = engine.begin();
            if (rc != 0)
                return rc;
        }
        const uint64_t left = count - r.operations;
        const uint64_t group = left < a.depth ? left : a.depth;
        for (uint64_t i = 0; i < group; ++i) {
            const uint64_t offset = (r.operations % perRound) * a.chunk;
            const uint64_t size = a.bytes - offset < a.chunk ? a.bytes - offset : a.chunk;
            const uint64_t before = engine.now();
            rc = engine.submit(a, offset, size);
            r.submitTicks += engine.now() - before;
            if (rc != 0)
                break;
            ++r.operations;
        }
        if (rc == 0 && a.op != Operation::Copy)
            rc = engine.drain(a);
        // Leave batch mode even on an earlier submit error.
        if (a.batch) {
            const int32_t end = engine.end();
            if (rc == 0)
                rc = end;
        }
        if (rc == 0)
            rc = engine.wait();
        if (rc != 0)
            return rc;
        ++r.completions;
    }
    r.transferTicks = engine.now() - start;
    return 0;
}

template <typename Engine>
int32_t transfer(const Args& a, Report& r, Engine& engine)
{
    if (!a.depth || a.depth > MaxDepth || !a.rounds || !a.chunk || !a.bytes || !r.frequency ||
        (!a.batch && (a.depth != 1 || a.warmup)) ||
        (a.warmup && (!a.warmDestination || a.warmDestination == a.destination)) ||
        (a.peerSync && (!a.warmup || a.op == Operation::Copy)))
        return -7;
    int32_t rc = engine.wait();
    if (rc != 0)
        return rc;
    if (a.warmup) {
        Args warm = a;
        warm.rounds = a.warmup;
        warm.destination = a.warmDestination;
        Report phase{};
        phase.frequency = r.frequency;
        rc = runPhase(warm, phase, engine);
        r.warmOperations = phase.operations;
        r.warmCompletions = phase.completions;
        if (rc != 0)
            return rc;
        if (a.peerSync) {
            rc = engine.sync(a, WarmupDone);
            if (rc != 0)
                return rc;
            ++r.syncs;
        }
    }
    rc = runPhase(a, r, engine);
    if (rc == 0 && a.peerSync) {
        rc = engine.sync(a, BatchDone);
        if (rc == 0)
            ++r.syncs;
    }
    return rc;
}
} // namespace abw::ts
