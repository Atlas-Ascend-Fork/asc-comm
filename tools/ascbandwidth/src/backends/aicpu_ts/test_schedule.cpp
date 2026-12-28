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
    ++r.epoch;
    expect(!completed(a, r), "stale completion accepted");
    --r.epoch;
    --r.completions;
    expect(!completed(a, r), "partial completion accepted");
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
