/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "test_settings.h"
#include "testcase.h"
#include <algorithm>
#include <charconv>
#include <limits>
#include <set>
#include <filesystem>
#include <unistd.h>
#ifdef _PC_CASE_SENSITIVE
#include <strings.h>
#endif

namespace abw {
std::string help()
{
    return R"HELP(ascbandwidth - Ascend communication diagnostics
  ascbandwidth [options]                            Run all applicable tests by default
  ascbandwidth -l [-j]                              List tests offline
  ascbandwidth -t d2d_read_channel_simd -b 4 -i 3 --devices 0,1
  ascbandwidth -p h2d --devices 0 --plan

  -h, --help                Show help
      --version             Print version
  -l, --list                List available tests
  -t, --testcase TEST...    Names, groups or all (space or comma separated)
                            Groups: host, local, p2p, multi, queue, latency, comparison
  -p, --testcasePrefixes PREFIX...   Match test names by prefix (exclusive with -t)
  -b, --bufferSize MiB      Per flow (1 MiB for bandwidth tests to fit shared HCCL windows)
  -i, --testSamples N       Samples per measurement (3)
      --loopCount N         Rounds per sample (case and size dependent)
  -s, --skipVerification    Skip data verification
  -d, --disableAffinity     Disable CPU affinity
  -m, --useMean             Use mean instead of median
  -v, --verbose             Print details
  -F, --format text|json    Output format (text)
  -j, --json                Print JSON

Ascend extensions:
      --devices 3,4         Logical device IDs in rank order (default: visible devices)
      --plan                Offline planning, requires --devices
      --doctor              Show environment information
      --protocol            ub_mem | ub_ctp
      --size                Bytes per target flow, e.g. 4KiB,1MiB,64MiB
      --keep-going  Continue after errors (default)
      --fail-fast           Stop on first error
      --warmup    Warmup rounds (case dependent, zero disables)
      --engine    runtime | aicore | aicpu_ts | ccu
      --prog-mode Programming model: simd | simt
      --api       direct | channel | wq
      --transport load_store | mte | sdma | udma
      --coop      thread | warp | group
      --op        read | write | copy | h2d | d2h | latency | ack | event | barrier
      --mode      immediate | deferred | batch
      --cqe       Select every, tail or auto CQE policy (e.g. completion_density)
      --chunk     Maximum bytes per request (default 128MiB)
      --blocks    AIV direct block count
      --tile      MTE tile size (bytes)
      --depth     NBI/WQ (1..1024) or TS batch (1..1000) requests per drain
      --plan-index N   Select one 1-based plan from the filtered invocation
      --channels  NBI channels per peer
      --timeout   Watchdog seconds per plan (90)
      --json-file FILE    Write JSON including raw samples
      --csv FILE          Write long-form sample CSV

)HELP";
}

static uint64_t number(const std::string& s, uint64_t low, uint64_t high, bool bytes = false)
{
    uint64_t value = 0;
    auto end = s.data() + s.size();
    auto parsed = std::from_chars(s.data(), end, value);
    std::string unit(parsed.ptr, static_cast<size_t>(end - parsed.ptr));
    uint64_t scale = 1;
    if (bytes && unit == "KiB")
        scale = 1024;
    else if (bytes && unit == "MiB")
        scale = 1u << 20;
    else if (bytes && unit == "GiB")
        scale = 1u << 30;
    else if (!unit.empty() && !(bytes && unit == "B"))
        throw std::invalid_argument("Unexpected unit in " + s);
    if (parsed.ec != std::errc{} || value > high / scale || value * scale < low)
        throw std::invalid_argument("Invalid or out of range: " + s);
    return value * scale;
}

static std::vector<std::string> split(const std::string& input)
{
    std::vector<std::string> fields;
    size_t start = 0;
    for (;;) {
        auto end = input.find(',', start);
        auto part = input.substr(start, end - start);
        if (part.empty())
            throw std::invalid_argument("Empty list item: " + input);
        fields.push_back(part);
        if (end == std::string::npos)
            return fields;
        start = end + 1;
    }
}

