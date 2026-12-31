/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_runtime_asccomm_backend.h"

#include "ccu_aot_adapter.h"
#include "ccu_aot_log.h"
#include "ccu/experimental/ccu_resource_api.h"
#include "ccu_runtime_external.h"

#include "ccu_api/common/ccu_device_context.h"
#include "ccu_api/resource/common/ccu_var_event_res_mgr.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <new>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace ccu::runtime {
namespace {

struct HcommContext;

struct ExternalEventSet {
    HcommContext* context = nullptr;
    uint64_t handle = 0;
    uint32_t count = 0;
    uint32_t dieId = 0;
    int32_t deviceLogicId = -1;
};

struct ExternalXnSet {
    HcommContext* context = nullptr;
    uint64_t handle = 0;
    uint32_t count = 0;
    uint32_t dieId = 0;
    int32_t deviceLogicId = -1;
};

struct HcommLaunch {
    HcommContext* context = nullptr;
    uint32_t kernelId = UINT32_MAX;
    bool cachedKernel = false;
    void* stream = nullptr;
    bool submitFailed = false;
    bool terminal = false;
    bool recoveryPending = false;
    uint32_t recoveryRuntimeCode = 0;
    BackendSyncResult result{};
};

struct HcommContext {
    CcuAotContext* runtime = nullptr;
    ccu_instance_t instance = 0;
    HcommLaunch* activeLaunch = nullptr;
    uint32_t rank = 0;
    uint32_t rankSize = 1;
    bool channelsBound = false;
    std::vector<uint64_t> boundChannels;
    struct CachedKernel {
        const void* kernelDataTable = nullptr;
        uint32_t kernelDataCount = 0;
        uint32_t descriptorFlags = 0;
        uint32_t kernelIndex = UINT32_MAX;
        uint32_t rank = 0;
        uint32_t rankSize = 0;
        uint32_t dieId = 0;
        std::vector<uint64_t> channels;
        std::vector<void*> externalSets;
        std::vector<uint64_t> jitValues;
        uint32_t kernelId = UINT32_MAX;
    };
    std::unordered_multimap<uint64_t, CachedKernel> kernelCache;
    std::vector<ExternalEventSet*> externalEventSets;
    std::vector<ExternalXnSet*> externalXnSets;
};

ccu_status_t mapResourceError(ccu_result result)
{
    if (result == ccu_result::CCU_SUCCESS)
        return CCU_STATUS_SUCCESS;
    if (result == ccu_result::CCU_E_UNAVAIL)
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    if (result == ccu_result::CCU_E_PARA || result == ccu_result::CCU_E_PTR || result == ccu_result::CCU_E_NOT_FOUND)
        return CCU_STATUS_INVALID_ARGUMENT;
    return CCU_STATUS_RUNTIME_ERROR;
}

void rollbackExternalReservation(int32_t deviceLogicId, uint64_t handle)
{
    if (deviceLogicId < 0 || handle == 0)
        return;
    (void)asc::ccu_var_event_res_mgr::get_instance(deviceLogicId).release_by_handle(handle);
}

std::vector<void*> externalSetIdentities(const BackendExternalArg* arguments, uint32_t count)
{
    std::vector<void*> identities;
    identities.reserve(count);
    for (uint32_t index = 0; index < count; ++index)
        identities.push_back(arguments[index].set);
    return identities;
}

ccu_status_t mapCoreError(CcuAotError error)
{
    switch (error) {
        case CCU_AOT_SUCCESS:
            return CCU_STATUS_SUCCESS;
        case CCU_AOT_E_PARAM:
            return CCU_STATUS_INVALID_ARGUMENT;
        case CCU_AOT_E_REGISTER:
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        case CCU_AOT_E_INIT:
        case CCU_AOT_E_LAUNCH:
        case CCU_AOT_E_NOT_SUBMITTED:
            return CCU_STATUS_RUNTIME_ERROR;
    }
    return CCU_STATUS_RUNTIME_ERROR;
}

// 释放集合前先注销引用它的缓存 kernel，防止后续命中缓存时复用过期物理资源。
ccu_status_t unregisterCachedKernelsUsing(HcommContext* context, void* externalSet)
{
    for (auto it = context->kernelCache.begin(); it != context->kernelCache.end();) {
        const auto& sets = it->second.externalSets;
        if (std::find(sets.begin(), sets.end(), externalSet) == sets.end()) {
            ++it;
            continue;
        }
        const CcuAotError error = ccu_aot_unregister_kernel(context->runtime, it->second.kernelId);
        if (error != CCU_AOT_SUCCESS)
            return mapCoreError(error);
        it = context->kernelCache.erase(it);
    }
    return CCU_STATUS_SUCCESS;
}

// 在进入 HComm 注册路径前检查 launch 必需指针、参数数组和单 mission 状态。
ccu_status_t validateLaunchArguments(
    HcommContext* context, const ccu_kernel_descriptor_t* descriptor, uint32_t kernelIndex, void* stream,
    void** launchHandle, const uint64_t* arguments, uint32_t argumentCount, const BackendExternalArg* externalArguments,
    uint32_t externalArgumentCount)
{
    if (!context || !descriptor || !descriptor->image || kernelIndex == UINT32_MAX || !stream || !launchHandle ||
        *launchHandle || (argumentCount != 0 && !arguments) || (externalArgumentCount != 0 && !externalArguments))
        return CCU_STATUS_INVALID_ARGUMENT;
    if (context->activeLaunch)
        return CCU_STATUS_BUSY;
    return CCU_STATUS_SUCCESS;
}

// 绑定调用方的 channel；后续 external 资源必须与这些 channel 所属 die 一致。
ccu_status_t bindLaunchChannels(HcommContext* context, HcomCcuSchd schd, uint32_t* dieId)
{
    if (!dieId)
        return CCU_STATUS_INVALID_ARGUMENT;
    if (schd.channelSize != 0 && !schd.channelList)
        return CCU_STATUS_INVALID_ARGUMENT;
    if (schd.channelSize > UINT32_MAX)
        return CCU_STATUS_INVALID_ARGUMENT;

    std::vector<uint64_t> channels;
    if (schd.channelList) {
        const auto* channelList = static_cast<const uint64_t*>(schd.channelList);
        channels.assign(channelList, channelList + schd.channelSize);
        for (uint64_t channel : channels)
            if (channel == 0)
                return CCU_STATUS_INVALID_ARGUMENT;
    }
    if (context->channelsBound && context->boundChannels != channels)
        return CCU_STATUS_INVALID_ARGUMENT;
    if (channels.empty()) {
        const CcuAotError selectError = ccu_aot_select_enabled_die(context->runtime, dieId);
        return mapCoreError(selectError);
    }

    const CcuAotError bindError =
        ccu_aot_bind_channels(context->runtime, channels.data(), static_cast<uint32_t>(channels.size()), dieId);
    const ccu_status_t status = mapCoreError(bindError);
    if (status != CCU_STATUS_SUCCESS) {
        CCU_AOT_LOGE(
            "caller channel binding failed rank=%u rankSize=%u channelCount=%zu aotRc=%d status=%d\n", context->rank,
            context->rankSize, channels.size(), static_cast<int>(bindError), static_cast<int>(status));
    }
    if (status == CCU_STATUS_SUCCESS) {
        context->boundChannels = std::move(channels);
        context->channelsBound = true;
    }
    return status;
}

std::vector<uint64_t> collectTaskArguments(const uint64_t* arguments, uint32_t argumentCount)
{
    std::vector<uint64_t> taskArguments;
    taskArguments.reserve(argumentCount);
    for (uint32_t index = 0; index < argumentCount; ++index)
        taskArguments.push_back(arguments[index]);
    return taskArguments;
}

ccu_status_t convertExternalArgument(
    HcommContext* context, uint32_t dieId, const BackendExternalArg& arg, CcuAotExternalArg& converted)
{
    // launch 传入的是集合句柄；验证其 context、kind、数量和 die 后才提取底层资源句柄。
    if (arg.count == 0 || !arg.set)
        return CCU_STATUS_INVALID_ARGUMENT;

    converted.kind = arg.kind;
    converted.count = arg.count;
    if (arg.kind == CCU_EXTERNAL_ARG_EVENT) {
        auto* set = static_cast<ExternalEventSet*>(arg.set);
        if (!set || set->context != context || set->count != arg.count) {
            CCU_AOT_LOGE("external CKE set validation failed launchDie=%u count=%u\n", dieId, arg.count);
            return CCU_STATUS_INVALID_ARGUMENT;
        }
        if (set->dieId != dieId) {
            CCU_AOT_LOGE("external CKE set die mismatch reservedDie=%u launchDie=%u\n", set->dieId, dieId);
            return CCU_STATUS_INVALID_ARGUMENT;
        }
        converted.acquire_handle = set->handle;
        return CCU_STATUS_SUCCESS;
    }

    if (arg.kind == CCU_EXTERNAL_ARG_VAR) {
        auto* set = static_cast<ExternalXnSet*>(arg.set);
        if (!set || set->context != context || set->count != arg.count) {
            CCU_AOT_LOGE("external XN set validation failed launchDie=%u count=%u\n", dieId, arg.count);
            return CCU_STATUS_INVALID_ARGUMENT;
        }
        if (set->dieId != dieId) {
            CCU_AOT_LOGE("external XN set die mismatch reservedDie=%u launchDie=%u\n", set->dieId, dieId);
            return CCU_STATUS_INVALID_ARGUMENT;
        }
        converted.acquire_handle = set->handle;
        return CCU_STATUS_SUCCESS;
    }
    return CCU_STATUS_INVALID_ARGUMENT;
}

// 将每个 runtime 集合句柄转换为 AOT adapter 使用的参数，并逐项校验 die 与资源数量。
ccu_status_t convertExternalArguments(
    HcommContext* context, uint32_t dieId, const BackendExternalArg* arguments, uint32_t argumentCount,
    std::vector<CcuAotExternalArg>& converted)
{
    converted.reserve(argumentCount);
    for (uint32_t index = 0; index < argumentCount; ++index) {
        CcuAotExternalArg aotArgument{};
        const ccu_status_t status = convertExternalArgument(context, dieId, arguments[index], aotArgument);
        if (status != CCU_STATUS_SUCCESS)
            return status;
        converted.push_back(aotArgument);
    }
    return CCU_STATUS_SUCCESS;
}

// 从 Host ELF descriptor 中选出当前 kernel/die 的数据，应用资源 relocation 并注册 kernel。
ccu_status_t registerKernel(
    HcommContext* context, const ccu_kernel_descriptor_t* descriptor, uint32_t kernelIndex,
    const std::vector<CcuAotExternalArg>& externalArguments, const std::vector<uint64_t>& taskArguments,
    const std::vector<ccu_jit_action_t>& jitActions, uint32_t dieId, uint32_t& kernelId)
{
    ccu_elf_kernel_entry_t selectedElfKernel{};
    const ccu_elf_kernel_entry_t* elfKernel = nullptr;
    constexpr uint32_t elfDieFlags = CCU_KERNEL_DESCRIPTOR_FLAG_JIT_PLAN | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_KERNEL_DATA |
                                     CCU_KERNEL_DESCRIPTOR_FLAG_DIE_KERNEL_DATA |
                                     CCU_KERNEL_DESCRIPTOR_FLAG_ELF_RESOURCES;
    if (descriptor->descriptor_flags != elfDieFlags)
        return CCU_STATUS_INVALID_OBJECT;
    if (dieId > 1)
        return CCU_STATUS_INVALID_ARGUMENT;

    const auto* entries = static_cast<const ccu_elf_kernel_entry_t*>(descriptor->jit_plans);
    for (uint32_t index = 0; index < descriptor->jit_plan_count; ++index) {
        const ccu_elf_kernel_entry_t& candidate = entries[index];
        if (candidate.kernel_index == kernelIndex && candidate.die_id == dieId) {
            selectedElfKernel = candidate;
            elfKernel = &selectedElfKernel;
            break;
        }
    }
    if (!elfKernel)
        return CCU_STATUS_INVALID_OBJECT;
    CcuAotError error = ccu_aot_register_kernel(
        context->runtime, kernelIndex, externalArguments.empty() ? nullptr : externalArguments.data(),
        static_cast<uint32_t>(externalArguments.size()), taskArguments.empty() ? nullptr : taskArguments.data(),
        static_cast<uint32_t>(taskArguments.size()), jitActions.empty() ? nullptr : jitActions.data(),
        static_cast<uint32_t>(jitActions.size()), elfKernel, dieId, &kernelId);
    return mapCoreError(error);
}

// 提交已注册 kernel；若提交尚未发生就失败，立即注销本次新建的注册记录。
ccu_status_t submitRegisteredKernel(
    HcommContext* context, uint32_t kernelId, const std::vector<uint64_t>& taskArguments, uint32_t argumentCount,
    const std::vector<CcuAotExternalArg>& externalArguments, void* stream, bool cachedKernel, bool& submitFailed)
{
    CcuAotError error = ccu_aot_launch_registered_on_stream(
        context->runtime, kernelId, 0, taskArguments.empty() ? nullptr : taskArguments.data(), argumentCount,
        externalArguments.empty() ? nullptr : externalArguments.data(), static_cast<uint32_t>(externalArguments.size()),
        stream);
    if (error == CCU_AOT_E_NOT_SUBMITTED) {
        if (!cachedKernel) {
            CcuAotError releaseError = ccu_aot_unregister_kernel(context->runtime, kernelId);
            if (releaseError != CCU_AOT_SUCCESS)
                return mapCoreError(releaseError);
        }
        return mapCoreError(error);
    }
    submitFailed = error != CCU_AOT_SUCCESS;
    return CCU_STATUS_SUCCESS;
}

class HcommBackend final : public Backend {
public:
    ccu_status_t contextCreate(void* communicator, void** context, uint32_t* rank, uint32_t* rankSize) noexcept override
    {
        (void)communicator;
        if (!context || !rank || !rankSize || *context)
            return CCU_STATUS_INVALID_ARGUMENT;
        try {
            auto created = std::make_unique<HcommContext>();
            CcuAotError error = ccu_aot_attach_current(&created->runtime, rank, rankSize);
            if (error != CCU_AOT_SUCCESS) {
                CCU_AOT_LOGE(
                    "context create attach failed: error=%d communicator=%p\n", static_cast<int>(error), communicator);
                return mapCoreError(error);
            }
            *context = created.release();
            return CCU_STATUS_SUCCESS;
        } catch (const std::bad_alloc&) {
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        } catch (...) {
            return CCU_STATUS_RUNTIME_ERROR;
        }
    }

