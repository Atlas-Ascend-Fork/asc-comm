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
#include <algorithm>
namespace abw {
Protocol Plan::link() const
{
    if (!waiver.empty() || route == Route::Runtime || (route == Route::Ts && op == "copy"))
        return Protocol::None;
    if (path().api == Api::Direct)
        return devices.size() == 1 ? Protocol::None : Protocol::UbMem;
    return Protocol::UbCtp;
}
std::string Plan::transport() const
{
    if (route == Route::LoadStore)
        return "load_store";
    if (route == Route::Mte)
        return "mte";
    if (route == Route::Ts)
        return op == "copy" ? "sdma" : "udma";
    return {};
}
uint32_t Plan::requestsPerChunk() const
{
    if (route == Route::ChannelSimt)
        return 32;
    if (route == Route::WqSimt && coop == "group")
        return 4;
    return 1;
}
std::string Plan::completion() const
{
    if (!waiver.empty())
        return "N/A";
    switch (route) {
        case Route::Ts:
            return op == "copy" ? "RTSQ head/tail" : "channel drain + RTSQ head/tail";
        case Route::Ccu:
            return "CCU event_wait + operation count";
        case Route::Runtime:
            return op == "barrier" ? "process barrier" :
                   op == "event"   ? "empty event interval" :
                                     "ACL stream completion";
        case Route::LoadStore:
        case Route::Mte:
            return "kernel completion";
        case Route::ChannelSimt:
            return "group batch commit + drain";
        case Route::ChannelSimd:
        case Route::WqSimd:
        case Route::WqSimt:
            return op == "ack" ? "remote sequence ACK" : "AIV drain";
    }
    throw std::logic_error("unknown route");
}
bool Plan::active(int rank) const
{
    return std::any_of(edges.begin(), edges.end(), [&](const Edge& e) { return e.initiator == rank; });
}

uint64_t Plan::volume(int rank) const
{
    uint64_t sum = 0;
    for (const auto& e : edges)
        if (e.initiator == rank && e.target)
            sum += (window == "chain" ? sizeof(uint64_t) : e.bytes);
    return sum;
}

} // namespace abw
