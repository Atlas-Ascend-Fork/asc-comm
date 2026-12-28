/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#pragma once

#include <cstdint>

namespace abw::ts {
// The Host and AICPU may have different architectures. Keep the wire format fixed-width.
constexpr uint64_t KernelVersion = 0x4142575453000004ULL;
constexpr uint32_t MaxDepth = 1000;
constexpr uint32_t WarmupDone = 2;
constexpr uint32_t BatchDone = 3;
enum class Operation : uint32_t { Copy, Read, Write };

struct Args {
    uint64_t version;
    uint64_t thread, trace, channel;
    uint64_t source, destination, bytes, chunk, report;
    uint32_t rounds, depth, timeout, batch;
    Operation op;
    uint32_t epoch;
    uint64_t warmDestination;
    uint32_t warmup, peerSync;
};
static_assert(sizeof(Args) == 112);

struct QueueProbe {
    uint32_t physical, local, stream, queue;
    uint32_t head, tail, depth, publishedDepth;
    int32_t headRc, tailRc, depthRc, baseRc;
};

struct Report {
    uint64_t version;
    uint64_t operations, completions;
    uint64_t frequency, submitTicks, transferTicks;
    uint32_t epoch;
    int32_t status;
    int32_t driverStatus;
    uint32_t unsupported;
    QueueProbe probe;
    uint64_t warmOperations, warmCompletions;
    uint32_t jfsDepth, syncs;
};
static_assert(sizeof(Report) == 136);

inline uint64_t divideUp(uint64_t size, uint64_t step) { return 1 + (size - 1) / step; }

// A TS thread starts each group on an empty RTSQ. Leave one ring slot free.
// UDMA adds a drain doorbell and a local notify wait. There is no TS JFC.
inline bool fitsBatch(
    const Args& a, uint32_t rtsqDepth, uint32_t jfsDepth = 0, uint32_t maxRequest = 0, uint32_t maxRead = 0,
    uint64_t drainBytes = 0)
{
    const uint64_t rounds = a.rounds > a.warmup ? a.rounds : a.warmup;
    if (!a.depth || a.depth > MaxDepth || !rounds || !a.bytes || !a.chunk || a.chunk > a.bytes ||
        a.bytes > UINT64_MAX / rounds)
        return false;
    const uint64_t requests = divideUp(a.bytes, a.chunk) * rounds;
    const uint64_t count = requests < a.depth ? requests : a.depth;
    if (a.op == Operation::Copy)
        return count * divideUp(a.chunk, UINT32_MAX) < rtsqDepth;
    if (count + 2 >= rtsqDepth || !maxRequest || !maxRead || !drainBytes)
        return false;
    const uint64_t drain = divideUp(drainBytes, maxRead);
    return drain < jfsDepth && divideUp(a.chunk, maxRequest) <= (jfsDepth - drain) / count;
}

inline bool completed(const Args& a, const Report& r)
{
    if (!a.bytes || !a.chunk || !a.rounds || !a.depth || a.bytes > UINT64_MAX / a.rounds ||
        (a.warmup && a.bytes > UINT64_MAX / a.warmup))
        return false;
    const uint64_t expected = divideUp(a.bytes, a.chunk) * a.rounds;
    const uint64_t warm = divideUp(a.bytes, a.chunk) * a.warmup;
    if (r.warmOperations != warm || r.warmCompletions != (warm ? divideUp(warm, a.depth) : 0) ||
        r.syncs != (a.peerSync ? 2U : 0U))
        return false;
    return r.status == 0 && r.version == KernelVersion && r.epoch == a.epoch && r.operations == expected &&
           r.completions == divideUp(expected, a.depth) && r.frequency && r.transferTicks &&
           r.transferTicks >= r.submitTicks;
}
} // namespace abw::ts
