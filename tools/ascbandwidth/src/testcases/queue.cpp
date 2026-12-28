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
void addQueue(Cases& c)
{
    Testcase submit{"submit_completion", "queue", "Immediate vs deferred", 2, false, {}};
    Testcase batch{"batch_vs_normal", "queue", "Batch vs deferred requests", 2, false, {}, 1 << 20, 128};
    Testcase density{"completion_density", "queue", "CQE per request vs tail", 2, false, {}};
    Testcase pressure{"queue_pressure", "queue", "Requests per drain", 2, false, {}, 1 << 20, 128};
    Testcase wq{"work_queue", "queue", "Work queue publication", 2, false, {}};
    for (std::string op : {"read", "write"}) {
        auto v = pair(Route::ChannelSimd, op);
        v.profileSubmit = true;
        v.depth = 4;
        v.cqe = "tail";
        for (auto mode : {"immediate", "deferred"}) {
            v.mode = mode;
            submit.variants.push_back(v);
            auto q = pair(Route::WqSimd, op);
            q.profileSubmit = true;
            q.mode = mode;
            q.depth = 4;
            wq.variants.push_back(q);
            q = pair(Route::WqSimt, op);
            q.profileSubmit = true;
            q.mode = mode;
            wq.variants.push_back(q);
        }
        for (auto depth : {1u, 4u, 16u, 64u}) {
            v.depth = depth;
            v.cqe = "tail";
            for (auto mode : {"deferred", "batch"}) {
                v.mode = mode;
                batch.variants.push_back(v);
            }
            v.mode = "immediate";
            v.cqe = "every";
            pressure.variants.push_back(v);
        }
        v.depth = 16;
        for (auto cq : {"every", "tail"}) {
            v.cqe = cq;
            density.variants.push_back(v);
        }
    }
    Testcase coop{"wq_cooperation", "queue", "Deferred write by thread, warp or group", 2, false, {}};
    for (auto group : {"thread", "warp", "group"}) {
        auto q = pair(Route::WqSimt, "write");
        q.profileSubmit = true;
        q.coop = group;
        q.mode = "deferred";
        q.depth = q.coop == "group" ? 4 : 1;
        coop.variants.push_back(q);
    }
    c.insert(c.end(), {submit, batch, density, pressure, wq, coop});
}
} // namespace abw
