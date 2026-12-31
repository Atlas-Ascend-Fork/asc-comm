/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// 直接编译被测实现以访问内部规则，不新增生产接口；底层AOT与资源接口由测试替身提供。
#include "ccu/experimental/ccu_runtime.cpp"
#include "ccu/experimental/ccu_runtime_backend.cpp"
#include "ccu/experimental/ccu_runtime_asccomm_backend.cpp"
#include <gtest/gtest.h>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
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

    ccu_status_t launchDestroy(void*) noexcept override
    {
        ++destroyedLaunches;
        return CCU_STATUS_SUCCESS;
    }

    uint32_t destroyedLaunches = 0;

    bool injectZeroVa = false;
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
        if (injectZeroVa)
            vas[count - 1] = 0;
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
    // 非法预约不能创建backend集合，也不能改写调用方已有输出。
    constexpr uint64_t invalidValue = UINT64_MAX;
    uint64_t sentinel = invalidValue;
    if (ccu_reserve_external_var(kInstance, kNonDefaultDieId, 0, &sentinel) != CCU_STATUS_INVALID_ARGUMENT ||
        ccu_reserve_external_event(kInstance, kNonDefaultDieId, 0, &sentinel) != CCU_STATUS_INVALID_ARGUMENT ||
        sentinel != invalidValue)
        return false;
    if (ccu_reserve_external_var(kInstance, kNonDefaultDieId, 1, nullptr) != CCU_STATUS_INVALID_ARGUMENT ||
        ccu_reserve_external_event(kInstance, kNonDefaultDieId, 1, nullptr) != CCU_STATUS_INVALID_ARGUMENT)
        return false;
    uint64_t invalidVa = invalidValue;
    if (ccu_get_external_var_va(0, &invalidVa) != CCU_STATUS_INVALID_ARGUMENT ||
        ccu_get_external_event_va(invalidValue, &invalidVa) != CCU_STATUS_INVALID_ARGUMENT || invalidVa != invalidValue)
        return false;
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
    // var/event类型不能交叉查询，空输出指针也必须拒绝。
    if (ccu_get_external_var_va(eventValues[0], &va) == CCU_STATUS_SUCCESS ||
        ccu_get_external_event_va(varValues[0], &va) == CCU_STATUS_SUCCESS ||
        ccu_get_external_var_va(varValues[0], nullptr) != CCU_STATUS_INVALID_ARGUMENT ||
        ccu_get_external_event_va(eventValues[0], nullptr) != CCU_STATUS_INVALID_ARGUMENT)
        return false;
    constexpr uint32_t multipleCount = 3;
    uint64_t multipleVars[multipleCount] = {};
    uint64_t multipleEvents[multipleCount] = {};
    if (ccu_reserve_external_var(kInstance, kNonDefaultDieId, multipleCount, multipleVars) != CCU_STATUS_SUCCESS ||
        ccu_reserve_external_event(kInstance, kNonDefaultDieId, multipleCount, multipleEvents) != CCU_STATUS_SUCCESS)
        return false;
    for (uint32_t index = 0; index < multipleCount; ++index) {
        if (ccu_get_external_var_va(multipleVars[index], &va) != CCU_STATUS_SUCCESS || va != kXnVaBase + index)
            return false;
        if (ccu_get_external_event_va(multipleEvents[index], &va) != CCU_STATUS_SUCCESS || va != kCkeVaBase + index)
            return false;
        if (multipleVars[index] == varValues[0] || multipleEvents[index] == eventValues[0])
            return false;
    }
    // backend已完成预约但返回无效VA时，facade必须归还集合，且不能输出半份句柄。
    backend.injectZeroVa = true;
    uint64_t failedValues[multipleCount] = {};
    if (ccu_reserve_external_var(kInstance, kNonDefaultDieId, multipleCount, failedValues) != CCU_STATUS_RUNTIME_ERROR)
        return false;
    if (ccu_reserve_external_event(kInstance, kNonDefaultDieId, multipleCount, failedValues) !=
        CCU_STATUS_RUNTIME_ERROR)
        return false;
    for (uint64_t value : failedValues)
        if (value != 0)
            return false;
    backend.injectZeroVa = false;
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
    return backend.releasedEvents == 1 && backend.releasedXns == 1 && backend.contextReleasedEvents == 3 &&
           backend.contextReleasedXns == 3 && backend.destroyedContexts == 1;
}

} // namespace

