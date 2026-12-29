/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "scheduler.h"
#include <algorithm>
#include <map>
#include <tuple>

namespace abw {
namespace {
bool eligible(const Plan& p)
{
    const auto api = p.path().api;
    return p.waiver.empty() && (api == Api::Channel || api == Api::WorkQueue || p.route == Route::Ts) &&
           (p.op == "read" || p.op == "write" || (p.route == Route::Ts && p.op == "copy"));
}

auto resourceKey(const Plan& p)
{
    // Route fixes the backend, API and programming model. Preserve rank order,
    // edge order and the initiator even for otherwise symmetric transfers.
    std::vector<std::tuple<int, int, int, uint64_t, bool>> edges;
    for (const auto& e : p.edges)
        edges.emplace_back(e.initiator, e.src, e.dst, e.bytes, e.target);
    return std::make_tuple(
        p.devices, p.route, p.link(), p.op, std::move(edges), p.chunk, p.channels, p.blocks, p.profileSubmit, p.samples,
        p.timeout, p.disableAffinity, p.skipVerification, p.window);
}

// A lane owns a queue. Bound the busiest lane over the entire group, including
// warmups. Oversized single plans still go through the backend's own validation.
uint64_t queueBudget(const Plan& p)
{
    if (p.route == Route::Ts)
        return 0;
    if (!p.channels || !p.chunk)
        return UINT32_MAX;
    const uint64_t rounds = p.warmup + uint64_t(p.samples) * p.rounds;
    // WQ SIMT may pad each doorbell with two extra blocks. Channel SIMT
    // commits a batch of 32 requests with one additional block.
    const uint64_t cost = p.route == Route::ChannelSimt ? p.requestsPerChunk() + 1u :
                                                          p.requestsPerChunk() * (p.route == Route::WqSimt ? 3u : 1u);
    uint64_t peak = 0;
    for (const auto& edge : p.edges) {
        if (!edge.bytes)
            return UINT32_MAX;
        const uint64_t chunks = 1 + (edge.bytes - 1) / p.channels / p.chunk;
        if (rounds > UINT32_MAX / cost / chunks)
            return UINT32_MAX;
        peak = std::max(peak, rounds * chunks * cost);
    }
    return peak;
}

struct ExecutionGroup {
    std::vector<size_t> offsets;
    uint64_t budget = 0;
    bool reserveTsWarmup = false;
};
} // namespace

Scheduler::Scheduler(const std::vector<Plan>& plans, bool reuse, bool reorder)
{
    steps_.reserve(plans.size());
    for (size_t i = 0; i < plans.size();) {
        if (!reuse || !eligible(plans[i])) {
            steps_.push_back({i++, false, false});
            continue;
        }
        const auto& first = plans[i];
        std::vector<ExecutionGroup> groups;
        std::map<decltype(resourceKey(first)), size_t> active;
        while (i < plans.size() && plans[i].key == first.key && plans[i].bytes == first.bytes && eligible(plans[i])) {
            const auto& p = plans[i];
            const auto cost = queueBudget(p);
            auto [it, inserted] = active.emplace(resourceKey(p), groups.size());
            if (inserted || (!reorder && it->second != groups.size() - 1) ||
                groups[it->second].budget + cost > UINT32_MAX) {
                it->second = groups.size();
                groups.emplace_back();
            }
            auto& group = groups[it->second];
            group.offsets.push_back(i++);
            group.budget += cost;
            group.reserveTsWarmup |= p.warmupInKernel();
        }
        for (const auto& group : groups)
            for (auto offset : group.offsets)
                steps_.push_back({offset, offset != group.offsets.back(), group.reserveTsWarmup});
    }
}
} // namespace abw
