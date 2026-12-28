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
#include "output.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <sstream>

using namespace abw;
namespace {
void require(bool ok, const char* message)
{
    if (!ok)
        throw std::logic_error(message);
}

Result bidirectional()
{
    Plan p;

    p.key = "d2d_bidir_write_channel_simd";
    p.route = Route::ChannelSimd;
    p.op = "write";
    p.bytes = 1000;
    p.chunk = 500;
    p.window = "pair";
    p.devices = {7, 2};
    p.rounds = 2;
    p.samples = 3;
    p.edges = {{0, 0, 1, 1000}, {1, 1, 0, 1000}};
    Result r{p, "PASS", {}, {}, {}};
    for (uint32_t i = 0; i < 3; ++i) {
        r.samples.push_back(
            {i, 0, 2000, (i + 1) * 100., (i + 1) * 400., {30, 0, 4, "quoted \"value\", row", true, 0, 150}});
        r.samples.push_back({i, 1, 2000, (i + 1) * 200., (i + 1) * 400., {40, 0, 4, "verified", true, 0, 200}});
    }
    summarize(r);
    return r;
}

Result single()
{
    auto r = bidirectional();
    r.plan.edges = {{0, 0, 1, 1000}, {1, 1, 0, 2000, false}};
    r.plan.window = "flow";
    r.samples = {r.samples.at(0), r.samples.at(2), r.samples.at(4)};
    summarize(r);
    return r;
}

void checkTsRates()
{
    auto r = bidirectional();
    r.plan.key = "aicpu_ts";
    r.plan.route = Route::Ts;
    summarize(r);
    require(std::abs(r.metrics.at("sum_of_rates_GBps") - (2000. / 150 + 10)) < 1e-10, "TS kernel rates");
    require(
        r.metrics.at("event_sum_of_rates_GBps") == 15 && r.metrics.at("event_device_7_GBps") == 10 &&
            r.metrics.at("coordinated_GBps") == 5,
        "TS independent clocks");
    r.plan.mode = "batch";
    summarize(r);
    require(
        !r.metrics.count("event_sum_of_rates_GBps") && !r.metrics.count("coordinated_GBps") &&
            r.metrics.count("sum_of_rates_GBps") && r.metrics.count("host_window_us"),
        "no mixed-window rates");
    r = single();
    r.plan.key = "aicpu_ts";
    r.plan.route = Route::Ts;
    r.plan.op = "copy";
    r.samples[0].detail.kernelNs = 50;
    r.samples[1].detail.kernelNs = 100;
    summarize(r);
    require(
        r.metrics.at("event_payload_GBps") == 10 && r.metrics.at("payload_GBps") == 20 &&
            r.metrics.at("read_write_estimate_GBps") == 40 && r.metrics.at("million_ops_per_sec") == 40,
        "SDMA rates and operation counts");
    std::ostringstream json, csv;
    writeJson(json, {r}, false);
    writeCsv(csv, {r});
    require(
        json.str().find(R"("rate_clock":"kernel")") != std::string::npos &&
            csv.str().find(",kernel,false\n") != std::string::npos,
        "TS clock labels");
    r.plan.key = "engine_comparison";
    summarize(r);
    require(r.metrics.at("payload_GBps") == 10 && !r.metrics.count("event_payload_GBps"), "like-for-like events");
    r.plan.key = "aicpu_ts";
    r.samples[0].detail.kernelNs = 0;
    summarize(r);
    require(r.status == "INVALID" && r.metrics.empty(), "never mix clocks on a missing TS sample");
}

void metrics()
{
    require(median({5, 2, 4, 1}) == 3, "even median");
    require(median({10, 3, 1}) == 3, "odd median");
    auto r = bidirectional();
    require(r.metrics.at("device_7_GBps") == 10 && r.metrics.at("device_2_GBps") == 5, "direction rates");
    require(r.metrics.at("sum_of_rates_GBps") == 15, "sum");
    require(r.metrics.at("coordinated_GBps") == 5, "common wall clock");
    require(r.metrics.at("host_window_us") == .8, "clock unit");
    require(r.metrics.at("submit_ns_per_op") == 35, "submission cost");
    require(r.metrics.at("kernel_interval_us") == .175, "inner interval");
    r = single();
    require(r.metrics.at("payload_GBps") == 10, "exclude background and channel multipliers");
    require(r.metrics.at("event_us_per_round") == .1 && r.metrics.at("million_ops_per_sec") == 20, "operation rate");
    auto avg = r;
    avg.plan.useMean = true;
    avg.plan.skipVerification = true;
    avg.plan.verbose = true;
    summarize(avg);
    require(std::abs(avg.metrics.at("payload_GBps") - (30 + 20. / 3) / 3) < 1e-10, "mean of sample rates");
    std::ostringstream verbose;
    printResult(verbose, avg);
    require(
        verbose.str().find("sample=2") != std::string::npos &&
            verbose.str().find("DATA_VERIFICATION_SKIPPED") != std::string::npos,
        "explicit unverified samples");
    r.plan.op = "copy";
    summarize(r);
    require(r.metrics.at("read_write_estimate_GBps") == 20, "local copy traffic estimate");
    r.plan.op = "latency";
    r.plan.window = "chain";
    for (auto& s : r.samples)
        s.bytes = r.plan.rounds * sizeof(uint64_t);
    summarize(r);
    require(!r.metrics.count("payload_GBps") && r.metrics.at("dependent_read_ns") == 100, "hop latency");
    r.plan.window = "ack";
    r.plan.op = "ack";
    for (auto& s : r.samples) {
        s.detail.latencyNs = 72;
        s.bytes = 2000;
    }
    summarize(r);
    require(r.metrics.at("round_trip_ns") == 72 && !r.metrics.count("round_trip_p95_ns"), "no fabricated percentile");
    auto invalidAck = r;
    invalidAck.samples[0].detail.latencyNs = 0;
    summarize(invalidAck);
    require(invalidAck.status == "INVALID" && invalidAck.metrics.empty(), "ACK cannot use a host fallback");
    r.plan.rounds = 1;
    r.plan.samples = 1000;
    r.samples.clear();
    for (unsigned i = 0; i < 1000; ++i)
        r.samples.push_back({i, 0, 1000, 2000, 3000, {0, i + 1., 1, "", true}});
    summarize(r);
    require(r.metrics.at("round_trip_p95_ns") == 950, "nearest-rank p95");
    r = single();
    r.plan.devices = {7};
    r.plan.op = "event";
    r.plan.window = "control";
    r.plan.bytes = 0;
    r.plan.edges = {{0, 0, 0, 0}};
    for (auto& s : r.samples) {
        s.bytes = 0;
        s.detail = {};
    }
    summarize(r);
    auto barrier = r;
    barrier.plan.op = "barrier";
    barrier.plan.devices = {7, 2, 5};
    for (auto& s : barrier.samples)
        s.elapsedNs = 0;
    summarize(barrier);
    require(
        barrier.status == "PASS" && barrier.metrics.at("barrier_us_per_round") == .4 &&
            !barrier.metrics.count("empty_event_us"),
        "host coordination baseline");
    require(r.metrics.at("empty_event_us") == .2 && !r.metrics.count("payload_GBps"), "empty control");
}

void matrices()
{
    using namespace std;
    Options o;
    o.command = "plan";

    o.devices = {6, 2, 5};
    o.tests = {"all"};
    const auto plans = buildPlans(o);
    vector<Result> results;
    for (const auto& p : plans) {
        Result r{p, "PASS", {}, {}, {}};
        // Use distinct values for the two clocks. Nothing is executed or persisted.
        if (p.window == "coordinated" || p.window == "pair") {
            r.metrics["coordinated_GBps"] = 101;
            r.metrics["sum_of_rates_GBps"] = 202;
        } else if (p.window == "chain") {
            r.metrics["dependent_read_ns"] = 404;
        } else {
            r.metrics[p.window == "device" ? "device_total_GBps" : "payload_GBps"] = p.index;
        }
        results.emplace_back(std::move(r));
    }
    ostringstream all;
    printMatrices(all, results, o.devices);
    const auto text = all.str();
    require(text.find("dependent_read_ns") != string::npos && text.find("404") != string::npos, "latency matrix");
    require(text.find("center") != string::npos && text.find("multiple") == string::npos, "fan and host axes");
    require(text.find("101") != string::npos && text.find("202") != string::npos, "two pair metrics");
    require(text.find("pm_comparison") == string::npos, "never merge comparison variants into matrix cells");
    o.tests = {"d2d_read_channel_simd"};
    o.devices = {6, 2};
    auto pair = buildPlans(o);
    results = {{pair[0], "PASS", {}, {}, {{"payload_GBps", 45}}}, {pair[1], "FAILED", "transfer", {}, {}}};
    ostringstream out;
    printMatrices(out, results, o.devices);
    istringstream table(out.str());
    string line, first, second, third;
    getline(table, line);
    getline(table, line);
    require(line.find("payload_GBps") != string::npos, "read matrix title");
    getline(table, line);
    table >> first >> second >> third;
    require(first == "src\\dst" && second == "D6" && third == "D2", "keep device order");
    table >> first >> second >> third;
    require(first == "D6" && second == "N/A" && third == "FAILED", "never mirror a failed pair");
    table >> first >> second >> third;
    require(first == "D2" && second == "45.00" && third == "N/A", "rank 0 reads from rank 1");

    ostringstream summary;
    printMatrices(summary, results, o.devices);
    require(summary.str().find("SUM " + pair[0].key + " 45.00") != string::npos, "sum of measured cells");
    results.front().status = "WAIVED";
    results.front().metrics.clear();
    ostringstream failures;
    printMatrices(failures, results, o.devices);
    require(
        failures.str().find("WAIVED") != string::npos && failures.str().find("N/A") != string::npos &&
            failures.str().find("SUM ") == string::npos,
        "no synthetic zero sum for missing measurements");
    results.front().plan.edges.clear();
    ostringstream empty;
    printMatrices(empty, {results.front()}, {6});
    require(empty.str().empty(), "no matrix for missing devices");

    o.tests = {"h2d_runtime"};
    o.devices = {6};
    o.useMean = o.skipVerification = true;
    Result host{buildPlans(o).at(0), "PASS", {}, {}, {{"payload_GBps", 3.14}}};
    ostringstream compact;
    printResult(compact, host);
    require(compact.str().empty(), "default output defers successful plans to the matrix");
    printMatrices(compact, {host}, o.devices);
    require(
        compact.str().find("mean") != string::npos && compact.str().find("DATA_VERIFICATION_SKIPPED") != string::npos &&
            compact.str().find("SUM " + host.plan.key + " 3.14") != string::npos,
        "single device matrix");
}

void negative()
{
    for (int i = 0; i < 10; ++i) {
        auto r = bidirectional();
        switch (i) {
            case 0:
                r.samples.pop_back();
                break;
            case 1:
                r.samples.back().index = 1;
                break;
            case 2:
                r.samples.back().bytes++;
                break;
            case 3:
                r.samples.back().coordinatedNs++;
                break;
            case 4:
                r.samples.back().elapsedNs = 0;
                break;
            case 5:
                r.samples.back().elapsedNs = std::numeric_limits<double>::quiet_NaN();
                break;
            case 6:
                r.samples.back().coordinatedNs = -1;
                break;
            case 7:
                r.samples.back().detail.verified = false;
                break;
            case 8:
                r.status = "FAILED";
                break;
            case 9:
                r.samples.back().detail.submitNs = std::numeric_limits<double>::infinity();
                break;
        }
        summarize(r);
        require(r.metrics.empty() && r.status != "PASS", "invalid samples cannot publish values");
    }
}
} // namespace

int main(int argc, char** argv)
{
    try {
        if (argc == 2) {
            // Test fixture for serialization only. Never linked into the benchmark.
            auto r = bidirectional();
            auto s = single();
            if (std::string(argv[1]) == "mean") {
                r.plan.useMean = true;
                r.plan.skipVerification = true;
                summarize(r);
            }
            s.plan.key = "test </script> \n\"";
            s.status = "FAILED";
            s.message = "unverified, discarded";
            s.metrics.clear();
            s.samples.clear();
            if (std::string(argv[1]) == "csv")
                writeCsv(std::cout, {r, s});
            else
                writeJson(std::cout, {r, s}, false);
            return 0;
        }
        checkTsRates();
        metrics();
        matrices();
        negative();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
