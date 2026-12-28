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
Cases registeredCases()
{
    Cases c;
    addHost(c);
    addLocal(c);
    addP2p(c);
    addMulti(c);
    addQueue(c);
    addLatency(c);
    addComparisons(c);
    return c;
}
Variant pair(Route route, const std::string& op, bool both, bool ordered)
{
    Variant v{route, op, ordered && !both ? Topology::OrderedPair : Topology::Pair, Pattern::Pair, both};
    if (route == Route::ChannelSimt) {
        v.mode = "batch";
        v.coop = "group";
        v.depth = 32;
        v.cqe = "every";
    }
    if (route == Route::WqSimt) {
        v.coop = "warp";
        v.cqe = "every";
    }
    return v;
}
// Extra modes are opt-in for matrix tests. Never mix multiple configurations in one cell.
void addModes(Testcase& t, Variant v)
{
    t.variants.push_back(v);
    v.optionalMode = true;
    if (v.route == Route::ChannelSimd || v.route == Route::WqSimd || v.route == Route::WqSimt) {
        v.mode = "deferred";
        t.variants.push_back(v);
        if (v.route == Route::ChannelSimd) {
            v.mode = "batch";
            t.variants.push_back(v);
        }
        if (v.route == Route::WqSimt && v.op == "write") {
            v.optionalMode = false;
            v.optionalCoop = true;
            v.coop = "thread";
            t.variants.push_back(v);
            v.coop = "group";
            v.depth = 4;
            t.variants.push_back(v);
        }
    }
}
} // namespace abw
