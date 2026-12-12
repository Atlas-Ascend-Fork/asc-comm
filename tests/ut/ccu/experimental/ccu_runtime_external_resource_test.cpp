/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License"). Please refer to the License for details.
 * You may not use this file except in compliance with the License. THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS,
 * WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE. See LICENSE in the root of the software repository for the
 * full text of the License.
 */

#include "ccu_runtime_backend.h"

#include "ccu/experimental/ccu_runtime.h"

#include <algorithm>
#include <cstdint>
#include <new>
#include <vector>

namespace {

constexpr uint64_t kInstance = 0x1234;
constexpr uint64_t kXnVaBase = 0x10000;
constexpr uint64_t kCkeVaBase = 0x20000;
constexpr uint64_t kSyncTimeoutMs = 1000;
constexpr uint32_t kNonDefaultDieId = 1;

struct FakeSet {
    bool isEvent = false;
    std::vector<uint64_t> vas;
};

struct FakeContext {
    std::vector<FakeSet*> sets;
};

class FakeBackend final : public ccu::runtime::Backend {
public:
    ccu_status_t contextCreate(void*, void** context, uint32_t* rank, uint32_t* rankSize) noexcept override
    {
        if (!context || *context || !rank || !rankSize)
            return CCU_STATUS_INVALID_ARGUMENT;
        auto* created = new (std::nothrow) FakeContext;
        if (!created)
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        *context = created;
        *rank = 0;
        *rankSize = 1;
        return CCU_STATUS_SUCCESS;
    }

    ccu_status_t contextDestroy(void* context) noexcept override
    {
        auto* fakeContext = static_cast<FakeContext*>(context);
        if (!fakeContext)
            return CCU_STATUS_INVALID_ARGUMENT;
        for (FakeSet* set : fakeContext->sets) {
            if (set->isEvent)
                ++contextReleasedEvents;
            else
                ++contextReleasedXns;
            delete set;
        }
        delete fakeContext;
        ++destroyedContexts;
        return CCU_STATUS_SUCCESS;
    }

    ccu_status_t externalEventVa(
        void* context, uint32_t dieId, uint32_t count, void** eventSet, uint64_t* vas) noexcept override
    {
        return reserve(context, dieId, count, eventSet, vas, true);
    }

    ccu_status_t externalXnVa(
        void* context, uint32_t dieId, uint32_t count, void** varSet, uint64_t* vas) noexcept override
    {
        return reserve(context, dieId, count, varSet, vas, false);
    }

    ccu_status_t externalEventRelease(void* context, void* eventSet) noexcept override
    {
        return release(context, eventSet, true);
    }

    ccu_status_t externalXnRelease(void* context, void* varSet) noexcept override
    {
        return release(context, varSet, false);
    }

    ccu_status_t launch(
        void*, const ccu_kernel_descriptor_t*, uint32_t, void*, HcomCcuSchd, uint32_t, const uint64_t*, uint32_t,
        const ccu::runtime::BackendExternalArg*, uint32_t, const ccu_jit_action_t*, uint32_t,
        void** launchHandle) noexcept override
    {
        if (launchHandle)
            *launchHandle = nullptr;
        return CCU_STATUS_INVALID_ARGUMENT;
    }

    ccu::runtime::BackendSyncResult synchronize(void*, uint64_t, uint64_t) noexcept override
    {
        return {CCU_STATUS_SUCCESS, ccu::runtime::CCU_ABORT_NONE, true};
    }

    ccu_status_t launchDestroy(void*) noexcept override { return CCU_STATUS_SUCCESS; }

