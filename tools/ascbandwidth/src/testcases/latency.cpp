/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "testcase.h"
namespace abw {
void addLatency(Cases& c)
{
    c.push_back(
        {"d2d_latency_direct_simt",
         "latency",
         "Dependent pointer chain",
         2,
         true,
         {pair(Route::LoadStore, "latency", false, true)},
         2 << 20,
         65536});
    c.push_back(
        {"notify_ack",
         "latency",
         "Remote sequence acknowledgment",
         2,
         false,
         {pair(Route::ChannelSimd, "ack")},
         16,
         1});
    Testcase control{
        "control_overhead",
        "latency",
        "Empty event, process barrier and 32-byte requests",
        1,
        false,
        {{Route::Runtime, "event", Topology::First, Pattern::Event},
         {Route::Runtime, "barrier", Topology::All, Pattern::Barrier}},
        32};
    control.fixedSize = true;
    for (auto r : {Route::ChannelSimd, Route::Ccu}) {
        auto v = pair(r, "write");
        v.topology = Topology::FirstPair;
        control.variants.push_back(v);
    }
    c.push_back(control);
}
} // namespace abw
