/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "result.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace abw {
double median(std::vector<double> a)
{
    if (a.empty())
        throw std::invalid_argument("Empty sample set");
    std::sort(a.begin(), a.end());
    size_t mid = a.size() / 2;
    return a.size() % 2 ? a[mid] : (a[mid - 1] + a[mid]) / 2;
}

void summarize(Result& r)
{
    r.metrics.clear();
    const Plan& p = r.plan;
    if (r.status != "PASS")
        return;
    auto invalid = [&](std::string why) {
        r.metrics.clear();
        r.status = "INVALID";
        r.message = std::move(why);
    };
    if (!p.rounds)
        return invalid("Zero iterations");
    std::map<int, std::vector<double>> rates, eventRates;
    std::vector<double> joint(p.samples), wall(p.samples), timings, submit, control, inner, enqueue, roundTimes,
        operationRates;
    std::map<int, std::vector<bool>> seen;
    uint64_t bytes = 0;
    for (size_t i = 0; i < p.devices.size(); ++i) {
        bytes += p.volume(i) * p.rounds;
        if (p.volume(i) > 0 || p.op == "event" || (p.op == "barrier" && !i))
            seen[i].resize(p.samples);
    }
    for (const auto& s : r.samples) {
        if (!s.detail.verified) {
            r.status = "UNVERIFIED";
            r.message = "Completion or data validation not established";
            return;
        }
        if (!seen.count(s.rank) || s.index >= p.samples || seen.at(s.rank)[s.index] ||
            s.bytes != p.volume(s.rank) * p.rounds)
            return invalid("Missing, duplicate or inconsistent sample");
        seen.at(s.rank)[s.index] = true;
        if (!std::isfinite(s.elapsedNs) || s.elapsedNs < 0 ||
            (s.elapsedNs == 0 && p.op != "event" && p.op != "barrier"))
            return invalid("Device clock resolution insufficient; increase --loopCount");
        if (!(s.coordinatedNs > 0 && std::isfinite(s.coordinatedNs)))
            return invalid("Invalid coordinator clock");
        if (wall[s.index] && wall[s.index] != s.coordinatedNs)
            return invalid("Inconsistent coordinator window");
        wall[s.index] = s.coordinatedNs;
        if (p.op == "barrier")
            continue;
        if (!std::isfinite(s.detail.enqueueNs) || s.detail.enqueueNs < 0)
            return invalid("Invalid dispatch clock");
        if (s.detail.enqueueNs > 0)
            enqueue.push_back(s.detail.enqueueNs);
        if (!std::isfinite(s.detail.submitNs) || s.detail.submitNs < 0 || !std::isfinite(s.detail.kernelNs) ||
            s.detail.kernelNs < 0)
            return invalid("Invalid inner clock");
        if (useKernelClock(p) && s.detail.kernelNs <= 0)
            return invalid("Missing AICPU_TS kernel interval");
        const double rateNs = useKernelClock(p) ? s.detail.kernelNs : s.elapsedNs;
        if (s.detail.submitNs > 0)
            submit.push_back(s.detail.submitNs);
        if (s.detail.kernelNs > 0)
            inner.push_back(s.detail.kernelNs);
        if (p.op != "event" && p.window != "ack" && p.window != "chain") {
            if (!p.warmupInKernel())
                roundTimes.push_back(s.elapsedNs / p.rounds / 1000);
            if (s.detail.operations)
                operationRates.push_back(s.detail.operations * 1e3 / rateNs);
        }
        if (p.op == "event") {
            control.push_back(s.elapsedNs);
        } else if (p.window == "chain" || p.window == "ack") {
            if (!std::isfinite(s.detail.latencyNs) || s.detail.latencyNs < 0 ||
                (p.window == "ack" && !s.detail.latencyNs))
                return invalid("Invalid device latency");
            timings.push_back(s.detail.latencyNs > 0 ? s.detail.latencyNs : s.elapsedNs / p.rounds);
        } else {
            rates[s.rank].push_back(s.bytes / rateNs);
            // Event and host windows include the warmup when it shares the launch.
            // Keep raw durations, but never divide measured-only bytes by a mixed window.
            if (useKernelClock(p) && !p.warmupInKernel())
                eventRates[s.rank].push_back(s.bytes / s.elapsedNs);
            joint[s.index] += s.bytes / s.coordinatedNs;
        }
    }
    for (const auto& rank : seen)
        if (std::find(rank.second.begin(), rank.second.end(), false) != rank.second.end())
            return invalid("Incomplete sample set");
    if (!p.samples || seen.empty())
        return invalid("No target flow");
    const auto aggregate = [&](const std::vector<double>& values) {
        return p.useMean ? std::accumulate(values.begin(), values.end(), 0.0) / values.size() : median(values);
    };
    r.metrics["host_window_us"] = aggregate(wall) / 1e3;
    if (p.op == "barrier") {
        r.metrics["barrier_us_per_round"] = r.metrics.at("host_window_us") / p.rounds;
        return;
    }
    if (!enqueue.empty())
        r.metrics["host_enqueue_us"] = aggregate(enqueue) / 1e3;
    if (!submit.empty())
        r.metrics["submit_ns_per_op"] = aggregate(submit);
    if (!inner.empty())
        r.metrics["kernel_interval_us"] = aggregate(inner) / 1e3;
    if (rates.size() == 1 && !roundTimes.empty())
        r.metrics["event_us_per_round"] = aggregate(roundTimes);
    if (rates.size() == 1 && !operationRates.empty() && p.route != Route::Runtime)
        r.metrics["million_ops_per_sec"] = aggregate(operationRates);
    if (!control.empty()) {
        r.metrics["empty_event_us"] = aggregate(control) / 1e3;
        return;
    }
    if (!timings.empty()) {
        r.metrics[p.window == "ack" ? "round_trip_ns" : "dependent_read_ns"] = aggregate(timings);
        if (p.window == "ack" && p.rounds == 1 && timings.size() >= 1000) {
            std::sort(timings.begin(), timings.end());
            r.metrics["round_trip_p95_ns"] = timings[static_cast<size_t>(std::ceil(0.95 * timings.size())) - 1];
        }
        return;
    }
    double sum = 0;
    for (auto& [rank, values] : rates) {
        double v = aggregate(values);
        if (rates.size() > 1)
            r.metrics["device_" + std::to_string(p.devices.at(rank)) + "_GBps"] = v;
        sum += v;
    }
    if (!eventRates.empty()) {
        double eventSum = 0;
        for (const auto& [rank, values] : eventRates) {
            const double rate = aggregate(values);
            if (eventRates.size() > 1)
                r.metrics["event_device_" + std::to_string(p.devices.at(rank)) + "_GBps"] = rate;
            eventSum += rate;
        }
        r.metrics[eventRates.size() > 1 ? "event_sum_of_rates_GBps" : "event_payload_GBps"] = eventSum;
    }
    if (p.window == "coordinated" || p.window == "pair") {
        r.metrics["sum_of_rates_GBps"] = sum;
        if (!p.warmupInKernel())
            r.metrics["coordinated_GBps"] = aggregate(joint);
    } else {
        r.metrics[p.window == "device" ? "device_total_GBps" : "payload_GBps"] = sum;
        if (p.op == "copy")
            r.metrics["read_write_estimate_GBps"] = 2 * sum;
    }
    if (p.window == "device")
        r.metrics["coordinated_GBps"] = aggregate(joint);
    if (bytes == 0)
        return invalid("Zero payload");
    for (const auto& entry : r.metrics)
        if (!std::isfinite(entry.second))
            return invalid("Non-finite metric");
}
} // namespace abw
