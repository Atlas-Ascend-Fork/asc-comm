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

#include "communication_path.h"
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace abw {
constexpr int Host = -1;
struct Unsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Ranks are indices into Plan::devices. The direction of a read is src -> initiator.
struct Edge {
    int initiator;
    int src, dst;
    uint64_t bytes; // total per round, across all tiles, blocks and channels
    bool target = true;
};

struct Plan {
    std::string key;
    Route route = Route::Runtime;
    bool matrix = false;
    bool profileSubmit = false;
    std::string coop;
    const BackendDescriptor& path() const { return backend(route); }
    Protocol link() const;
    std::string protocol() const { return name(link()); }
    std::string transport() const;
    uint32_t requestsPerChunk() const;
    std::string op;                 // read, write, copy, notify, latency, ack, event
    std::string cqe = "auto";       // UB_CTP completion generation request: every or tail
    std::string mode = "immediate"; // immediate, deferred, batch
    std::string window = "flow";    // flow, pair, device, coordinated, chain, ack, control
    std::vector<int> devices;
    std::vector<std::string> socNames; // runtime observations indexed by rank, empty when unavailable
    std::vector<Edge> edges;
    uint64_t bytes = 0; // requested S (each target edge)
    uint64_t chunk = 0; // max bytes per operation (nonzero, <= bytes)
    uint32_t blocks = 1;
    uint32_t depth = 1;    // operations per drain
    uint32_t channels = 1; // per participating peer
    uint32_t tile = 16384;
    uint32_t rounds = 16, warmup = 4, samples = 3;
    uint32_t timeout = 90; // seconds
    uint32_t index = 0;
    bool verbose = false, skipVerification = false, disableAffinity = false, useMean = false;
    std::string waiver;
    bool warmupInKernel() const { return route == Route::Ts && key == "aicpu_ts" && mode == "batch" && warmup != 0; }
    std::string completion() const;
    bool active(int rank) const;
    uint64_t volume(int rank) const;
};

struct Details {
    double submitNs = 0;     // per operation, zero when unavailable
    double latencyNs = 0;    // ns per dependent hop or per round trip
    uint64_t operations = 0; // total, not per round
    std::string note;
    bool verified = true;
    double enqueueNs = 0; // optional host dispatch interval for the entire sample
    double kernelNs = 0;  // optional complete inner interval, excluding device kernel launch
    uint64_t submitTicks = 0;
};
} // namespace abw
