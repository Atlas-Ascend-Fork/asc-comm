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
#pragma once

#include <cstdint>

namespace abw::aiv {

// One block per independent channel, with a private slice of the requested payload.
enum class Operation : uint32_t { Read, Write, Request, Reply };
enum class Method : uint32_t { Immediate, ImmediateTail, Deferred, Batch, WorkQueue, DeferredQueue };
enum Status : int32_t {
    Ok = 0,
    NotRun = -101,
    Capacity = -102,
    AckTimeout = -103,
    AckSequence = -104,
};
constexpr uint32_t MaxChunk = 256U * 1024U * 1024U;
// A read/write occupies one 64 B WQEBB. Keep the largest batch workspace at 64 KiB.
constexpr uint32_t MaxDepth = 1024;
constexpr uint64_t CyclesPerSecond = 1000000000ULL; // Ascend 950 system counter, not the vector clock.

// Each group drains before the next one starts. Only the final request of a
// tail-completion group consumes a CQ entry.
#if defined(__NPU_ARCH__)
__aicore__
#endif
constexpr bool
fitsQueue(Method method, Operation op, uint32_t depth, uint64_t requests, uint32_t sq, uint32_t cq)
{
    if (!depth || depth > MaxDepth || !requests)
        return false;
    if (op == Operation::Request || op == Operation::Reply)
        return sq >= (op == Operation::Request ? 2U : 1U) && cq >= 1U;
    const uint32_t group = requests < depth ? static_cast<uint32_t>(requests) : depth;
    const bool tail = method == Method::ImmediateTail || method == Method::Deferred || method == Method::Batch;
    return group <= sq && (tail ? 1U : group) <= cq;
}

struct Lane {
    uint64_t channel;
    uint64_t src;
    uint64_t dst;
    uint64_t bytes;
    uint64_t localSignal;
    uint64_t remoteSignal;
    uint64_t sequenceBase;
    uint64_t timeoutCycles;
    uint64_t submitCycles;
    uint64_t ackCycles;
    uint64_t completed;
    uint32_t chunk;
    uint32_t depth;
    Operation operation;
    uint32_t sqDepth;
    uint32_t cqDepth;
    uint32_t profileSubmit;
    int32_t status;
    uint64_t reserved;
};
static_assert(sizeof(Lane) == 128, "Host and device must agree on lane stride");

void launchSimtChannel(void* stream, void* lanes, uint32_t count, uint32_t rounds);
void launchSimtWq(void* stream, void* lanes, uint32_t count, uint32_t rounds, Method method, uint32_t coop);
void launch(void* stream, void* lanes, uint32_t count, uint32_t rounds, Method method, bool ack);
} // namespace abw::aiv