static bool sameOutputPath(const std::filesystem::path& a, const std::filesystem::path& b)
{
    namespace fs = std::filesystem;
    if (a == b)
        return true;
    if (fs::exists(a) && fs::exists(b))
        return fs::equivalent(a, b);
#ifdef _PC_CASE_SENSITIVE
    // Before creation, equivalent() cannot detect case aliases. Query the target volume where supported.
    return fs::equivalent(a.parent_path(), b.parent_path()) &&
           pathconf(a.parent_path().c_str(), _PC_CASE_SENSITIVE) == 0 &&
           strcasecmp(a.filename().c_str(), b.filename().c_str()) == 0;
#else
    return false;
#endif
}

static void checkOutputPaths(const Options& o)
{
    namespace fs = std::filesystem;
    if (o.csv == "-")
        throw std::invalid_argument("--csv requires a file path");
    std::vector<fs::path> paths;
    for (const auto& arg : {o.json, o.csv}) {
        if (arg.empty() || arg == "-")
            continue;
        const auto raw = fs::absolute(arg);
        if (!fs::is_directory(raw.parent_path()) || fs::is_directory(raw) || (fs::is_symlink(raw) && !fs::exists(raw)))
            throw std::invalid_argument("Invalid output path: " + arg);
        const auto path = fs::weakly_canonical(raw);
        for (const auto& other : paths) {
            if (sameOutputPath(path, other))
                throw std::invalid_argument("Output paths must be distinct");
        }
        paths.push_back(path);
    }
}

