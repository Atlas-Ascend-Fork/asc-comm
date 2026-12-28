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
constexpr uint64_t KernelVersion = 0x4142575453000003ULL;
constexpr uint32_t MaxDepth = 64;
enum class Operation : uint32_t { Copy, Read, Write };

struct Args {
    uint64_t version;
    uint64_t thread, trace, channel;
    uint64_t source, destination, bytes, chunk, report;
    uint32_t rounds, depth, timeout, batch;
    Operation op;
    uint32_t epoch;
};
static_assert(sizeof(Args) == 96);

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
};
static_assert(sizeof(Report) == 112);

inline uint64_t divideUp(uint64_t size, uint64_t step) { return 1 + (size - 1) / step; }

inline bool completed(const Args& a, const Report& r)
{
    if (!a.bytes || !a.chunk || !a.rounds || !a.depth || a.bytes > UINT64_MAX / a.rounds)
        return false;
    const uint64_t expected = divideUp(a.bytes, a.chunk) * a.rounds;
    return r.status == 0 && r.version == KernelVersion && r.epoch == a.epoch && r.operations == expected &&
           r.completions == divideUp(expected, a.depth) && r.frequency && r.transferTicks &&
           r.transferTicks >= r.submitTicks;
}
} // namespace abw::ts
