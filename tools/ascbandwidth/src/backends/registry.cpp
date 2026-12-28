/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "plan.h"
#include "aicpu_ts/kernel_args.h"
namespace abw {
std::string name(Engine value)
{
    switch (value) {
        case Engine::Runtime:
            return "runtime";
        case Engine::Aicore:
            return "aicore";
        case Engine::AicpuTs:
            return "aicpu_ts";
        case Engine::Ccu:
            return "ccu";
    }
    throw std::logic_error("unknown Engine");
}
std::string name(Api value)
{
    switch (value) {
        case Api::None:
            return "";
        case Api::Direct:
            return "direct";
        case Api::Channel:
            return "channel";
        case Api::WorkQueue:
            return "wq";
    }
    throw std::logic_error("unknown Api");
}
std::string name(ProgrammingModel value)
{
    switch (value) {
        case ProgrammingModel::None:
            return "";
        case ProgrammingModel::SIMD:
            return "simd";
        case ProgrammingModel::SIMT:
            return "simt";
    }
    throw std::logic_error("unknown ProgrammingModel");
}
std::string name(Protocol value)
{
    switch (value) {
        case Protocol::None:
            return "";
        case Protocol::UbMem:
            return "ub_mem";
        case Protocol::UbCtp:
            return "ub_ctp";
    }
    throw std::logic_error("unknown Protocol");
}
#ifdef ABW_ENABLE_CANN
constexpr bool hasCANN = true;
#else
constexpr bool hasCANN = false;
#endif
#ifdef ABW_ENABLE_DIRECT
constexpr bool hasDIRECT = true;
#else
constexpr bool hasDIRECT = false;
#endif
#ifdef ABW_ENABLE_NBI
constexpr bool hasNBI = true;
#else
constexpr bool hasNBI = false;
#endif
#ifdef ABW_ENABLE_CHANNEL_SIMT
constexpr bool hasCHANNEL_SIMT = true;
#else
constexpr bool hasCHANNEL_SIMT = false;
#endif
#ifdef ABW_ENABLE_WQ_SIMT
constexpr bool hasWQ_SIMT = true;
#else
constexpr bool hasWQ_SIMT = false;
#endif
#ifdef ABW_ENABLE_CCU
constexpr bool hasCCU = true;
#else
constexpr bool hasCCU = false;
#endif
#ifdef ABW_ENABLE_AICPU_TS
constexpr bool hasAICPU_TS = true;
#else
constexpr bool hasAICPU_TS = false;
#endif

const std::vector<BackendDescriptor>& backends()
{
    using M = ProgrammingModel;
    static const std::vector<BackendDescriptor> table{
        {Route::Runtime, Engine::Runtime, M::None, Api::None, "runtime", hasCANN},
        {Route::LoadStore, Engine::Aicore, M::SIMT, Api::Direct, "direct_simt", hasDIRECT},
        {Route::Mte, Engine::Aicore, M::SIMD, Api::Direct, "direct_mte", hasDIRECT},
        {Route::ChannelSimd, Engine::Aicore, M::SIMD, Api::Channel, "channel_simd", hasNBI},
        {Route::ChannelSimt, Engine::Aicore, M::SIMT, Api::Channel, "channel_simt", hasCHANNEL_SIMT},
        {Route::WqSimd, Engine::Aicore, M::SIMD, Api::WorkQueue, "wq_simd", hasNBI},
        {Route::WqSimt, Engine::Aicore, M::SIMT, Api::WorkQueue, "wq_simt", hasWQ_SIMT},
        {Route::Ccu, Engine::Ccu, M::None, Api::None, "ccu", hasCCU},
        {Route::Ts, Engine::AicpuTs, M::None, Api::None, "aicpu_ts", hasAICPU_TS}};
    return table;
}
const BackendDescriptor& backend(Route r)
{
    for (const auto& b : backends())
        if (b.route == r)
            return b;
    throw std::logic_error("unknown backend");
}
bool BackendDescriptor::requiresComm(size_t ranks) const
{
    return route == Route::Ts || (ranks > 1 && route != Route::Runtime);
}
std::string unavailable(const Plan& p)
{
    if (!p.path().compiled)
        return std::string("Backend not compiled: ") + p.path().name;
#ifndef ABW_WQ_SIMT_READ
    if (p.route == Route::WqSimt && p.op == "read")
        return "Installed SDK lacks Work Queue SIMT read_nbi";
#endif
    return {};
}
std::string invalidConfiguration(const Plan& p)
{
    const auto r = p.route;
    if (p.channels > 1 && r != Route::ChannelSimd)
        return "Multiple channels require SIMD Channel";
    if (p.blocks > 1 && p.path().api != Api::Direct)
        return "Multiple blocks require Direct";
    if (p.op == "latency" && (p.blocks != 1 || p.bytes <= 128 || p.bytes % 8))
        return "Chain requires >128 bytes aligned to 8, one block";
    if (p.op == "ack" && (p.channels != 1 || p.depth != 1 || p.bytes > p.chunk))
        return "ACK requires one unfragmented request";
    if (r == Route::LoadStore && p.bytes % 4)
        return "SIMT load/store requires 4 B alignment";
    if (r == Route::Mte && (p.tile % 32 || p.bytes % (32 * p.blocks)))
        return "MTE tiles and slices must be 32 B aligned";
    if (r == Route::Ccu && p.chunk >= (256u << 20))
        return "CCU chunk must be below 256 MiB";
    if (r == Route::Ts && (p.depth > ts::MaxDepth || (p.mode == "immediate" && p.depth != 1)))
        return "Invalid TS depth";
    if ((r == Route::ChannelSimd || r == Route::WqSimd || r == Route::WqSimt) && p.depth > 1024)
        return "Queue depth exceeds 1024";
    if (r == Route::ChannelSimd && p.bytes < p.channels)
        return "Each channel needs at least one byte";
    if (r == Route::ChannelSimt || r == Route::WqSimt) {
        const auto count = p.requestsPerChunk();
        const auto minimum = count * (r == Route::ChannelSimt ? 2U : 1U);
        if (count > 1 && p.depth != count)
            return "SIMT group depth must equal requests per chunk";
        if (p.chunk < minimum || (p.bytes % p.chunk && p.bytes % p.chunk < minimum))
            return "Each SIMT chunk, including the last, requires at least " + std::to_string(minimum) + " bytes";
    }
    if (p.depth > 1 && p.path().api != Api::Channel && p.path().api != Api::WorkQueue && r != Route::Ts)
        return "Unsupported depth";
    return {};
}
} // namespace abw
