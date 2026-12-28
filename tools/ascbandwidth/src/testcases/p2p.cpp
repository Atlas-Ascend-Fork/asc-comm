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
// Tune only ordinary pair matrices. Comparisons and queue sweeps share the
// same routes but require their own fixed concurrency and sampling parameters.
static void recommendBandwidth(Testcase& t)
{
    for (auto& v : t.variants) {
        if (v.route == Route::Mte) {
            t.warmup = 100;
            v.blocks = 4;
            v.bandwidthRounds = 1000;
        } else if (v.route == Route::ChannelSimd || v.route == Route::WqSimd) {
            t.warmup = 100;
            v.depth = v.mode == "batch" ? 1024 : 1000;
            v.bandwidthRounds = v.depth;
        } else if (v.route == Route::WqSimt) {
            t.warmup = 10;
            t.rounds = 10;
            if (v.coop != "group") {
                v.depth = t.rounds;
                v.bandwidthRounds = t.rounds;
            }
        }
    }
}

void addP2p(Cases& c)
{
    for (auto route :
         {Route::LoadStore, Route::Mte, Route::ChannelSimd, Route::ChannelSimt, Route::WqSimd, Route::WqSimt})
        for (bool both : {false, true})
            for (std::string op : {"read", "write"}) {
                Testcase t{
                    std::string(both ? "d2d_bidir_" : "d2d_") + op + "_" + backend(route).name,
                    "p2p",
                    (both ? "Bidirectional " : "Remote ") + op,
                    2,
                    true,
                    {}};
                addModes(t, pair(route, op, both, true));
                recommendBandwidth(t);
                c.push_back(t);
            }
    Testcase same{"same_direction", "p2p", "Push vs pull in one data direction", 2, false, {}};
    for (auto route : {Route::ChannelSimd, Route::Ccu}) {
        same.variants.push_back(pair(route, "write"));
        auto read = pair(route, "read");
        read.reverse = true;
        same.variants.push_back(read);
    }
    c.push_back(same);
    for (auto r : {Route::Mte, Route::Ccu}) {
        bool mte = r == Route::Mte;
        Testcase t{
            mte ? "ub_memory" : "ccu_transfer",
            "p2p",
            mte ? "UB_MEM block scaling" : "CCU directed and bidirectional",
            2,
            false,
            {}};
        for (std::string op : {"read", "write"})
            for (bool both : {false, true}) {
                auto v = pair(r, op, both);
                t.variants.push_back(v);
                if (mte) {
                    v.blocks = 4;
                    t.variants.push_back(v);
                }
            }
        c.push_back(t);
    }
}
} // namespace abw
