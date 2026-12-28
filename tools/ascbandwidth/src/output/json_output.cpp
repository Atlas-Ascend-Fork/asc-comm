/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "output.h"
#include "ascbandwidth_version.h"
#include <cmath>
#include <iomanip>
#include <sstream>
#include <ctime>

namespace abw {
std::string quote(const std::string& text)
{
    std::ostringstream s;
    s << '"';
    for (unsigned char ch : text) {
        if (ch == '\\' || ch == '"')
            s << '\\' << ch;
        else if (ch < 0x20)
            s << "\\u" << std::setw(4) << std::setfill('0') << std::hex << unsigned(ch);
        else
            s << ch;
    }
    return s.str() + '"';
}

static void writePlan(std::ostream& out, const Plan& p)
{
    auto option = [](const std::string& v) { return v.empty() ? std::string("null") : quote(v); };
    out << "{\"key\":" << quote(p.key) << ",\"engine\":" << quote(name(p.path().engine))
        << ",\"programming_model\":" << option(name(p.path().model)) << ",\"api\":" << option(name(p.path().api))
        << ",\"transport\":" << option(p.transport()) << ",\"cooperation\":" << option(p.coop)
        << ",\"profile_submit\":" << (p.profileSubmit ? "true" : "false") << ",\"protocol\":" << option(p.protocol())
        << ",\"completion\":" << quote(p.completion()) << ",\"cqe\":" << quote(p.cqe) << ",\"op\":" << quote(p.op)
        << ",\"window\":" << quote(p.window) << ",\"mode\":" << quote(p.mode) << ",\"bytes\":" << p.bytes
        << ",\"chunk\":" << p.chunk << ",\"blocks\":" << p.blocks << ",\"tile\":" << p.tile << ",\"depth\":" << p.depth
        << ",\"channels\":" << p.channels << ",\"rounds\":" << p.rounds << ",\"warmup\":" << p.warmup
        << ",\"samples\":" << p.samples << ",\"timeout\":" << p.timeout << ",\"rate_clock\":" << option(rateClock(p))
        << ",\"warmup_in_kernel\":" << (p.warmupInKernel() ? "true" : "false")
        << ",\"aggregation\":" << quote(p.useMean ? "mean" : "median")
        << ",\"skip_verification\":" << (p.skipVerification ? "true" : "false")
        << ",\"disable_affinity\":" << (p.disableAffinity ? "true" : "false") << ",\"devices\":[";
    for (size_t i = 0; i < p.devices.size(); ++i)
        out << (i ? "," : "") << p.devices[i];
    out << "],\"soc_names\":[";
    for (size_t i = 0; i < p.socNames.size(); ++i)
        out << (i ? "," : "") << quote(p.socNames[i]);
    out << "],\"edges\":[";
    for (size_t i = 0; i < p.edges.size(); ++i) {
        auto& e = p.edges[i];
        out << (i ? "," : "") << "{\"initiator\":" << e.initiator << ",\"src\":" << e.src << ",\"dst\":" << e.dst
            << ",\"bytes\":" << e.bytes << ",\"target\":" << (e.target ? "true" : "false") << "}";
    }
    out << "]}";
}

static std::string number(double x)
{
    if (!std::isfinite(x))
        return "null";
    std::ostringstream out;
    out << std::setprecision(17) << x;
    return out.str();
}

void writeJson(std::ostream& out, const std::vector<Result>& results, bool planOnly)
{
    std::time_t now = std::time(nullptr);
    std::tm utc{};
    char date[32] = {};
    if (gmtime_r(&now, &utc))
        std::strftime(date, sizeof(date), "%Y-%m-%dT%H:%M:%SZ", &utc);
    out << "{\"created_utc\":" << quote(date) << ",\"schema\":\"ascbandwidth.run/1\",\"version\":" << quote(ABW_VERSION)
        << ",\"source\":" << quote(planOnly ? "plan" : "live") << ",\"environment\":" << quote(environment())
        << ",\"compiled\":" << quote(features()) << ",\"results\":[\n";
    size_t index = 0;
    for (const auto& r : results) {
        if (index)
            out << ",\n";
        out << "{\"plan_id\":" << (r.plan.index ? r.plan.index : index + 1) << ",\"plan\":";
        ++index;
        writePlan(out, r.plan);
        out << ",\"status\":" << quote(r.status) << ",\"message\":" << quote(r.message)
            << ",\"warning\":" << quote(resultWarning(r.plan)) << ",\"metrics\":{";
        bool first = true;
        for (const auto& kv : r.metrics) {
            if (!first)
                out << ",";
            first = false;
            out << quote(kv.first) << ":" << number(kv.second);
        }
        out << "},\"samples\":[";
        for (size_t i = 0; i < r.samples.size(); ++i) {
            auto& row = r.samples[i];
            auto& d = row.detail;
            out << (i ? "," : "") << "{\"index\":" << row.index << ",\"rank\":" << row.rank
                << ",\"bytes\":" << row.bytes
                << ",\"elapsed_ns\":" << (r.plan.op == "barrier" ? "null" : number(row.elapsedNs))
                << ",\"coordinated_ns\":" << number(row.coordinatedNs)
                << ",\"submit_ticks\":" << (d.submitTicks ? std::to_string(d.submitTicks) : "null")
                << ",\"submit_ns\":" << (d.submitNs > 0 ? number(d.submitNs) : "null")
                << ",\"latency_ns\":" << (d.latencyNs > 0 ? number(d.latencyNs) : "null")
                << ",\"host_enqueue_ns\":" << (d.enqueueNs > 0 ? number(d.enqueueNs) : "null")
                << ",\"kernel_ns\":" << (d.kernelNs > 0 ? number(d.kernelNs) : "null")
                << ",\"operations\":" << d.operations << ",\"verified\":" << (d.verified ? "true" : "false")
                << ",\"note\":" << quote(d.note) << "}";
        }
        out << "]}";
    }
    out << "\n]}\n";
}
} // namespace abw