    // 先注销缓存 kernel，再释放 context 持有的外部资源，最后 finalize AOT adapter。
    ccu_status_t contextDestroy(void* context) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        if (!hcommContext || hcommContext->activeLaunch)
            return hcommContext ? CCU_STATUS_BUSY : CCU_STATUS_INVALID_ARGUMENT;

        for (auto it = hcommContext->kernelCache.begin(); it != hcommContext->kernelCache.end();) {
            const CcuAotError error = ccu_aot_unregister_kernel(hcommContext->runtime, it->second.kernelId);
            if (error != CCU_AOT_SUCCESS)
                return mapCoreError(error);
            it = hcommContext->kernelCache.erase(it);
        }

        // 销毁 Context 时，调用线程可能已经切换到其他设备。
        // 释放外部资源前，需确认当前设备与资源所属设备一致。
        const bool hasExternal = !hcommContext->externalEventSets.empty() || !hcommContext->externalXnSets.empty();
        const int32_t device = hasExternal ? asc::get_current_ccu_device_logic_id() : -1;
        while (!hcommContext->externalEventSets.empty()) {
            ExternalEventSet* set = hcommContext->externalEventSets.back();
            if (device != set->deviceLogicId)
                return CCU_STATUS_RUNTIME_ERROR;
            const ccu_result result =
                asc::ccu_var_event_res_mgr::get_instance(set->deviceLogicId).release_by_handle(set->handle);
            if (result != ccu_result::CCU_SUCCESS)
                return mapResourceError(result);
            hcommContext->externalEventSets.pop_back();
            delete set;
        }
        while (!hcommContext->externalXnSets.empty()) {
            ExternalXnSet* set = hcommContext->externalXnSets.back();
            if (device != set->deviceLogicId)
                return CCU_STATUS_RUNTIME_ERROR;
            const ccu_result result =
                asc::ccu_var_event_res_mgr::get_instance(set->deviceLogicId).release_by_handle(set->handle);
            if (result != ccu_result::CCU_SUCCESS)
                return mapResourceError(result);
            hcommContext->externalXnSets.pop_back();
            delete set;
        }