Options parseOptions(int argc, char* argv[])
{
    Options o;
    int i = 1;
    o.keepGoing = true;
    std::vector<std::string> prefixes;
    std::string format;
    bool jsonFlag = false;
    for (; i < argc; ++i) {
        std::string arg = argv[i];
        const auto equal = arg.find('=');
        bool attached = equal != std::string::npos;
        if (attached)
            arg.resize(equal);
        auto val = [&]() -> std::string {
            if (attached) {
                attached = false;
                if (argv[i][equal + 1])
                    return argv[i] + equal + 1;
            } else if (++i < argc && argv[i][0] && argv[i][0] != '-')
                return argv[i];
            throw std::invalid_argument("Missing value for " + arg);
        };
        auto filter = [&](std::vector<std::string>& dest, std::initializer_list<std::string> values) {
            for (const auto& value : split(val())) {
                if (std::find(values.begin(), values.end(), value) == values.end())
                    throw std::invalid_argument("Invalid " + arg + ": " + value);
                dest.push_back(value);
            }
        };
        if (arg == "-h" || arg == "--help") {
            o.command = "help";
            return o;
        } else if (arg == "--version") {
            o.command = "version";
            return o;
        } else if (arg == "-l" || arg == "--list")
            o.command = "list";
        else if (arg == "--plan")
            o.command = "plan";
        else if (arg == "--doctor")
            o.command = "doctor";
        else if (arg == "-v" || arg == "--verbose")
            o.verbose = true;
        else if (arg == "-m" || arg == "--useMean")
            o.useMean = true;
        else if (arg == "-s" || arg == "--skipVerification")
            o.skipVerification = true;
        else if (arg == "-d" || arg == "--disableAffinity")
            o.disableAffinity = true;
        else if (arg == "--plan-index")
            o.index = number(val(), 1, 16384);
        else if (arg == "-t" || arg == "--testcase" || arg == "-p" || arg == "--testcasePrefixes") {
            auto& dst = (arg == "-p" || arg == "--testcasePrefixes") ? prefixes : o.tests;
            do {
                auto tokens = split(val());
                dst.insert(dst.end(), tokens.begin(), tokens.end());
            } while (i + 1 < argc && argv[i + 1][0] != '-');
        } else if (arg == "--devices") {
            for (const auto& s : split(val())) {
                int d = static_cast<int>(number(s, 0, 4095));
                if (std::find(o.devices.begin(), o.devices.end(), d) != o.devices.end())
                    throw std::invalid_argument("Duplicate device " + s);
                o.devices.push_back(d);
                if (o.devices.size() > 16)
                    throw std::invalid_argument("V1 supports at most 16 local devices");
            }
        } else if (arg == "-b" || arg == "--bufferSize")
            o.sizes.push_back(number(val(), 1, 8192) << 20);
        else if (arg == "--size") {
            for (const auto& s : split(val()))
                o.sizes.push_back(number(s, 1, 8ull << 30, true));
        } else if (arg == "-i" || arg == "--testSamples")
            o.samples = number(val(), 1, 10000);
        else if (arg == "--loopCount")
            o.rounds = number(val(), 1, 10000000);
        else if (arg == "--warmup")
            o.warmup = number(val(), 0, 1000000);
        else if (arg == "--timeout")
            o.timeout = number(val(), 1, 86400);
        else if (arg == "--protocol")
            filter(o.protocols, {"ub_mem", "ub_ctp"});
        else if (arg == "--engine")
            filter(o.engines, {"runtime", "aicore", "aicpu_ts", "ccu"});
        else if (arg == "--prog-mode")
            filter(o.models, {"simd", "simt"});
        else if (arg == "--api")
            filter(o.apis, {"direct", "channel", "wq"});
        else if (arg == "--transport")
            filter(o.transports, {"load_store", "mte", "sdma", "udma"});
        else if (arg == "--coop")
            filter(o.coops, {"thread", "warp", "group"});
        else if (arg == "--mode")
            filter(o.modes, {"immediate", "deferred", "batch"});
        else if (arg == "--op")
            filter(o.ops, {"read", "write", "copy", "h2d", "d2h", "latency", "ack", "event", "barrier"});
        else if (arg == "--cqe")
            filter(o.cqes, {"auto", "every", "tail"});
        else if (arg == "--chunk")
            o.chunk = number(val(), 1, 256u << 20, true);
        else if (arg == "--blocks")
            o.blocks = number(val(), 1, 128);
        else if (arg == "--tile")
            o.tile = number(val(), 32, 64u << 10, true);
        else if (arg == "--depth")
            o.depth = number(val(), 1, 65536);
        else if (arg == "--channels")
            o.channels = number(val(), 1, 16);
        else if (arg == "--keep-going")
            o.keepGoing = true;
        else if (arg == "--fail-fast")
            o.keepGoing = false;
        else if (arg == "-j" || arg == "--json")
            jsonFlag = true;
        else if (arg == "-F" || arg == "--format") {
            format = val();
            if (format != "text" && format != "json")
                throw std::invalid_argument("Invalid format: " + format);
        } else if (arg == "--json-file")
            o.json = val();
        else if (arg == "--csv")
            o.csv = val();
        else
            throw std::invalid_argument("Unknown argument: " + arg);
        if (attached)
            throw std::invalid_argument("Unexpected value for " + arg);
    }
    if (std::set<uint64_t>(o.sizes.begin(), o.sizes.end()).size() != o.sizes.size())
        throw std::invalid_argument("Duplicate buffer size");
    if (jsonFlag || format == "json") {
        if (!o.json.empty() || format == "text")
            throw std::invalid_argument("Conflicting JSON output options");
        o.json = "-";
    }
    if (!prefixes.empty()) {
        if (!o.tests.empty())
            throw std::invalid_argument("Use either --testcase or --testcasePrefixes");
        o.prefixSelection = true;
        o.tests = expandPrefixes(prefixes);
        if (o.tests.empty())
            throw std::invalid_argument("No V1 test matches the specified prefixes");
    }
    if (o.tests.empty())
        o.tests = {"all"};
    if (o.command.empty())
        o.command = "run";
    if (!o.csv.empty() && o.command != "run")
        throw std::invalid_argument("--csv is a run option");
    checkOutputPaths(o);
    if (o.sizes.size() > 128)
        throw std::invalid_argument("Too many sizes");
    return o;
}
} // namespace abw
