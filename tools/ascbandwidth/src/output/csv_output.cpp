/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "output.h"
#include <iomanip>

namespace abw {
static std::string field(const std::string& s)
{
    std::string r = "\"";
    for (char c : s) {
        if (c == '"')
            r += '"';
        r += c;
    }
    return r + '"';
}

void writeCsv(std::ostream& out, const std::vector<Result>& results)
{
    out << "plan_id,test,engine,programming_model,api,transport,cooperation,op,window,mode,bytes,chunk,depth,channels,"
           "blocks,tile,rounds,warmup,edges,"
           "status,message,warning,sample,rank,device,target_bytes,elapsed_ns,coordinated_ns,submit_ns,"
           "latency_ns,operations,verified,note,protocol,completion,kernel_ns,cqe,host_enqueue_ns,aggregation,skip_"
           "verification,disable_affinity,submit_ticks,rate_clock,warmup_in_kernel\n";
    size_t index = 0;
    out << std::setprecision(17);
    for (const auto& r : results) {
        const auto& p = r.plan;
        ++index;
        const auto finishRow = [&](uint64_t ticks = 0) {
            out << ',' << (p.useMean ? "mean" : "median") << ',' << (p.skipVerification ? "true" : "false") << ','
                << (p.disableAffinity ? "true" : "false") << ',' << (ticks ? std::to_string(ticks) : "") << ','
                << rateClock(p) << ',' << (p.warmupInKernel() ? "true" : "false") << '\n';
        };
        std::string edges;
        for (const auto& e : p.edges)
            edges += edgeLabel(p, e) + " ";
        for (size_t i = 0; i < std::max<size_t>(1, r.samples.size()); ++i) {
            out << (p.index ? p.index : index) << ',' << field(p.key) << ',' << name(p.path().engine) << ','
                << name(p.path().model) << ',' << name(p.path().api) << ',' << p.transport() << ',' << p.coop << ','
                << field(p.op) << ',' << field(p.window) << ',' << field(p.mode) << ',' << p.bytes << ',' << p.chunk
                << ',' << p.depth << ',' << p.channels << ',' << p.blocks << ',' << p.tile << ',' << p.rounds << ','
                << p.warmup << ',' << field(edges) << ',' << r.status << ',' << field(r.message) << ','
                << resultWarning(p);
            if (r.samples.empty()) {
                out << ",,,,,,,,,,,," << p.protocol() << ',' << field(p.completion()) << ",," << p.cqe << ',';
                finishRow();
                continue;
            }
            auto& s = r.samples[i];
            out << ',' << s.index << ',' << s.rank << ',' << p.devices.at(s.rank) << ',' << s.bytes << ',';
            if (p.op != "barrier")
                out << s.elapsedNs;
            out << ',' << s.coordinatedNs << ',';
            if (s.detail.submitNs > 0)
                out << s.detail.submitNs;
            out << ',';
            if (s.detail.latencyNs > 0)
                out << s.detail.latencyNs;
            out << ',' << s.detail.operations << ',' << (s.detail.verified ? "true" : "false") << ','
                << field(s.detail.note) << ',' << p.protocol() << ',' << field(p.completion()) << ',';
            if (s.detail.kernelNs > 0)
                out << s.detail.kernelNs;
            out << ',' << p.cqe << ',';
            if (s.detail.enqueueNs > 0)
                out << s.detail.enqueueNs;
            finishRow(s.detail.submitTicks);
        }
    }
}
} // namespace abw