    uint32_t releasedEvents = 0;
    uint32_t releasedXns = 0;
    uint32_t contextReleasedEvents = 0;
    uint32_t contextReleasedXns = 0;
    uint32_t destroyedContexts = 0;
    uint32_t lastReservedDie = ccu::runtime::kDefaultCcuDieId;

private:
    ccu_status_t reserve(
        void* context, uint32_t dieId, uint32_t count, void** outputSet, uint64_t* vas, bool isEvent) noexcept
    {
        auto* fakeContext = static_cast<FakeContext*>(context);
        if (!fakeContext || count == 0 || !outputSet || *outputSet || !vas)
            return CCU_STATUS_INVALID_ARGUMENT;
        auto* created = new (std::nothrow) FakeSet;
        if (!created)
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        created->isEvent = isEvent;
        const uint64_t base = isEvent ? kCkeVaBase : kXnVaBase;
        try {
            created->vas.reserve(count);
            for (uint32_t index = 0; index < count; ++index)
                created->vas.push_back(base + index);
            fakeContext->sets.push_back(created);
        } catch (...) {
            delete created;
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        }
        std::copy(created->vas.begin(), created->vas.end(), vas);
        *outputSet = created;
        lastReservedDie = dieId;
        return CCU_STATUS_SUCCESS;
    }

    ccu_status_t release(void* context, void* resourceSet, bool isEvent) noexcept
    {
        auto* fakeContext = static_cast<FakeContext*>(context);
        auto* set = static_cast<FakeSet*>(resourceSet);
        if (!fakeContext || !set || set->isEvent != isEvent)
            return CCU_STATUS_INVALID_ARGUMENT;
        auto it = std::find(fakeContext->sets.begin(), fakeContext->sets.end(), set);
        if (it == fakeContext->sets.end())
            return CCU_STATUS_INVALID_ARGUMENT;
        fakeContext->sets.erase(it);
        if (isEvent)
            ++releasedEvents;
        else
            ++releasedXns;
        delete set;
        return CCU_STATUS_SUCCESS;
    }
};

// 用假 backend 检查 XN/CKE 数组值、VA 查询和 context 兜底释放。
bool runExternalResourceApiChecks(FakeBackend& backend)
{
    ccu::runtime::setBackendForTesting(&backend);
    uint64_t varValues[2] = {};
    if (ccu_reserve_external_var(kInstance, kNonDefaultDieId, 2, varValues) != CCU_STATUS_SUCCESS ||
        backend.lastReservedDie != kNonDefaultDieId)
        return false;
    uint64_t va = 0;
    if (ccu_get_external_var_va(varValues[0], &va) != CCU_STATUS_SUCCESS || va != kXnVaBase)
        return false;
    if (ccu_get_external_var_va(varValues[1], &va) != CCU_STATUS_SUCCESS || va != kXnVaBase + 1)
        return false;
    uint64_t eventValues[2] = {};
    if (ccu_reserve_external_event(kInstance, kNonDefaultDieId, 2, eventValues) != CCU_STATUS_SUCCESS ||
        backend.lastReservedDie != kNonDefaultDieId)
        return false;
    if (ccu_get_external_event_va(eventValues[0], &va) != CCU_STATUS_SUCCESS || va != kCkeVaBase)
        return false;
    if (ccu_get_external_event_va(eventValues[1], &va) != CCU_STATUS_SUCCESS || va != kCkeVaBase + 1)
        return false;
    uint64_t contextOwnedXn[1] = {};
    uint64_t contextOwnedCke[1] = {};
    if (ccu_reserve_external_var(kInstance, ccu::runtime::kDefaultCcuDieId, 1, contextOwnedXn) != CCU_STATUS_SUCCESS ||
        contextOwnedXn[0] == 0)
        return false;
    if (ccu_reserve_external_event(kInstance, ccu::runtime::kDefaultCcuDieId, 1, contextOwnedCke) != CCU_STATUS_SUCCESS)
        return false;

    int stream = 0;
    if (ccu_synchronize(kInstance, &stream, kSyncTimeoutMs) != CCU_STATUS_SUCCESS)
        return false;
    return backend.releasedEvents == 0 && backend.releasedXns == 0 && backend.contextReleasedEvents == 2 &&
           backend.contextReleasedXns == 2 && backend.destroyedContexts == 1;
}

} // namespace

// 返回码表示 external resource API 的整组检查是否通过。
int main()
{
    FakeBackend backend;
    return runExternalResourceApiChecks(backend) ? 0 : 1;
}