TEST(CcuRuntimeExternal, DiagnosticsRequireExactOne)
{
    auto check = [](const char* value, const char* expected) {
        SCOPED_TRACE(value ? value : "<unset>");
        EXPECT_EXIT(
            {
                constexpr const char* kName = "CCU_RUNTIME_DIAGNOSTICS";
                const int rc = value ? setenv(kName, value, 1) : unsetenv(kName);
                std::_Exit(rc == 0 && invalidObject("probe") == CCU_STATUS_INVALID_OBJECT ? 0 : 1);
            },
            ::testing::ExitedWithCode(0), expected);
    };
    check("1", "invalid object: probe");
    const char* disabled[] = {nullptr, "", "0", "false", "off", "true", "on", "2", "01", "1abc", "+1", " 1", "1 "};
    for (const char* value : disabled)
        check(value, "^$");
}

TEST(CcuRuntimeExternal, ReserveQueryAndRollback)
{
    FakeBackend backend;
    EXPECT_TRUE(runExternalResourceApiChecks(backend));
    ccu::runtime::setBackendForTesting(nullptr);
}

// 直接编译facade实现以检查内部绑定规则，不为测试新增生产接口。

TEST(CcuRuntimeExternal, CrossContextAndRepeatedBinding)
{
    ccu_context first{};
    ccu_context second{};
    constexpr uint64_t firstToken = 101;
    constexpr uint64_t secondToken = 102;
    uint64_t values[] = {firstToken, secondToken};
    int backendResource = 0;
    ccu_external_var_set variables{};
    variables.context = &first;
    variables.backendSet = &backendResource;
    variables.count = 2;
    variables.tokens = {firstToken, secondToken};
    first.externalXnSets.insert(&variables);
    ccu_external_arg_t argument{};
    argument.kind = CCU_EXTERNAL_ARG_VAR;
    argument.count = 2;
    argument.resource = values;
    std::vector<ccu::runtime::BackendExternalArg> converted;
    EXPECT_TRUE(buildBackendExternalArgs(&first, &argument, 1, converted) == CCU_STATUS_SUCCESS);
    EXPECT_TRUE(converted.size() == 1 && converted.front().set == &backendResource);
    // 同资源允许重复用于两个参数，不应产生新的预约。
    const ccu_external_arg_t repeated[] = {argument, argument};
    EXPECT_TRUE(buildBackendExternalArgs(&first, repeated, 2, converted) == CCU_STATUS_SUCCESS);
    EXPECT_TRUE(converted.size() == 2 && converted[0].set == converted[1].set);
    // 第二个context没有持有第一个的集合，即使值相同也不能跨实例绑定。
    EXPECT_TRUE(buildBackendExternalArgs(&second, &argument, 1, converted) == CCU_STATUS_INVALID_ARGUMENT);
    int secondBackendResource = 0;
    ccu_external_var_set ownVariables{};
    ownVariables.context = &second;
    ownVariables.backendSet = &secondBackendResource;
    ownVariables.count = 2;
    ownVariables.tokens = {201, 202};
    second.externalXnSets.insert(&ownVariables);
    uint64_t ownValues[] = {201, 202};
    auto ownArgument = argument;
    ownArgument.resource = ownValues;
    EXPECT_TRUE(buildBackendExternalArgs(&second, &ownArgument, 1, converted) == CCU_STATUS_SUCCESS);
    EXPECT_TRUE(converted.front().set == &secondBackendResource);
    for (uint32_t count : {0u, 1u, 3u}) {
        auto invalid = argument;
        invalid.count = count;
        EXPECT_TRUE(buildBackendExternalArgs(&first, &invalid, 1, converted) == CCU_STATUS_INVALID_ARGUMENT);
    }
    auto wrongKind = argument;
    wrongKind.kind = CCU_EXTERNAL_ARG_EVENT;
    EXPECT_TRUE(buildBackendExternalArgs(&first, &wrongKind, 1, converted) == CCU_STATUS_INVALID_ARGUMENT);
    auto reserved = argument;
    reserved.reserved[0] = 1;
    EXPECT_TRUE(buildBackendExternalArgs(&first, &reserved, 1, converted) == CCU_STATUS_INVALID_ARGUMENT);
    auto reordered = argument;
    uint64_t reversed[] = {secondToken, firstToken};
    reordered.resource = reversed;
    EXPECT_TRUE(buildBackendExternalArgs(&first, &reordered, 1, converted) == CCU_STATUS_INVALID_ARGUMENT);
    auto missing = argument;
    missing.resource = nullptr;
    EXPECT_TRUE(buildBackendExternalArgs(&first, &missing, 1, converted) == CCU_STATUS_INVALID_ARGUMENT);
}

