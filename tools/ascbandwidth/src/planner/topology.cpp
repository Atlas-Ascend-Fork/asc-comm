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
std::vector<Devices> participants(const Devices& d, Topology t)
{
    std::vector<Devices> out;
    if (t == Topology::Single) {
        for (int i : d)
            out.push_back({i});
    } else if (t == Topology::First)
        out.push_back({d.front()});
    else if (t == Topology::All) {
        if (d.size() > 1)
            out.push_back(d);
    } else if (t == Topology::FirstPair || t == Topology::Scaled) {
        if (d.size() > 1)
            out.push_back({d[0], d[1]});
        if (t == Topology::Scaled && d.size() > 2)
            out.push_back(d);
    } else
        for (size_t i = 0; i < d.size(); ++i)
            for (size_t j = 0; j < d.size(); ++j)
                if (i < j || (i > j && t == Topology::OrderedPair))
                    out.push_back({d[i], d[j]});
    return out;
}
static void addEdge(Plan& p, int rank, int peer)
{
    int src = (p.op == "read" || p.op == "latency") ? peer : rank;
    int dst = (p.op == "read" || p.op == "latency") ? rank : peer;
    p.edges.push_back({rank, src, dst, p.bytes});
}

Plans traffic(const Plan& b, const Variant& v)
{
    Plans out;
    int n = static_cast<int>(b.devices.size());
    if (v.pattern == Pattern::Host) {
        for (int target = 0; target < n; ++target) {
            Plan p = b;
            for (int i = 0; i < n; ++i) {
                int src = p.op == "h2d" ? Host : i, dst = p.op == "h2d" ? i : Host;
                p.edges.push_back({i, src, dst, p.bytes * (target == i ? 1 : 2), target == i});
                if (v.bidir)
                    p.edges.push_back({i, dst, src, p.bytes * 2, false});
            }
            out.push_back(p);
        }
    } else if (v.pattern == Pattern::Fan) {
        int centers = v.topology == Topology::Scaled ? 1 : n;
        for (int center = 0; center < centers; ++center) {
            Plan p = b;
            for (int i = 0; i < n; ++i)
                if (i != center)
                    addEdge(p, v.reverse ? center : i, v.reverse ? i : center);
            p.window = v.reverse ? "device" : "coordinated";
            out.push_back(p);
        }
    } else {
        Plan p = b;
        if (v.pattern == Pattern::Pair) {
            addEdge(p, v.reverse ? 1 : 0, v.reverse ? 0 : 1);
            if (v.bidir) {
                addEdge(p, 1, 0);
                p.window = "pair";
            }
            if (p.op == "latency")
                p.window = "chain";
            if (p.op == "ack")
                p.window = "ack";
        } else {
            if (v.pattern != Pattern::Local) {
                p.window = "control";
                p.bytes = p.chunk = 0;
            }
            p.edges.push_back({0, 0, 0, p.bytes});
        }
        out.push_back(p);
    }
    return out;
}
} // namespace abw
