/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#pragma once
#include "test_settings.h"

namespace abw {
enum class Topology { Single, OrderedPair, Pair, All, First, FirstPair, Scaled };
enum class Pattern { Host, Local, Pair, Fan, Event, Barrier };
struct Variant {
    Route route;
    std::string op;
    Topology topology;
    Pattern pattern;
    bool bidir = false, reverse = false;
    std::string mode = "immediate", cqe = "auto", coop = {};
    uint32_t depth = 1, channels = 1, blocks = 1;
    bool profileSubmit = false, optionalMode = false, optionalCoop = false;
    uint32_t bandwidthRounds = 0; // Optional recommendation for the default payload.
};
struct Testcase {
    std::string key, group, description;
    size_t minRanks;
    bool matrix;
    std::vector<Variant> variants;
    uint64_t bytes = 1 << 20;
    uint32_t rounds = 16;
    bool explicitSelection = false, fixedSize = false;
    uint32_t warmup = 4;
};
using Cases = std::vector<Testcase>;
using Plans = std::vector<Plan>;
using Devices = std::vector<int>;
Cases registeredCases();
void addHost(Cases&);
void addLocal(Cases&);
void addP2p(Cases&);
void addMulti(Cases&);
void addQueue(Cases&);
void addLatency(Cases&);
void addComparisons(Cases&);
Variant pair(Route, const std::string&, bool both = false, bool ordered = false);
void addModes(Testcase&, Variant);
Cases selectCases(const Options&);
std::vector<std::string> expandPrefixes(const std::vector<std::string>&);
Cases listCases(const Options&);
Plans buildPlans(const Options&);
std::vector<Devices> participants(const Devices&, Topology);
Plans traffic(const Plan&, const Variant&);
} // namespace abw
