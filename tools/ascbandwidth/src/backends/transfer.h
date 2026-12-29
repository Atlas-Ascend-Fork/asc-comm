/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#pragma once

#include "plan.h"
#include <acl/acl.h>
#include <hccl/hccl.h>
#include <functional>
#include <memory>

namespace abw {
struct Context {
    const Plan& plan;
    int rank;
    HcclComm comm; // null for Runtime and local direct cases
    aclrtStream stream;
    std::function<void()> barrier; // all ranks, abortable, outside device timing only
    // Private, transient inter-rank exchange (up to 1024 bytes per rank); never printed.
    std::function<void(const void*, void*, size_t)> allGather;
    std::vector<void*> registeredAllocations; // released after communicator destruction
    int cleanupError = 0;
    bool reserveTsWarmup = false;
    void recordCleanup(int rc) noexcept
    {
        if (!cleanupError)
            cleanupError = rc;
    }
};

class Transfer {
public:
    virtual ~Transfer() = default;
    // Called only after all ranks have verified the preceding plan and the
    // context has been updated in place. Resource sharing is opt-in per backend.
    virtual void reconfigure() { throw std::logic_error("Transfer does not support reuse"); }
    // Called by every rank before warmup and each sample, followed by stream sync and barrier.
    virtual void prepare(uint32_t epoch) = 0;
    // Called on all ranks. Passive ranks may do nothing. Enqueue on Context::stream.
    // All tail waits must precede return or be ordered on that stream before the end event.
    virtual void launch(uint32_t rounds) = 0;
    // Auxiliary traffic joins after the target's end event, before the host window closes.
    virtual void joinBackground() {}
    // Called after stream sync and a global barrier. Check status and payload, throw on mismatch.
    virtual Details verify(uint32_t rounds) = 0;
};

inline void check(int rc, const char* where)
{
    if (rc != 0)
        throw std::runtime_error(std::string(where) + " failed (" + std::to_string(rc) + ")");
}

// Device-memory fills/checks via bounded host staging, outside the timed region.
uint32_t patternWord(uint32_t seed, uint32_t index);
void fillDevice(void* device, uint64_t bytes, uint32_t seed);
void checkDevice(const void* device, uint64_t bytes, uint32_t seed);
std::unique_ptr<Transfer> makeNbi(Context& ctx); // nbi or wq
std::unique_ptr<Transfer> makeCcu(Context& ctx);
std::unique_ptr<Transfer> makeDirect(Context& ctx); // simt or mte
std::unique_ptr<Transfer> makeRuntime(Context& ctx);
} // namespace abw
