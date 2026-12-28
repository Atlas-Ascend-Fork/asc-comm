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
#include <optional>

namespace abw {
struct Options {
    std::string command;
    std::vector<std::string> tests;
    std::vector<int> devices;
    std::vector<uint64_t> sizes;
    std::vector<std::string> engines, protocols, models, apis, transports, modes, ops, coops, cqes;
    std::string json, csv;
    uint32_t index = 0; // one-based index after filtering, zero means all
    uint32_t rounds = 0, samples = 3, timeout = 90;
    std::optional<uint32_t> warmup; // Zero explicitly disables the testcase's warmup.
    uint32_t depth = 0, channels = 0, blocks = 0, tile = 0;
    uint64_t chunk = 0;
    bool keepGoing = false;
    bool prefixSelection = false;
    bool verbose = false, skipVerification = false, disableAffinity = false, useMean = false;
};
Options parseOptions(int argc, char* argv[]);
std::string help();
} // namespace abw