// 复用现有FakeBackend，并直接测试facade真实的同步、launch销毁及context清理。

TEST(CcuRuntimeExternal, DestroyPendingLaunchAndResources)
{
    FakeBackend backend;
    auto* context = new ccu_context;
    context->backend = &backend;
    EXPECT_TRUE(
        backend.contextCreate(nullptr, &context->backendContext, &context->rank, &context->rankSize) ==
        CCU_STATUS_SUCCESS);
    uint64_t values[1] = {};
    ccu_external_var_set* variables = nullptr;
    EXPECT_TRUE(ccu_context_external_xn_va(context, 0, 1, &variables, values) == CCU_STATUS_SUCCESS);
    const uint64_t varToken = values[0];
    ccu_external_event_set* events = nullptr;
    EXPECT_TRUE(ccu_context_external_event_va(context, 0, 1, &events, values) == CCU_STATUS_SUCCESS);
    const uint64_t eventToken = values[0];
    auto* launch = new ccu_launch;
    launch->context = context;
    launch->kernel = new ccu_kernel;
    launch->kernel->context = context;
    launch->backendLaunch = &backend;
    context->pendingLaunch = launch;
    EXPECT_TRUE(ccu_context_destroy(&context) == CCU_STATUS_SUCCESS);
    EXPECT_TRUE(context == nullptr);
    EXPECT_TRUE(backend.destroyedLaunches == 1 && backend.destroyedContexts == 1);
    EXPECT_TRUE(backend.contextReleasedXns == 1 && backend.contextReleasedEvents == 1);
    uint64_t va = 0;
    EXPECT_TRUE(ccu_get_external_var_va(varToken, &va) == CCU_STATUS_INVALID_ARGUMENT);
    EXPECT_TRUE(ccu_get_external_event_va(eventToken, &va) == CCU_STATUS_INVALID_ARGUMENT);
    EXPECT_TRUE(ccu_context_destroy(&context) == CCU_STATUS_SUCCESS);
    EXPECT_TRUE(backend.destroyedContexts == 1);
}

// 直接检查原backend的转换函数，不修改生产可见性或新增辅助头文件。

TEST(CcuRuntimeExternal, ValidateDieAndOwner)
{
    using namespace ccu::runtime;
    HcommContext first{};
    HcommContext second{};
    constexpr uint32_t selectedDie = 1;
    constexpr uint32_t count = 2;
    ExternalXnSet variables{};
    variables.context = &first;
    variables.handle = 101;
    variables.count = count;
    variables.dieId = selectedDie;
    BackendExternalArg argument{};
    argument.kind = CCU_EXTERNAL_ARG_VAR;
    argument.count = count;
    argument.set = &variables;
    CcuAotExternalArg converted{};
    EXPECT_TRUE(convertExternalArgument(&first, selectedDie, argument, converted) == CCU_STATUS_SUCCESS);
    EXPECT_TRUE(converted.acquire_handle == variables.handle);
    EXPECT_TRUE(convertExternalArgument(&second, selectedDie, argument, converted) == CCU_STATUS_INVALID_ARGUMENT);
    EXPECT_TRUE(convertExternalArgument(&first, 0, argument, converted) == CCU_STATUS_INVALID_ARGUMENT);
    argument.count = 1;
    EXPECT_TRUE(convertExternalArgument(&first, selectedDie, argument, converted) == CCU_STATUS_INVALID_ARGUMENT);
    ExternalEventSet events{};
    events.context = &first;
    events.handle = 102;
    events.count = count;
    events.dieId = selectedDie;
    argument.kind = CCU_EXTERNAL_ARG_EVENT;
    argument.count = count;
    argument.set = &events;
    EXPECT_TRUE(convertExternalArgument(&first, selectedDie, argument, converted) == CCU_STATUS_SUCCESS);
    EXPECT_TRUE(convertExternalArgument(&first, 0, argument, converted) == CCU_STATUS_INVALID_ARGUMENT);
    EXPECT_TRUE(convertExternalArgument(&second, selectedDie, argument, converted) == CCU_STATUS_INVALID_ARGUMENT);
}

