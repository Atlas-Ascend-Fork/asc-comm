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
void addComparisons(Cases& c)
{
    Testcase ts{"aicpu_ts", "comparison", "Local SDMA and remote UDMA", 1, false, {}};
    ts.warmup = 100;
    for (std::string mode : {"immediate", "batch"}) {
        Variant copy{Route::Ts, "copy", Topology::Single, Pattern::Local};
        copy.mode = mode;
        if (mode == "batch")
            copy.depth = copy.bandwidthRounds = 1000;
        ts.variants.push_back(copy);
        for (auto op : {"read", "write"})
            for (bool both : {false, true}) {
                auto v = pair(Route::Ts, op, both);
                v.mode = mode;
                v.depth = copy.depth;
                v.bandwidthRounds = copy.bandwidthRounds;
                ts.variants.push_back(v);
            }
    }
    c.push_back(ts);
    auto compare = [&](std::string key, const char* desc, std::initializer_list<Route> routes,
                       bool groupBatch = false) {
        Testcase t{key, "comparison", desc, 2, false, {}};
        for (auto op : {"read", "write"})
            for (auto r : routes) {
                auto v = pair(r, op);
                v.profileSubmit = groupBatch;
                if (groupBatch && r == Route::ChannelSimd) {
                    v.mode = "batch";
                    v.depth = 32;
                }
                t.variants.push_back(v);
            }
        c.push_back(t);
    };
    compare("access_paths", "Direct vs channel", {Route::LoadStore, Route::Mte, Route::ChannelSimd});
    compare(
        "engine_comparison", "UB_CTP across engines",
        {Route::ChannelSimd, Route::Ccu, Route::Ts, Route::ChannelSimt, Route::WqSimd, Route::WqSimt});
    compare(
        "api_comparison", "Channel vs work queue",
        {Route::ChannelSimd, Route::WqSimd, Route::ChannelSimt, Route::WqSimt});
    compare(
        "pm_comparison", "SIMD vs SIMT per API", {Route::ChannelSimd, Route::ChannelSimt, Route::WqSimd, Route::WqSimt},
        true);
}
} // namespace abw
