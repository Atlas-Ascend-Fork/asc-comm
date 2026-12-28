/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// Adapted from cann/asc-comm aicpu_ts_direct/{sdma,udma}_perftest.
// Each launch handles a single plan with bounded groups and explicit completion evidence.
#include <asccomm/asccomm_primitives.h>
#include "compat.h"
#include "schedule.h"

namespace abw::ts {
namespace {
constexpr char BatchTag[] = "ascbandwidth_ts";

struct Engine {
    Completion completion;
    uint64_t now() const { return counter(); }
    int32_t wait() { return completion.wait(); }
    int32_t sync(const Args& a, uint32_t index)
    {
        int32_t rc = asccomm_channel_notify_record_on_thread(a.thread, a.channel, index);
        if (rc == 0)
            rc = asccomm_channel_notify_wait_on_thread(a.thread, a.channel, index, a.timeout);
        return rc == 0 ? wait() : rc;
    }
    int32_t begin() const { return asccomm_batch_mode_start(BatchTag); }
    int32_t end() const { return asccomm_batch_mode_end(BatchTag); }
    int32_t drain(const Args& a) const { return asccomm_channel_drain_on_thread(a.thread, a.channel); }
    int32_t submit(const Args& a, uint64_t offset, uint64_t size) const
    {
        auto* dst = reinterpret_cast<void*>(a.destination + offset);
        auto* src = reinterpret_cast<const void*>(a.source + offset);
        switch (a.op) {
            case Operation::Copy:
                return asccomm_local_copy_on_thread(a.thread, dst, src, size);
            case Operation::Read:
                return asccomm_read_on_thread(a.thread, a.channel, dst, src, size);
            case Operation::Write:
                return asccomm_write_on_thread(a.thread, a.channel, dst, src, size);
        }
        return -7;
    }
};
} // namespace
} // namespace abw::ts

extern "C" __attribute__((visibility("default"))) uint32_t AscbandwidthTs(const abw::ts::Args* args)
{
    using namespace abw::ts;
    if (!args || args->version != KernelVersion || !args->report || !args->thread) {
        trace(true, "invalid arguments", -7);
        return 1;
    }
    const auto& a = *args;
    trace(a.trace, "entry");
    Report report{};
    report.version = KernelVersion;
    report.epoch = a.epoch;
    report.frequency = frequency();
    Engine engine;
    trace(a.trace, "checking RTSQ mapping");
    int32_t rc = engine.completion.initialize(a, report);
    trace(a.trace || rc, "RTSQ mapping", rc);
    if (rc == 0)
        rc = asccomm_set_notify_wait_timeout(static_cast<float>(a.timeout));
    if (rc == 0)
        rc = asccomm_thread_res_acquire_timeout(static_cast<float>(a.timeout));
    trace(a.trace, "before transfer", rc);
    if (rc == 0)
        rc = transfer(a, report, engine);
    trace(a.trace || rc, "transfer", rc);
    report.status = rc;
    report.driverStatus = engine.completion.driverStatus;
    *reinterpret_cast<Report*>(a.report) = report;
    // The kernel is stream-ordered and the final wait occurs before returning.
    // Return failures via the report so Host verification keeps the original status.
    trace(a.trace, "report written");
    return 0;
}