// 测试真实HcommBackend::launch缓存分支；只替换它调用的底层AOT注册和提交接口。

// 本组不访问设备资源管理器。未预期调用直接终止，避免替身默默掩盖错误路径。
namespace asc {
int32_t get_current_ccu_device_logic_id() { std::abort(); }
ccu_var_event_res_mgr& ccu_var_event_res_mgr::get_instance(int32_t) { std::abort(); }
ccu_result ccu_var_event_res_mgr::release_by_handle(uint64_t) { std::abort(); }
} // namespace asc
extern "C" {
ccu_result asccomm_ccu_variable_reserved(CcuInsHandle, uint8_t, uint32_t, ccu_variable_handle*) { std::abort(); }
ccu_result asccomm_ccu_event_reserved(CcuInsHandle, uint8_t, uint32_t, ccu_event_handle*) { std::abort(); }
ccu_result asccomm_ccu_variable_get_addr(ccu_variable_handle, uint32_t, uint64_t*) { std::abort(); }
ccu_result asccomm_ccu_event_get_addr(ccu_event_handle, uint32_t, uint64_t*) { std::abort(); }
}

static uint32_t registrations = 0;
static uint32_t submittedKernel = 0;
static uint32_t submitCalls = 0;
static CcuAotSyncResult nextSync{CCU_AOT_SUCCESS, CCU_AOT_ABORT_NONE, 0, 1};
static uint64_t submittedOrdinary = 0;
extern "C" {
CcuAotError ccu_aot_attach_current(CcuAotContext**, uint32_t*, uint32_t*) { return CCU_AOT_E_INIT; }
CcuAotError ccu_aot_bind_topology(CcuAotContext*, uint32_t, uint32_t) { return CCU_AOT_SUCCESS; }
CcuAotError ccu_aot_bind_instance(CcuAotContext*, uint32_t, uint64_t) { return CCU_AOT_SUCCESS; }
CcuAotError ccu_aot_bind_channels(CcuAotContext*, const uint64_t*, uint32_t, uint32_t* die)
{
    *die = 0;
    return CCU_AOT_SUCCESS;
}
CcuAotError ccu_aot_select_enabled_die(CcuAotContext*, uint32_t* die)
{
    *die = 0;
    return CCU_AOT_SUCCESS;
}
CcuAotError ccu_aot_unregister_kernel(CcuAotContext*, uint32_t) { return CCU_AOT_SUCCESS; }
CcuAotError ccu_aot_finalize(CcuAotContext*) { return CCU_AOT_SUCCESS; }
CcuAotError ccu_aot_register_kernel(
    CcuAotContext*, uint32_t, const CcuAotExternalArg*, uint32_t, const uint64_t*, uint32_t, const ccu_jit_action_t*,
    uint32_t, const ccu_elf_kernel_entry_t*, uint32_t, uint32_t* id)
{
    *id = ++registrations;
    return CCU_AOT_SUCCESS;
}
CcuAotError ccu_aot_launch_registered_on_stream(
    CcuAotContext*, uint32_t id, uint32_t, const uint64_t* args, uint32_t, const CcuAotExternalArg*, uint32_t, void*)
{
    ++submitCalls;
    submittedKernel = id;
    submittedOrdinary = args[1];
    return CCU_AOT_SUCCESS;
}
CcuAotError ccu_aot_sync_ex_on_stream(
    CcuAotContext*, uint32_t, void*, uint64_t, uint64_t, uint32_t, CcuAotSyncResult* result)
{
    *result = nextSync;
    nextSync = {CCU_AOT_SUCCESS, CCU_AOT_ABORT_NONE, 0, 1};
    return result->status;
}
}

