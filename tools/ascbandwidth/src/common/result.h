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
#include "plan.h"
#include <map>

namespace abw {
// Cross-engine comparisons keep the same stream event boundary on all routes.
inline bool useKernelClock(const Plan& p) { return p.route == Route::Ts && p.key == "aicpu_ts"; }
inline const char* rateClock(const Plan& p)
{
    if (p.window == "ack" || p.window == "chain" || p.op == "event" || p.op == "barrier")
        return "";
    return useKernelClock(p) ? "kernel" : "event";
}

struct Sample {
    uint32_t index;
    int rank;
    uint64_t bytes;
    double elapsedNs;
    double coordinatedNs;
    Details detail;
};

struct Result {
    Plan plan;
    std::string status;
    std::string message;
    std::vector<Sample> samples;
    std::map<std::string, double> metrics;
};

double median(std::vector<double> values);
void summarize(Result& result);
Result execute(const Plan& plan);
std::vector<int> visibleDevices(unsigned timeout);
std::string features();
std::string environment();
} // namespace abw
