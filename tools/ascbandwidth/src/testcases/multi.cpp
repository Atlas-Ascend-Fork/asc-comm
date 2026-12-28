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
void addMulti(Cases& c)
{
    Testcase scaling{"channel_scaling", "multi", "Channels per peer", 2, false, {}};
    for (std::string op : {"read", "write"}) {
        for (auto route : {Route::ChannelSimd, Route::LoadStore})
            for (bool center : {false, true}) {
                Variant v{route, op, Topology::All, Pattern::Fan, false, center};
                Testcase t{
                    (center ? "one2all_" : "all2one_") + op + "_" + backend(route).name,
                    "multi",
                    center ? "One initiator" : "Multiple initiators",
                    3,
                    true,
                    {}};
                addModes(t, v);
                c.push_back(t);
            }
        for (unsigned n : {1u, 2u, 4u}) {
            Variant v{Route::ChannelSimd, op, Topology::Scaled, Pattern::Fan, false, true};
            v.channels = n;
            scaling.variants.push_back(v);
        }
    }
    c.push_back(scaling);
}
} // namespace abw
