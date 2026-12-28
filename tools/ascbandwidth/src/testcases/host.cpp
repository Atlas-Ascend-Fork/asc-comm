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
void addHost(Cases& c)
{
    for (bool multi : {false, true})
        for (bool both : {false, true})
            for (bool h2d : {true, false}) {
                std::string prefix = multi ? (h2d ? "h2all" : "all2h") : (h2d ? "h2d" : "d2h");
                Variant v{
                    Route::Runtime, h2d ? "h2d" : "d2h", multi ? Topology::All : Topology::Single, Pattern::Host, both};
                c.push_back(
                    {prefix + (both ? "_bidir" : "") + "_runtime",
                     "host",
                     std::string(h2d ? "Host → NPU" : "NPU → Host") + (both ? " with reverse traffic" : ""),
                     multi ? 2u : 1u,
                     true,
                     {v}});
            }
}
} // namespace abw