TEST(CcuRuntimeExternal, RetrySyncPreparationWithoutPoisoningOrReplay)
{
    using namespace ccu::runtime;
    HcommBackend backend;
    ccu_context context{};
    context.backend = &backend;
    HcommLaunch active{};
    HcommContext owner{};
    active.context = &owner;
    ccu_launch launch{};
    launch.context = &context;
    launch.backendLaunch = &active;
    context.pendingLaunch = &launch;
    const auto before = submitCalls;
    nextSync = {CCU_AOT_E_INIT, CCU_AOT_ABORT_NONE, 7104, 0};
    EXPECT_EQ(synchronizeLocked(&launch, 100), CCU_STATUS_RUNTIME_ERROR);
    EXPECT_FALSE(context.poisoned);
    EXPECT_FALSE(launch.terminal);
    EXPECT_EQ(context.pendingLaunch, &launch);
    EXPECT_EQ(synchronizeLocked(&launch, 100), CCU_STATUS_SUCCESS);
    EXPECT_TRUE(launch.terminal);
    EXPECT_FALSE(context.poisoned);
    EXPECT_EQ(submitCalls, before);
}

TEST(CcuRuntimeExternal, PreparationFailureCannotDowngradeDeviceRecovery)
{
    using namespace ccu::runtime;
    HcommBackend backend;
    HcommLaunch active{};
    HcommContext owner{};
    active.context = &owner;
    nextSync = {CCU_AOT_E_LAUNCH, CCU_AOT_ABORT_DEVICE, 1, 0};
    EXPECT_EQ(backend.synchronize(&active, 100, 100).status, CCU_STATUS_RECOVERY_FAILED);
    nextSync = {CCU_AOT_E_INIT, CCU_AOT_ABORT_NONE, 7104, 0};
    const auto result = backend.synchronize(&active, 100, 100);
    EXPECT_FALSE(result.terminal);
    EXPECT_EQ(result.status, CCU_STATUS_RECOVERY_FAILED);
    EXPECT_EQ(result.abortAction, CCU_ABORT_DEVICE);
    EXPECT_TRUE(active.recoveryPending);
}

TEST(CcuRuntimeExternal, CacheValuesAndInstanceIsolation)
{
    using namespace ccu::runtime;
    HcommBackend backend;
    HcommContext first{};
    HcommContext second{};
    first.instance = 1;
    second.instance = 2;
    const uint8_t payload[] = {0};
    ccu_image_descriptor_t image{};
    ccu_elf_kernel_entry_t entry{};
    ccu_kernel_descriptor_t descriptor{};
    descriptor.image = &image;
    descriptor.jit_plans = &entry;
    descriptor.jit_plan_count = 1;
    descriptor.descriptor_flags = CCU_KERNEL_DESCRIPTOR_FLAG_JIT_PLAN | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_KERNEL_DATA |
                                  CCU_KERNEL_DESCRIPTOR_FLAG_DIE_KERNEL_DATA | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_RESOURCES;
    HcomCcuSchd schedule{};
    schedule.cacheTag = 7;
    int stream = 0;
    ccu_jit_action_t action{};
    auto run = [&](HcommContext& context, uint64_t jitValue, uint64_t ordinary) {
        const uint64_t args[] = {jitValue, ordinary};
        void* launch = nullptr;
        EXPECT_TRUE(
            backend.launch(&context, &descriptor, 0, &stream, schedule, 0, args, 2, nullptr, 0, &action, 1, &launch) ==
            CCU_STATUS_SUCCESS);
        EXPECT_TRUE(submittedOrdinary == ordinary);
        EXPECT_TRUE(backend.synchronize(launch, 1, 1).terminal);
        EXPECT_TRUE(backend.launchDestroy(launch) == CCU_STATUS_SUCCESS);
    };
    run(first, 12, 100);
    const uint32_t versionA = submittedKernel;
    run(first, 28, 200);
    EXPECT_TRUE(submittedKernel != versionA && registrations == 2);
    run(first, 12, 300);
    EXPECT_TRUE(submittedKernel == versionA && registrations == 2);
    run(second, 12, 400);
    EXPECT_TRUE(submittedKernel != versionA && registrations == 3);
    // 同context复用tag但换kernel身份应拒绝，不能误用原缓存。
    auto otherDescriptor = descriptor;
    ccu_image_descriptor_t otherImage = image;
    const uint8_t otherPayload[] = {1};
    otherDescriptor.image = &otherImage;
    ccu_elf_kernel_entry_t otherEntry = entry;
    otherDescriptor.jit_plans = &otherEntry;
    const uint64_t args[] = {12, 500};
    void* launch = nullptr;
    EXPECT_TRUE(
        backend.launch(&first, &otherDescriptor, 0, &stream, schedule, 0, args, 2, nullptr, 0, &action, 1, &launch) ==
        CCU_STATUS_INVALID_ARGUMENT);
    EXPECT_TRUE(registrations == 3 && launch == nullptr);
}

