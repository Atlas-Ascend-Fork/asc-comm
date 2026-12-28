/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "testcase.h"
#include <algorithm>
#include <set>
#include <tuple>
namespace abw {
namespace {
bool matches(const std::vector<std::string>& options, const std::string& value)
{
    return options.empty() || std::find(options.begin(), options.end(), value) != options.end();
}
bool configure(Plan& p, const Options& o, const Testcase& c, const Variant& v, uint64_t bytes)
{
    p.key = c.key;
    p.route = v.route;
    p.op = v.op;
    p.coop = v.coop;
    p.mode = v.mode;
    p.cqe = v.cqe;
    const auto& path = p.path();
    if (!matches(o.engines, name(path.engine)) || !matches(o.models, name(path.model)) ||
        !matches(o.apis, name(path.api)) || !matches(o.protocols, p.protocol()) ||
        !matches(o.transports, p.transport()) || !matches(o.ops, p.op) || !matches(o.coops, p.coop))
        return false;
    const bool queue = path.api == Api::Channel || path.api == Api::WorkQueue;
    if ((!o.modes.empty() && !queue && p.route != Route::Ts) || !matches(o.modes, p.mode))
        return false;
    if ((v.optionalMode && o.modes.empty()) || (v.optionalCoop && o.coops.empty()))
        return false;
    if (p.route == Route::Ts && p.mode == "immediate" && o.depth > 1)
        return false;
    if (p.route == Route::WqSimt && p.mode == "deferred")
        p.cqe = "tail";
    if (queue && p.cqe == "auto")
        p.cqe = path.api == Api::Channel && p.mode != "immediate" ? "tail" : "every";
    if (!matches(o.cqes, "auto") && (!queue || !matches(o.cqes, p.cqe)))
        return false;
    if ((o.tile && p.route != Route::Mte) || (o.blocks && path.api != Api::Direct) || (o.channels && !queue) ||
        (o.depth && !queue && p.route != Route::Ts))
        return false;
    p.bytes = c.fixedSize ? 32 : bytes;
    p.chunk = std::min<uint64_t>(p.bytes, o.chunk ? o.chunk : 128u << 20);
    p.blocks = o.blocks ? o.blocks : v.blocks;
    p.depth = o.depth ? o.depth : v.depth;
    p.channels = o.channels ? o.channels : v.channels;
    p.tile = o.tile ? o.tile : 16384;
    p.profileSubmit = v.profileSubmit;
    p.matrix = c.matrix;
    p.rounds = o.rounds ? o.rounds : c.rounds;
    p.warmup = o.warmup.value_or(c.warmup);
    if (v.bandwidthRounds) {
        // Bound large transfers to about 1 GiB per flow, without going below
        // the original sample length or changing explicit user requests.
        constexpr uint64_t sampleBytes = 1ULL << 30;
        if (!o.rounds) {
            const uint32_t budget = sampleBytes / p.bytes;
            p.rounds = std::clamp(budget, c.rounds, v.bandwidthRounds);
        }
        if (!o.blocks && p.route == Route::Mte && p.bytes % (32 * p.blocks))
            p.blocks = 1; // Keep small 32 B aligned sizes usable.
        if (!o.depth && (queue || p.route == Route::Ts)) {
            const uint64_t requests = (1 + (p.bytes - 1) / p.chunk) * p.rounds;
            p.depth = std::min<uint64_t>(p.depth, requests);
        }
    }
    p.samples = o.samples;
    p.timeout = o.timeout;
    if (p.op == "event") {
        p.rounds = 1;
        p.warmup = std::min(1u, p.warmup);
    }
    p.verbose = o.verbose;
    p.skipVerification = o.skipVerification;
    p.disableAffinity = o.disableAffinity;
    p.useMean = o.useMean;
    return true;
}
// The catalogue uses representative ranks only when the caller supplies no topology.
Plans expand(const Options& o, Cases* listing)
{
    if (o.devices.empty())
        throw std::invalid_argument("Specify --devices for offline planning");
    Plans out;
    auto append = [&](Plan p) {
        if (out.size() >= 16384)
            throw std::invalid_argument("Too many plans, narrow the selection");
        p.index = static_cast<uint32_t>(out.size() + 1);
        out.push_back(std::move(p));
    };
    for (auto c : selectCases(o)) {
        const auto start = out.size();
        const bool shortGroup = o.devices.size() < c.minRanks;
        if (shortGroup && !c.explicitSelection)
            continue;
        auto devices = o.devices;
        if (shortGroup)
            devices.resize(c.minRanks);
        auto sizes = o.sizes;
        if (sizes.empty() || c.fixedSize)
            sizes = {c.bytes};
        std::string rejection;
        std::set<std::tuple<
            Devices, Route, std::string, std::string, std::string, std::string, uint64_t, uint32_t, uint32_t, uint32_t,
            bool, bool>>
            seen;
        for (auto bytes : sizes) {
            const auto beforeSize = out.size();
            rejection.clear();
            bool waived = false;
            for (const auto& v : c.variants) {
                for (const auto& ranks : participants(devices, v.topology)) {
                    Plan b;
                    b.devices = ranks;
                    if (!configure(b, o, c, v, bytes))
                        continue;
                    auto reason = invalidConfiguration(b);
                    if (!reason.empty()) {
                        rejection = reason;
                        continue;
                    }
                    if (shortGroup) {
                        // Validate every size but report the missing devices only once per case.
                        if (out.size() == start) {
                            b.devices = o.devices;
                            b.waiver = c.key + " requires at least " + std::to_string(c.minRanks) + " devices";
                            append(b);
                        }
                        waived = true;
                        break;
                    }
                    if (listing) {
                        append(b);
                        break;
                    }
                    if (!seen.emplace(
                                 ranks, b.route, b.op, b.mode, b.cqe, b.coop, b.bytes, b.depth, b.channels, b.blocks,
                                 v.bidir, v.reverse)
                             .second)
                        continue;
                    for (auto& p : traffic(b, v))
                        append(std::move(p));
                }
                if (waived || (listing && out.size() > beforeSize))
                    break;
            }
            if (c.explicitSelection && !waived && out.size() == beforeSize && !rejection.empty())
                throw std::invalid_argument(c.key + " (" + std::to_string(bytes) + " B): " + rejection);
        }
        if (out.size() == start && c.explicitSelection)
            throw std::invalid_argument(
                c.key + ": " + (rejection.empty() ? "no variant matches the filters" : rejection));
        if (listing && out.size() > start)
            listing->push_back(c);
    }
    if (out.empty())
        throw std::invalid_argument("No matching plans for requested devices and filters");
    return out;
}
} // namespace
Cases listCases(const Options& input)
{
    auto o = input;
    if (o.devices.empty())
        o.devices = {0, 1, 2};
    Cases list;
    expand(o, &list);
    return list;
}
Plans buildPlans(const Options& o)
{
    auto plans = expand(o, nullptr);
    if (o.index) {
        if (o.index > plans.size())
            throw std::invalid_argument("Plan index exceeds filtered plan count");
        return {std::move(plans[o.index - 1])};
    }
    if (o.command == "run") {
        size_t count = 0;
        for (const auto& p : plans)
            count += p.samples * p.devices.size();
        if (count > 1000000)
            throw std::invalid_argument("Too many samples, narrow the invocation");
    }
    return plans;
}
} // namespace abw
