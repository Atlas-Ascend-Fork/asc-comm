/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "ascbandwidth_version.h"
#include "output.h"
#include "execution/runner.h"
#ifdef ABW_ENABLE_CANN
#include "cann_version_check.h"
#endif
#include <fstream>
#include <iostream>
#include <map>
#include <utility>

namespace {
using namespace abw;
template <typename Fn>
void outputTo(const std::string& path, Fn writer)
{
    if (path == "-" || path.empty()) {
        writer(std::cout);
        return;
    }
    std::ofstream file;
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.open(path);
    writer(file);
    file.close();
}

int command(int argc, char* argv[])
{
    auto o = parseOptions(argc, argv);
    if (o.command == "help") {
        std::cout << help();
        return 0;
    }
    if (o.command == "version") {
        std::cout << "ascbandwidth " << ABW_VERSION << '\n';
        return 0;
    }
    if (o.command == "doctor") {
        std::cout << "ascbandwidth " << ABW_VERSION << "\n"
                  << environment() << "\nCompiled: " << features() << "\nNo device context was opened.\n";
#ifdef ABW_ENABLE_CANN
        printCannLibraries(std::cout);
#else
        std::cout << "\nDoctor result: [SKIPPED] Offline build (Host libraries, ABI, NPU and links not tested)\n";
#endif
        return 0;
    }
    if (o.command == "list") {
        auto cases = listCases(o);
        outputTo(o.json, [&](auto& out) { printCases(out, cases, !o.json.empty()); });
        return 0;
    }
    if (o.command == "run" && o.devices.empty()) {
        listCases(o);
        o.devices = visibleDevices(o.timeout);
        if (o.devices.empty()) {
            std::cerr << "No visible NPU or CANN backend. Try --doctor or --plan --devices 0,1.\n";
            return 3;
        }
    }
    auto plans = buildPlans(o);
    const bool plan = o.command == "plan";
    const bool banner = !plan && o.json != "-";
    if (banner)
        std::cout << "ascbandwidth " << ABW_VERSION << '\n' << environment() << '\n';
    if (!plan && o.skipVerification)
        std::cerr << "WARNING: payload verification disabled. Completion checks remain enabled.\n";
    int exitCode = 0;
    std::vector<Result> results;
    size_t first = 0;
    bool warnedTs = false;
    // Fail-fast must preserve plan order and avoid opening devices for later plans.
    Runner runner(plans, !plan, o.keepGoing, o.keepGoing);
    std::map<size_t, Result> pending;
    for (size_t position = 0; position < plans.size(); ++position) {
        const auto offset = runner.offset(position);
        const auto& p = plans[offset];
        if (banner && results.size() > first &&
            (results.back().plan.key != p.key || results.back().plan.bytes != p.bytes)) {
            printMatrices(std::cout, results, o.devices, first);
            std::cout.flush();
            first = results.size();
        }
        if (!plan && p.route == Route::Ts && !warnedTs) {
            std::cerr << "WARNING [AICPU_TS_PRIVATE_ABI] Validate CANN + driver compatibility. "
                         "Local queue progress alone cannot prove remote completion.\n";
            warnedTs = true;
        }
        if (banner && pending.empty() && (results.empty() || results.back().plan.key != p.key))
            std::cout << "\nRunning " << p.key << ":\n" << std::flush;
        auto r = plan ? Result{p, p.waiver.empty() ? "PLAN" : "WAIVED", p.waiver, {}, {}} : runner.execute(position);
        if (r.status == "UNSUPPORTED")
            r.status = "WAIVED";
        if (!plan && r.status != "PASS" && r.status != "WAIVED")
            exitCode = 1;
        // Groups never cross a testcase or size. Fail-fast also preserves
        // execution order, so a stopped run always emits an original prefix.
        pending.emplace(offset, std::move(r));
        while (!pending.empty() && pending.begin()->first == results.size()) {
            auto& next = pending.begin()->second;
            if (o.json != "-")
                printResult(std::cout, next);
            results.push_back(std::move(next));
            pending.erase(pending.begin());
        }
        if (exitCode == 1 && !o.keepGoing)
            break;
    }
    if (!plan && o.json != "-")
        printMatrices(std::cout, results, o.devices, first);
    if (!o.csv.empty())
        outputTo(o.csv, [&](auto& out) { writeCsv(out, results); });
    if (!o.json.empty())
        outputTo(o.json, [&](auto& out) { writeJson(out, results, plan); });
    return exitCode;
}
} // namespace

int main(int argc, char* argv[])
{
    try {
        return command(argc, argv);
    } catch (const std::invalid_argument& e) {
        std::cerr << "Usage error: " << e.what() << ". Try --help.\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "ascbandwidth: " << e.what() << '\n';
        return 1;
    }
}