// 直接用ELF代码、metadata及资源节完成descriptor校验。
TEST(CcuRuntimeExternal, ElfDescriptorWithoutPayload)
{
    namespace resource = ccu::experimental::detail::resource_detail;
    namespace metadata = ccu::experimental::detail::ccuElfMetadataDetail;
    using ccu::experimental::detail::write16;
    auto write32 = [](uint8_t* output, uint32_t value) {
        for (size_t byte = 0; byte < sizeof(value); ++byte)
            output[byte] = static_cast<uint8_t>(value >> (byte * CHAR_BIT));
    };
    std::vector<uint8_t> resources(resource::kHeaderSize + 1, 0);
    write32(resources.data() + resource::Version * resource::kWordSize, resource::kVersion);
    write32(resources.data() + resource::NameSize * resource::kWordSize, 1);
    write32(resources.data() + resource::RelocationSize * resource::kWordSize, resource::kRecordSize);
    resources.back() = 'k';
    std::vector<uint8_t> metadataBytes;
    auto appendMetadata = [&](uint16_t type, uint32_t value) {
        const size_t offset = metadataBytes.size();
        metadataBytes.resize(offset + metadata::kTlvHeaderSize + metadata::kU32Size);
        write16(metadataBytes.data() + offset, type);
        write16(metadataBytes.data() + offset + sizeof(type), metadata::kU32Size);
        write32(metadataBytes.data() + offset + metadata::kTlvHeaderSize, value);
    };
    appendMetadata(metadata::kKernelType, metadata::kCcuKernelType);
    appendMetadata(metadata::kInstructionCount, 1);
    appendMetadata(metadata::kMissionStart, 0);
    appendMetadata(metadata::kMissionCount, 1);
    appendMetadata(metadata::kMaxArgs, 0);
    std::vector<uint8_t> plan(ccu::experimental::detail::kJitPlanHeaderSize, 0);
    std::copy(
        std::begin(ccu::experimental::detail::kJitPlanMagic), std::end(ccu::experimental::detail::kJitPlanMagic),
        plan.begin());
    constexpr size_t versionOffset = 8;
    constexpr size_t recordSizeOffset = 20;
    write32(plan.data() + versionOffset, ccu::experimental::detail::kJitPlanVersion);
    write32(plan.data() + recordSizeOffset, ccu::experimental::detail::kJitPlanRecordSize);
    uint8_t instructions[resource::kInstructionBytes] = {};
    ccu_elf_kernel_entry_t entries[2] = {};
    for (uint32_t die = 0; die < 2; ++die) {
        auto& entry = entries[die];
        entry.plan = plan.data();
        entry.plan_size = plan.size();
        entry.instructions = instructions;
        entry.instruction_size = sizeof(instructions);
        entry.metadata = metadataBytes.data();
        entry.metadata_size = metadataBytes.size();
        entry.die_id = die;
        entry.resources = resources.data();
        entry.resources_size = resources.size();
    }
    ccu_image_descriptor_t image{};
    image.target = "dav-3510";
    const uint32_t kernelIndex = 0;
    ccu_kernel_descriptor_t descriptor{};
    descriptor.image = &image;
    descriptor.communicator_size = 1;
    descriptor.kernel_indices = &kernelIndex;
    descriptor.descriptor_flags = kDescriptorElfDieJitFlags;
    descriptor.jit_plans = entries;
    descriptor.jit_plan_count = 2;
    std::unique_ptr<OwnedDescriptor> owned;
    EXPECT_EQ(copyAndValidateDescriptor(&descriptor, 0, 1, 0, owned), CCU_STATUS_SUCCESS);
    ASSERT_TRUE(owned);
    EXPECT_STREQ(owned->image.target, "dav-3510");
    --entries[0].resources_size;
    EXPECT_EQ(copyAndValidateDescriptor(&descriptor, 0, 1, 0, owned), CCU_STATUS_INVALID_OBJECT);
    ++entries[0].resources_size;
    write32(resources.data() + resource::RelocationCount * resource::kWordSize, UINT32_MAX);
    EXPECT_EQ(copyAndValidateDescriptor(&descriptor, 0, 1, 0, owned), CCU_STATUS_INVALID_OBJECT);
}

int main(int argc, char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
