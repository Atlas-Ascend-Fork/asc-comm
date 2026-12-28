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
#include <string>
#include <vector>

namespace abw {
enum class Engine { Runtime, Aicore, AicpuTs, Ccu };
enum class ProgrammingModel { None, SIMD, SIMT };
enum class Api { None, Direct, Channel, WorkQueue };
enum class Protocol { None, UbMem, UbCtp };
enum class Route { Runtime, LoadStore, Mte, ChannelSimd, ChannelSimt, WqSimd, WqSimt, Ccu, Ts };
struct BackendDescriptor {
    Route route;
    Engine engine;
    ProgrammingModel model;
    Api api;
    const char* name;
    bool compiled;
    bool requiresComm(size_t ranks) const;
};
struct Plan;
const std::vector<BackendDescriptor>& backends();
const BackendDescriptor& backend(Route route);
std::string name(Engine value);
std::string name(Api value);
std::string name(ProgrammingModel value);
std::string name(Protocol value);
std::string unavailable(const Plan& plan);
std::string invalidConfiguration(const Plan& plan);
} // namespace abw
