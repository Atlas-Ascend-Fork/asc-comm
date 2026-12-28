/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "schedule.h"
#include "loader.h"

#include <array>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {
using namespace abw::ts;

void expect(bool ok, const char* what)
{
    if (!ok)
        throw std::runtime_error(what);
}

struct Probe {
    std::string trace;
    uint64_t clock{}, bytes{};
    char fail{};
    uint64_t now() const { return clock; }
    int32_t step(char kind)
    {
        trace += kind;
        clock += kind == 'S' ? 3 : 1;
        return kind == fail ? 17 : 0;
    }
    int32_t wait() { return step('W'); }
    int32_t sync(const Args&, uint32_t index) { return step(index == WarmupDone ? 'P' : 'F'); }
    int32_t begin() { return step('B'); }
    int32_t end() { return step('E'); }
    int32_t drain(const Args&) { return step('D'); }
    int32_t submit(const Args& a, uint64_t offset, uint64_t size)
    {
        expect(offset == bytes % a.bytes && size <= a.chunk && size <= a.bytes - offset, "bad fragment");
        std::memcpy(
            reinterpret_cast<void*>(a.destination + offset), reinterpret_cast<const void*>(a.source + offset), size);
        bytes += size;
        return step('S');
    }
};

void exercise(Operation op, uint32_t depth, const std::string& expected, char fail = 0)
{
    std::array<uint8_t, 10> source{1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, destination{};
    Args a{};
    a.op = op;
    a.source = reinterpret_cast<uint64_t>(source.data());
    a.destination = reinterpret_cast<uint64_t>(destination.data());
    a.bytes = source.size();
    a.chunk = 4;
    a.rounds = 2;
    a.batch = depth != 1;
    a.depth = depth;
    a.timeout = 1;
    a.epoch = 5;
    Report r{};
    r.epoch = a.epoch;
    r.version = KernelVersion;
    r.frequency = 1000000000;
    Probe probe;
    probe.fail = fail;
    r.status = transfer(a, r, probe);
    expect(probe.trace == expected, "incorrect wait/drain/batch ordering");
    if (fail || !depth || depth > MaxDepth) {
        expect(r.status == (fail ? 17 : -7) && !completed(a, r), "failed group published");
        return;
    }
    expect(source == destination && probe.bytes == 20, "payload or tail missing");
    expect(completed(a, r) && r.operations == 6, "missing completion");
    expect(r.submitTicks == 18 && r.transferTicks == probe.clock - 1, "incorrect timing boundary");
    Report invalid = r;
    invalid.frequency = 0;
    expect(!completed(a, invalid), "missing timer frequency accepted");
    invalid = r;
    invalid.transferTicks = invalid.submitTicks - 1;
    expect(!completed(a, invalid), "kernel interval shorter than submissions accepted");
    invalid.transferTicks = invalid.submitTicks = 0;
    expect(!completed(a, invalid), "empty kernel interval accepted");
    ++r.epoch;
    expect(!completed(a, r), "stale completion accepted");
    --r.epoch;
    --r.completions;
    expect(!completed(a, r), "partial completion accepted");
}

void peak(Operation op, bool peerSync, char fail = 0)
{
    uint8_t src = 7, warm = 0, dst = 0;
    Args a{};
    a.op = op;
    a.bytes = a.chunk = a.timeout = a.batch = 1;
    a.rounds = a.depth = 1000;
    a.warmup = 100;
    a.peerSync = peerSync;
    a.source = reinterpret_cast<uint64_t>(&src);
    a.destination = reinterpret_cast<uint64_t>(&dst);
    a.warmDestination = reinterpret_cast<uint64_t>(&warm);
    Report r{};
    r.version = KernelVersion;
    r.frequency = 1000000000;
    Probe probe;
    probe.fail = fail;
    r.status = transfer(a, r, probe);
    if (fail) {
        expect(!completed(a, r) && r.status == 17, "failed phase accepted");
        expect(fail == 'F' || (!dst && !r.operations), "measured phase after warmup failure");
        return;
    }
    const std::string tail = op == Operation::Copy ? "EW" : "DEW";
    expect(
        probe.trace == "WB" + std::string(100, 'S') + tail + (peerSync ? "P" : "") + "B" + std::string(1000, 'S') +
                           tail + (peerSync ? "F" : ""),
        "batch order");
    expect(warm == src && dst == src && completed(a, r), "peak data or completion");
    expect(r.submitTicks == 3000 && r.transferTicks == 3001 + tail.size(), "warmup or sync included in kernel time");
    --r.warmOperations;
    expect(!completed(a, r), "missing warmup accepted");
    if (op == Operation::Copy) {
        expect(fitsBatch(a, 1001) && !fitsBatch(a, 1000), "SDMA ring reserve");
    } else {
        expect(
            fitsBatch(a, 1003, 1001, 1, 1, 1) && !fitsBatch(a, 1002, 1001, 1, 1, 1) &&
                !fitsBatch(a, 1003, 1000, 1, 1, 1) && !fitsBatch(a, 1003, 1001, 0, 1, 1),
            "UDMA resource budget");
        a.chunk = a.bytes = 2;
        expect(!fitsBatch(a, 2049, 1024, 1, 1, 1), "split requests exceed JFS");
    }
}
} // namespace

int main()
{
    expect(useStandardLoader(nullptr) && useStandardLoader("standard"), "standard must be the default");
    expect(!useStandardLoader("custom"), "explicit custom loader ignored");
    for (auto mode : {"", "unknown"}) {
        try {
            useStandardLoader(mode);
            throw std::runtime_error("invalid loader accepted");
        } catch (const std::invalid_argument&) {
        }
    }
    peak(Operation::Copy, false);
    peak(Operation::Read, false);
    peak(Operation::Read, true);
    peak(Operation::Write, true);
    for (char fail : {'S', 'P', 'F'})
        peak(Operation::Write, true, fail);
    exercise(Operation::Copy, 1, "WSWSWSWSWSWSW");
    exercise(Operation::Copy, 4, "WBSSSSEWBSSEW");
    exercise(Operation::Read, 1, "WSDWSDWSDWSDWSDWSDW");
    exercise(Operation::Write, 4, "WBSSSSDEWBSSDEW");
    exercise(Operation::Read, MaxDepth, "WBSSSSSSDEW");
    exercise(Operation::Read, 4, "WBSE", 'S');
    exercise(Operation::Write, 4, "WBSSSSDE", 'D');
    exercise(Operation::Write, 4, "WBSSSSDE", 'E');
    exercise(Operation::Write, 0, "");
    exercise(Operation::Write, MaxDepth + 1, "");
}
