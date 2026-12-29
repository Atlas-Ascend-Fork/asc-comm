/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "execution/scheduler.h"
#include "testcase.h"
#include <iostream>
#include <map>
#include <set>

namespace {
using namespace abw;

void require(bool ok, const std::string& why)
{
    if (!ok)
        throw std::runtime_error(why);
}

void checkCatalogue()
{
    Options o;
    o.command = "run";
    o.tests = {"all"};
    o.devices = {0, 1, 2, 3, 4, 5, 6, 7};
    o.samples = 5;
    const auto plans = buildPlans(o);
    Scheduler grouped(plans, true, true), ordered(plans, true, false), isolated(plans, false, true);
    std::set<size_t> seen;
    std::map<std::string, size_t> counts;
    for (size_t i = 0; i < plans.size(); ++i) {
        require(ordered[i].offset == i, "fail-fast reordered a plan");
        require(isolated[i].offset == i && !isolated[i].retainComm, "isolated plan changed");
        const auto& step = grouped[i];
        const auto& p = plans.at(step.offset);
        require(seen.insert(step.offset).second, "duplicate plan");
        require(p.key == plans[i].key && p.bytes == plans[i].bytes, "output boundary crossed");
        if (!step.retainComm) {
            ++counts[p.key];
            continue;
        }
        const auto& next = plans.at(grouped[i + 1].offset);
        require(
            p.index < next.index && p.devices == next.devices && p.route == next.route && p.op == next.op &&
                p.channels == next.channels && p.chunk == next.chunk && p.edges.size() == next.edges.size(),
            "invalid group or unstable plan order");
        if (p.route == Route::Ts)
            require(step.reserveTsWarmup && grouped[i + 1].reserveTsWarmup, "missing TS warmup reservation");
    }
    const std::map<std::string, size_t> expected{
        {"submit_completion", 56}, {"batch_vs_normal", 56}, {"completion_density", 56}, {"queue_pressure", 56},
        {"work_queue", 112},       {"wq_cooperation", 28},  {"aicpu_ts", 120}};
    for (const auto& entry : expected)
        require(counts.at(entry.first) == entry.second, "unexpected group count: " + entry.first);
}

void checkBoundaries()
{
    Plan a;
    a.key = "queue";
    a.route = Route::WqSimt;
    a.op = "write";
    a.devices = {6, 2};
    a.edges = {{0, 0, 1, 64}};
    a.chunk = a.bytes = 64;
    auto shares = [&](const Plan& b) { return Scheduler({a, b}, true, true)[0].retainComm; };
    Plan b = a;
    b.mode = "deferred";
    b.coop = "group";
    b.depth = 4;
    require(shares(b), "compatible WQ variants split");
    b.devices = {2, 6};
    require(!shares(b), "reversed ranks");
    b = a;
    b.edges.front().initiator = 1;
    require(!shares(b), "initiator changed");
    b = a;
    b.channels = 2;
    require(!shares(b), "channel layout changed");
    b = a;
    b.waiver = "skip";
    require(!shares(b), "waiver");
    a.rounds = 300000000;
    require(!shares(a), "cumulative WQ doorbell budget exceeded");
    a.rounds = 1;
    for (auto r : {Route::Runtime, Route::Mte, Route::LoadStore, Route::Ccu}) {
        a.route = r;
        require(!shares(a), "unexpected backend sharing");
    }
    a.route = Route::ChannelSimd;
    a.op = "ack";
    require(!shares(a), "ack");
}
} // namespace

int main()
{
    try {
        checkCatalogue();
        checkBoundaries();
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