        CcuAotError error = ccu_aot_finalize(hcommContext->runtime);
        if (error != CCU_AOT_SUCCESS)
            return mapCoreError(error);
        delete hcommContext;
        return CCU_STATUS_SUCCESS;
    }

    ccu_status_t bindInstance(void* context, ccu_instance_t instance) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        if (!hcommContext || instance == 0)
            return CCU_STATUS_INVALID_ARGUMENT;
        const ccu_status_t status =
            mapCoreError(ccu_aot_bind_instance(hcommContext->runtime, 0, static_cast<uint64_t>(instance)));
        if (status == CCU_STATUS_SUCCESS)
            hcommContext->instance = instance;
        return status;
    }

    // 从 HComm 申请指定 die 的 CKE，并把句柄、die 和每项 VA 一起登记到 context。
    ccu_status_t externalEventVa(
        void* context, uint32_t dieId, uint32_t count, void** eventSet, uint64_t* vas) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        if (!hcommContext || hcommContext->instance == 0 || dieId > UINT8_MAX || count == 0 || !eventSet || *eventSet ||
            !vas)
            return CCU_STATUS_INVALID_ARGUMENT;

        const int32_t deviceLogicId = asc::get_current_ccu_device_logic_id();
        if (deviceLogicId < 0)
            return CCU_STATUS_RUNTIME_ERROR;

        ccu_event_handle handle = 0;
        ccu_result result = asccomm_ccu_event_reserved(
            static_cast<CcuInsHandle>(hcommContext->instance), static_cast<uint8_t>(dieId), count, &handle);
        if (result != ccu_result::CCU_SUCCESS)
            return mapResourceError(result);

        std::vector<uint64_t> allocatedVas;
        try {
            allocatedVas.resize(count);
            for (uint32_t index = 0; index < count; ++index) {
                result = asccomm_ccu_event_get_addr(handle, index, &allocatedVas[index]);
                if (result != ccu_result::CCU_SUCCESS || allocatedVas[index] == 0) {
                    rollbackExternalReservation(deviceLogicId, handle);
                    return result == ccu_result::CCU_SUCCESS ? CCU_STATUS_RUNTIME_ERROR : mapResourceError(result);
                }
            }
            auto* created = new (std::nothrow) ExternalEventSet;
            if (!created) {
                rollbackExternalReservation(deviceLogicId, handle);
                return CCU_STATUS_RESOURCE_EXHAUSTED;
            }
            created->context = hcommContext;
            created->handle = handle;
            created->count = count;
            created->dieId = dieId;
            created->deviceLogicId = deviceLogicId;
            try {
                hcommContext->externalEventSets.push_back(created);
            } catch (...) {
                delete created;
                rollbackExternalReservation(deviceLogicId, handle);
                return CCU_STATUS_RESOURCE_EXHAUSTED;
            }
            std::copy(allocatedVas.begin(), allocatedVas.end(), vas);
            *eventSet = created;
            return CCU_STATUS_SUCCESS;
        } catch (const std::bad_alloc&) {
            rollbackExternalReservation(deviceLogicId, handle);
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        } catch (...) {
            rollbackExternalReservation(deviceLogicId, handle);
            return CCU_STATUS_RUNTIME_ERROR;
        }
    }

    // 从 HComm 申请指定 die 的 XN；部分 VA 查询或句柄登记失败时立即回滚申请。
    ccu_status_t externalXnVa(
        void* context, uint32_t dieId, uint32_t count, void** varSet, uint64_t* vas) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        if (!hcommContext || hcommContext->instance == 0 || dieId > UINT8_MAX || count == 0 || !varSet || *varSet ||
            !vas)
            return CCU_STATUS_INVALID_ARGUMENT;

        const int32_t deviceLogicId = asc::get_current_ccu_device_logic_id();
        if (deviceLogicId < 0)
            return CCU_STATUS_RUNTIME_ERROR;

        ccu_variable_handle handle = 0;
        ccu_result result = asccomm_ccu_variable_reserved(
            static_cast<CcuInsHandle>(hcommContext->instance), static_cast<uint8_t>(dieId), count, &handle);
        if (result != ccu_result::CCU_SUCCESS)
            return mapResourceError(result);

        std::vector<uint64_t> allocatedVas;
        try {
            allocatedVas.resize(count);
            for (uint32_t index = 0; index < count; ++index) {
                result = asccomm_ccu_variable_get_addr(handle, index, &allocatedVas[index]);
                if (result != ccu_result::CCU_SUCCESS || allocatedVas[index] == 0) {
                    rollbackExternalReservation(deviceLogicId, handle);
                    return result == ccu_result::CCU_SUCCESS ? CCU_STATUS_RUNTIME_ERROR : mapResourceError(result);
                }
            }
            auto* created = new (std::nothrow) ExternalXnSet;
            if (!created) {
                rollbackExternalReservation(deviceLogicId, handle);
                return CCU_STATUS_RESOURCE_EXHAUSTED;
            }
            created->context = hcommContext;
            created->handle = handle;
            created->count = count;
            created->dieId = dieId;
            created->deviceLogicId = deviceLogicId;
            try {
                hcommContext->externalXnSets.push_back(created);
            } catch (...) {
                delete created;
                rollbackExternalReservation(deviceLogicId, handle);
                return CCU_STATUS_RESOURCE_EXHAUSTED;
            }
            std::copy(allocatedVas.begin(), allocatedVas.end(), vas);
            *varSet = created;
            return CCU_STATUS_SUCCESS;
        } catch (const std::bad_alloc&) {
            rollbackExternalReservation(deviceLogicId, handle);
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        } catch (...) {
            rollbackExternalReservation(deviceLogicId, handle);
            return CCU_STATUS_RUNTIME_ERROR;
        }
    }

    // 资源释放前先注销引用该集合的缓存 kernel，避免缓存指令继续使用旧物理 ID。
    ccu_status_t externalEventRelease(void* context, void* eventSet) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        auto* set = static_cast<ExternalEventSet*>(eventSet);
        if (!hcommContext || !set || set->context != hcommContext)
            return CCU_STATUS_INVALID_ARGUMENT;
        auto it = std::find(hcommContext->externalEventSets.begin(), hcommContext->externalEventSets.end(), set);
        if (it == hcommContext->externalEventSets.end())
            return CCU_STATUS_INVALID_ARGUMENT;

        const ccu_status_t cacheStatus = unregisterCachedKernelsUsing(hcommContext, set);
        if (cacheStatus != CCU_STATUS_SUCCESS)
            return cacheStatus;
        const ccu_result result =
            asc::ccu_var_event_res_mgr::get_instance(set->deviceLogicId).release_by_handle(set->handle);
        if (result != ccu_result::CCU_SUCCESS)
            return mapResourceError(result);
        hcommContext->externalEventSets.erase(it);
        delete set;
        return CCU_STATUS_SUCCESS;
    }

    // XN 释放与 CKE 一样需要先清除引用该集合的缓存 kernel。
    ccu_status_t externalXnRelease(void* context, void* varSet) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        auto* set = static_cast<ExternalXnSet*>(varSet);
        if (!hcommContext || !set || set->context != hcommContext)
            return CCU_STATUS_INVALID_ARGUMENT;
        auto it = std::find(hcommContext->externalXnSets.begin(), hcommContext->externalXnSets.end(), set);
        if (it == hcommContext->externalXnSets.end())
            return CCU_STATUS_INVALID_ARGUMENT;

        const ccu_status_t cacheStatus = unregisterCachedKernelsUsing(hcommContext, set);
        if (cacheStatus != CCU_STATUS_SUCCESS)
            return cacheStatus;
        const ccu_result result =
            asc::ccu_var_event_res_mgr::get_instance(set->deviceLogicId).release_by_handle(set->handle);
        if (result != ccu_result::CCU_SUCCESS)
            return mapResourceError(result);
        hcommContext->externalXnSets.erase(it);
        delete set;
        return CCU_STATUS_SUCCESS;
    }

    ccu_status_t selectDie(void* context, HcomCcuSchd schd, uint32_t* dieId) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        if (!hcommContext || !dieId)
            return CCU_STATUS_INVALID_ARGUMENT;
        if (schd.rankSize != 0) {
            if (schd.rankId >= schd.rankSize)
                return CCU_STATUS_INVALID_ARGUMENT;
            hcommContext->rank = schd.rankId;
            hcommContext->rankSize = schd.rankSize;
        } else if (schd.rankId != 0) {
            if (schd.rankId >= hcommContext->rankSize)
                return CCU_STATUS_INVALID_ARGUMENT;
            hcommContext->rank = schd.rankId;
        }
        const CcuAotError topologyError =
            ccu_aot_bind_topology(hcommContext->runtime, hcommContext->rank, hcommContext->rankSize);
        if (topologyError != CCU_AOT_SUCCESS)
            return mapCoreError(topologyError);
        return bindLaunchChannels(hcommContext, schd, dieId);
    }

    ccu_status_t launch(
        void* context, const ccu_kernel_descriptor_t* descriptor, uint32_t kernelIndex, void* stream, HcomCcuSchd schd,
        uint32_t dieId, const uint64_t* arguments, uint32_t argumentCount, const BackendExternalArg* externalArguments,
        uint32_t externalArgumentCount, const ccu_jit_action_t* jitActions, uint32_t jitActionCount,
        void** launchHandle) noexcept override
    {
        auto* hcommContext = static_cast<HcommContext*>(context);
        const ccu_status_t argumentStatus = validateLaunchArguments(
            hcommContext, descriptor, kernelIndex, stream, launchHandle, arguments, argumentCount, externalArguments,
            externalArgumentCount);
        if (argumentStatus != CCU_STATUS_SUCCESS)
            return argumentStatus;
        if (schd.rankSize != 0) {
            if (schd.rankId >= schd.rankSize)
                return CCU_STATUS_INVALID_ARGUMENT;
            hcommContext->rank = schd.rankId;
            hcommContext->rankSize = schd.rankSize;
        } else if (schd.rankId != 0) {
            if (schd.rankId >= hcommContext->rankSize)
                return CCU_STATUS_INVALID_ARGUMENT;
            hcommContext->rank = schd.rankId;
        }
        const CcuAotError topologyError =
            ccu_aot_bind_topology(hcommContext->runtime, hcommContext->rank, hcommContext->rankSize);
        if (topologyError != CCU_AOT_SUCCESS)
            return mapCoreError(topologyError);

        uint32_t boundDieId = 0;
        const ccu_status_t bindStatus = bindLaunchChannels(hcommContext, schd, &boundDieId);
        if (bindStatus != CCU_STATUS_SUCCESS)
            return bindStatus;
        if (boundDieId != dieId) {
            CCU_AOT_LOGE(
                "launch channel die changed between dispatch and registration: selected=%u bound=%u\n", dieId,
                boundDieId);
            return CCU_STATUS_INVALID_ARGUMENT;
        }

        try {
            auto created = std::make_unique<HcommLaunch>();
            created->context = hcommContext;
            const std::vector<uint64_t> taskArguments = collectTaskArguments(arguments, argumentCount);
            std::vector<ccu_jit_action_t> selectedJitActions;
            // 一个 descriptor 可能包含多个 kernel 的计划；这里只传递本次 launch 所选 kernel 的动作。
            for (uint32_t index = 0; index < jitActionCount; ++index)
                if (jitActions[index].kernel_index == kernelIndex)
                    selectedJitActions.push_back(jitActions[index]);
            std::vector<std::pair<uint32_t, uint64_t>> jitValuePairs;
            jitValuePairs.reserve(selectedJitActions.size());
            for (const ccu_jit_action_t& action : selectedJitActions) {
                if (action.argument_index >= taskArguments.size())
                    return CCU_STATUS_INVALID_ARGUMENT;
                jitValuePairs.emplace_back(action.argument_index, taskArguments[action.argument_index]);
            }
            std::sort(jitValuePairs.begin(), jitValuePairs.end());
            std::vector<uint64_t> jitValues;
            jitValues.reserve(jitValuePairs.size() * std::tuple_size_v<std::pair<uint32_t, uint64_t>>);
            for (const auto& value : jitValuePairs) {
                jitValues.push_back(value.first);
                jitValues.push_back(value.second);
            }
            std::vector<CcuAotExternalArg> externalAotArguments;
            const ccu_status_t externalStatus = convertExternalArguments(
                hcommContext, dieId, externalArguments, externalArgumentCount, externalAotArguments);
            if (externalStatus != CCU_STATUS_SUCCESS)
                return externalStatus;
            const std::vector<void*> externalSets = externalSetIdentities(externalArguments, externalArgumentCount);

            auto cache = hcommContext->kernelCache.end();
            bool foundCompatibleCacheTag = false;
            if (schd.cacheTag != 0) {
                const auto range = hcommContext->kernelCache.equal_range(schd.cacheTag);
                for (auto candidate = range.first; candidate != range.second; ++candidate) {
                    const HcommContext::CachedKernel& entry = candidate->second;
                    const bool sameKernel = entry.kernelDataTable == descriptor->jit_plans &&
                                            entry.kernelDataCount == descriptor->jit_plan_count &&
                                            entry.descriptorFlags == descriptor->descriptor_flags &&
                                            entry.kernelIndex == kernelIndex && entry.rank == hcommContext->rank &&
                                            entry.rankSize == hcommContext->rankSize && entry.dieId == dieId &&
                                            entry.channels == hcommContext->boundChannels &&
                                            entry.externalSets == externalSets;
                    if (!sameKernel)
                        continue;
                    foundCompatibleCacheTag = true;
                    if (entry.jitValues == jitValues) {
                        cache = candidate;
                        break;
                    }
                }
                if (cache == hcommContext->kernelCache.end() && range.first != range.second && !foundCompatibleCacheTag)
                    return CCU_STATUS_INVALID_ARGUMENT;
            }
            if (cache != hcommContext->kernelCache.end()) {
                created->kernelId = cache->second.kernelId;
                created->cachedKernel = true;
            } else {
                const ccu_status_t registerStatus = registerKernel(
                    hcommContext, descriptor, kernelIndex, externalAotArguments, taskArguments, selectedJitActions,
                    dieId, created->kernelId);
                if (registerStatus != CCU_STATUS_SUCCESS)
                    return registerStatus;
                if (schd.cacheTag != 0) {
                    try {
                        HcommContext::CachedKernel entry{};
                        entry.kernelDataTable = descriptor->jit_plans;
                        entry.kernelDataCount = descriptor->jit_plan_count;
                        entry.descriptorFlags = descriptor->descriptor_flags;
                        entry.kernelIndex = kernelIndex;
                        entry.rank = hcommContext->rank;
                        entry.rankSize = hcommContext->rankSize;
                        entry.dieId = dieId;
                        entry.channels = hcommContext->boundChannels;
                        entry.externalSets = externalSets;
                        entry.jitValues = jitValues;
                        entry.kernelId = created->kernelId;
                        hcommContext->kernelCache.emplace(schd.cacheTag, std::move(entry));
                    } catch (...) {
                        (void)ccu_aot_unregister_kernel(hcommContext->runtime, created->kernelId);
                        throw;
                    }
                    created->cachedKernel = true;
                }
            }

            const ccu_status_t submitStatus = submitRegisteredKernel(
                hcommContext, created->kernelId, taskArguments, argumentCount, externalAotArguments, stream,
                created->cachedKernel, created->submitFailed);
            if (submitStatus != CCU_STATUS_SUCCESS)
                return submitStatus;

            created->stream = stream;
            hcommContext->activeLaunch = created.get();
            *launchHandle = created.release();
            // Keep the launch handle alive after a post-submit error so the public
            // synchronize path can perform the bounded recovery transaction.
            return CCU_STATUS_SUCCESS;
        } catch (const std::bad_alloc&) {
            return CCU_STATUS_RESOURCE_EXHAUSTED;
        } catch (...) {
            return CCU_STATUS_RUNTIME_ERROR;
        }
    }

    BackendSyncResult synchronize(void* launchHandle, uint64_t syncTimeoutMs, uint64_t abortTimeoutMs) noexcept override
    {
        auto* launch = static_cast<HcommLaunch*>(launchHandle);
        if (!launch)
            return {CCU_STATUS_INVALID_ARGUMENT, CCU_ABORT_NONE, false};
        if (!launch->terminal) {
            const bool continuingDeviceRecovery = launch->recoveryPending;
            CcuAotSyncResult coreResult{};
            (void)ccu_aot_sync_ex_on_stream(
                launch->context->runtime, 0, launch->stream, syncTimeoutMs, abortTimeoutMs,
                continuingDeviceRecovery ? 1u : 0u, &coreResult);
            if (coreResult.abortAction == CCU_AOT_ABORT_DEVICE && launch->recoveryRuntimeCode == 0)
                launch->recoveryRuntimeCode = coreResult.runtimeCode;
            const bool deviceRecovery = continuingDeviceRecovery || coreResult.abortAction == CCU_AOT_ABORT_DEVICE;
            ccu_status_t status = CCU_STATUS_RUNTIME_ERROR;
            if (coreResult.terminal) {
                if (deviceRecovery && (coreResult.status != CCU_AOT_SUCCESS || continuingDeviceRecovery))
                    status = CCU_STATUS_TIMEOUT_RECOVERED;
                else if (launch->submitFailed)
                    status = CCU_STATUS_RUNTIME_ERROR;
                else if (coreResult.status == CCU_AOT_SUCCESS)
                    status = CCU_STATUS_SUCCESS;
            } else if (
                coreResult.status == CCU_AOT_E_INIT && coreResult.abortAction == CCU_AOT_ABORT_NONE &&
                !continuingDeviceRecovery) {
                // 普通同步时，若选择设备或恢复 Context 失败，可稍后重试同步。
                // 如果实例已进入设备恢复流程，同样的错误仍按恢复失败处理。
                status = CCU_STATUS_RUNTIME_ERROR;
            } else {
                status = CCU_STATUS_RECOVERY_FAILED;
            }
            launch->result = {
                status, deviceRecovery ? CCU_ABORT_DEVICE : static_cast<ccu_abort_action_t>(coreResult.abortAction),
                coreResult.terminal != 0};
            launch->terminal = coreResult.terminal != 0;
            launch->recoveryPending = deviceRecovery && !launch->terminal;
        }
        return launch->result;
    }

    ccu_status_t launchDestroy(void* launchHandle) noexcept override
    {
        auto* launch = static_cast<HcommLaunch*>(launchHandle);
        if (!launch)
            return CCU_STATUS_INVALID_ARGUMENT;
        if (!launch->terminal)
            return CCU_STATUS_BUSY;
        if (!launch->cachedKernel) {
            CcuAotError error = ccu_aot_unregister_kernel(launch->context->runtime, launch->kernelId);
            if (error != CCU_AOT_SUCCESS)
                return mapCoreError(error);
        }
        launch->context->activeLaunch = nullptr;
        delete launch;
        return CCU_STATUS_SUCCESS;
    }
};

} // namespace

Backend& hcommBackend() noexcept
{
    static HcommBackend backend;
    return backend;
}

} // namespace ccu::runtime
