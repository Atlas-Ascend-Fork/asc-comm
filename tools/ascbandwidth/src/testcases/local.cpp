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
void addLocal(Cases& c)
{
    for (auto route : {Route::Runtime, Route::LoadStore, Route::Mte}) {
        for (std::string op : {"copy", "read", "write"}) {
            if ((route == Route::Runtime && op != "copy") || (route == Route::Mte && op == "write"))
                continue;
            c.push_back(
                {"local_" + op + "_" + backend(route).name,
                 "local",
                 "Device-local " + op,
                 1,
                 true,
                 {{route, op, Topology::Single, Pattern::Local}}});
        }
    }
}
} // namespace abw
