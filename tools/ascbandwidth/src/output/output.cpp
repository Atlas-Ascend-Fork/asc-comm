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
#include <algorithm>
#include <set>
#include <sstream>
#include <iomanip>

namespace abw {
std::string edgeLabel(const Plan& p, const Edge& e)
{
    auto name = [&](int i) { return i == Host ? std::string("host") : "d" + std::to_string(p.devices.at(i)); };
    return name(e.src) + "->" + name(e.dst) + "@" + name(e.initiator) + (e.target ? "" : "(bg)");
}

std::string describe(const Plan& p)
{
    std::ostringstream s;
    s << p.key << " / " << p.path().name << " " << p.op << " / " << p.window << " / " << p.bytes << " B";
    s << " / " << p.mode << " x" << p.depth << " / ch=" << p.channels << " blocks=" << p.blocks << " / " << p.protocol()
      << " ";
    if (!p.coop.empty())
        s << " coop=" << p.coop;
    if (p.cqe != "auto")
        s << " CQE=" << p.cqe;
    for (const auto& e : p.edges)
        s << " " << edgeLabel(p, e);
    return s.str();
}

void printCases(std::ostream& out, const Cases& tests, bool json)
{
    if (json)
        out << "[";
    std::string previous;
    for (size_t i = 0; i < tests.size(); ++i) {
        const auto& t = tests[i];
        if (json) {
            if (i)
                out << ",";
            out << "{\"key\":" << quote(t.key) << ",\"min_devices\":" << t.minRanks << ",\"group\":" << quote(t.group)
                << ",\"description\":" << quote(t.description) << "}";
        } else {
            if (previous != t.group)
                out << "\n[" << t.group << "]\n";
            previous = t.group;
            out << t.key << ":\n\t" << t.description << " (min devices: " << t.minRanks << ")\n";
        }
    }
    if (json)
        out << "]\n";
}
std::string resultWarning(const Plan& p)
{
    std::string warning = p.route == Route::Ts ? "AICPU_TS_PRIVATE_ABI" : "";
    if (p.skipVerification)
        warning += warning.empty() ? "DATA_VERIFICATION_SKIPPED" : " DATA_VERIFICATION_SKIPPED";
    return warning;
}

void printResult(std::ostream& out, const Result& r)
{
    const auto& p = r.plan;
    if (!p.verbose && r.status == "PASS" && p.matrix)
        return; // The matrix contains the primary measurement for each matrix cell.
    if (r.status == "WAIVED" && p.edges.empty()) {
        out << "[WAIVED] " << (r.message.empty() ? p.waiver : r.message) << "\n";
        return;
    }
    out << "[" << r.status << "] #" << r.plan.index << " " << describe(r.plan) << "\n";

    out << "  " << (p.useMean ? "mean" : "median") << (p.skipVerification ? " DATA_VERIFICATION_SKIPPED" : "") << "\n";
    if (p.warmupInKernel())
        out << "  warmup_in_kernel = true (event and host windows include warmup)\n";
    if (*rateClock(p))
        out << "  rate_clock = " << rateClock(p) << "\n";
    if (p.verbose) {
        for (const auto& s : r.samples)
            out << "  sample=" << s.index << " device=" << p.devices.at(s.rank) << " bytes=" << s.bytes
                << " elapsed_ns=" << s.elapsedNs << " kernel_ns=" << s.detail.kernelNs
                << " coordinated_ns=" << s.coordinatedNs << "\n";
    }
    if (!r.message.empty())
        out << "  " << r.message << "\n";
    for (const auto& [key, val] : r.metrics)
        out << "  " << key << " = " << std::setprecision(8) << val << "\n";
    if (!r.samples.empty() && !r.samples[0].detail.note.empty())
        out << "  " << r.samples[0].detail.note << "\n";
}

namespace {
// Plans for one test and size are contiguous. Use physical data direction
// for reads as well as writes, without inferring an unmeasured reverse result.
void matrix(
    std::ostream& out, const std::vector<Result>& results, size_t first, size_t last, const std::vector<int>& devices,
    const std::string& metric)
{
    const auto& base = results[first].plan;
    const bool symmetric = base.window == "pair";
    const bool fan = base.window == "coordinated" || base.window == "device";
    const bool grid = symmetric || base.window == "chain" ||
                      (!fan && base.devices.size() == 2 && base.op != "h2d" && base.op != "d2h");
    using Cell = std::pair<int, int>;
    std::map<Cell, std::string> values;
    bool measured = false;
    double sum = 0;
    const bool latency = metric == "dependent_read_ns";
    for (size_t i = first; i < last; ++i) {
        const auto& r = results[i];
        const auto& p = r.plan;
        auto e = std::find_if(p.edges.begin(), p.edges.end(), [](const Edge& edge) { return edge.target; });
        if (e == p.edges.end())
            continue;
        const int target = p.window == "coordinated" ? (e->initiator == e->src ? e->dst : e->src) : e->initiator;
        Cell key = symmetric ? Cell{p.devices.at(0), p.devices.at(1)} :
                   grid      ? Cell{p.devices.at(e->src), p.devices.at(e->dst)} :
                               Cell{Host, p.devices.at(target)};
        auto& value = values[key];
        if (!value.empty()) {
            value = "multiple";
        } else if (r.status != "PASS") {
            value = r.status;
        } else {
            std::ostringstream cell;

            cell << std::fixed << std::setprecision(2);
            cell << r.metrics.at(metric);
            sum += r.metrics.at(metric);
            value = cell.str();
            measured = true;
        }
    }
    if (values.empty())
        return;
    std::ostringstream table;
    table << "\n"
          << base.key << " / " << base.path().name << " / " << base.mode << " " << base.coop << " / " << base.bytes
          << " B / " << metric << (symmetric ? " (unordered pairs)" : "")
          << (latency                      ? "" :
              metric == "coordinated_GBps" ? " [host]" :
                                             " [event]")
          << '\n';

    table << (latency ? "Latency (ns)" : "Bandwidth (GB/s)") << " (" << (base.useMean ? "mean" : "median") << ")"
          << (base.skipVerification ? " DATA_VERIFICATION_SKIPPED" : "") << '\n';
    constexpr int width = 13;
    table << std::setw(width) << (symmetric ? "pair" : grid ? "src\\dst" : fan ? "center" : "device");
    for (int d : devices)
        table << std::setw(width) << ("D" + std::to_string(d));
    table << '\n';
    auto row = [&](int src) {
        table << std::setw(width) << (src == Host ? "GB/s" : "D" + std::to_string(src));
        for (int dst : devices) {
            auto it = values.find({src, dst});
            table << std::setw(width) << (it == values.end() ? "N/A" : it->second);
        }
        table << '\n';
    };
    if (grid) {
        for (int d : devices)
            row(d);
    } else {
        row(Host);
    }
    if (measured && !latency) {
        table << "\nSUM " << base.key;
        if (metric == "sum_of_rates_GBps")
            table << "_sum_of_rates";
        table << " " << std::fixed << std::setprecision(2) << sum << "\n";
    }
    out << table.str();
}
} // namespace

void printMatrices(std::ostream& out, const std::vector<Result>& results, const std::vector<int>& devices, size_t begin)
{
    if (devices.empty())
        return;
    for (size_t first = begin, last = begin; first < results.size(); first = last) {
        const auto& p = results[first].plan;
        last = first + 1;
        while (last < results.size() && results[last].plan.key == p.key && results[last].plan.bytes == p.bytes &&
               results[last].plan.mode == p.mode && results[last].plan.coop == p.coop)
            ++last;
        // A single matrix cell cannot represent multiple configurations for the same device pair.
        if (!p.matrix)
            continue;
        const auto metric = p.window == "chain"                             ? "dependent_read_ns" :
                            p.window == "device"                            ? "device_total_GBps" :
                            p.window == "pair" || p.window == "coordinated" ? "coordinated_GBps" :
                                                                              "payload_GBps";
        matrix(out, results, first, last, devices, metric);
        if (p.window == "pair" || p.window == "coordinated")
            matrix(out, results, first, last, devices, "sum_of_rates_GBps");
    }
}
} // namespace abw
