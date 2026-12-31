/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_launch_profiling.h"
#include "detail/ccu_elf_resources.h"
#include "detail/jit_plan.h"
#include "detail/ccu_elf_metadata.h"
#include "ccu_runtime_backend.h"
#include "ccu_runtime_external.h"
#include "ccu_aot_log.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace rt = ccu::runtime;
using rt::ccu_abort_action_t;
using rt::CCU_ABORT_DEVICE;
using rt::CCU_ABORT_NONE;

struct ccu_external_event_set;
struct ccu_external_var_set;

namespace {

constexpr uint32_t kCcuPhysicalDieCount = 2;
constexpr uint32_t kDescriptorElfDieJitFlags =
    CCU_KERNEL_DESCRIPTOR_FLAG_JIT_PLAN | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_KERNEL_DATA |
    CCU_KERNEL_DESCRIPTOR_FLAG_DIE_KERNEL_DATA | CCU_KERNEL_DESCRIPTOR_FLAG_ELF_RESOURCES;
constexpr size_t kCcuInstructionSize = 32;
constexpr const char* kNpuArch = "dav-3510";
constexpr uint64_t kDefaultSyncTimeoutMs = 30000;
constexpr uint64_t kDefaultAbortTimeoutMs = 10000;

template <size_t N>
bool allZero(const uint64_t (&values)[N])
{
    for (uint64_t value : values) {
        if (value != 0)
            return false;
    }
    return true;
}

bool validStatus(ccu_status_t status)
{
    return status == CCU_STATUS_SUCCESS || status == CCU_STATUS_INVALID_ARGUMENT ||
           status == CCU_STATUS_VERSION_MISMATCH || status == CCU_STATUS_INVALID_OBJECT ||
           status == CCU_STATUS_KERNEL_NOT_FOUND || status == CCU_STATUS_SCHEMA_MISMATCH ||
           status == CCU_STATUS_RESOURCE_EXHAUSTED || status == CCU_STATUS_RUNTIME_ERROR ||
           status == CCU_STATUS_TIMEOUT_RECOVERED || status == CCU_STATUS_RECOVERY_FAILED ||
           status == CCU_STATUS_BUSY || status == CCU_STATUS_CONTEXT_POISONED;
}

ccu_status_t normalizeStatus(ccu_status_t status) { return validStatus(status) ? status : CCU_STATUS_RUNTIME_ERROR; }

bool validAbortAction(ccu_abort_action_t action) { return action >= CCU_ABORT_NONE && action <= CCU_ABORT_DEVICE; }

ccu_status_t invalidObject(const char* reason)
{
    const char* diagnostics = std::getenv("CCU_RUNTIME_DIAGNOSTICS");
    if (diagnostics && std::strcmp(diagnostics, "1") == 0)
        CCU_AOT_LOGE("CCUC-RUNTIME: invalid object: %s\n", reason);
    return CCU_STATUS_INVALID_OBJECT;
}

struct OwnedDescriptor {
    ccu_image_descriptor_t image{};
    ccu_kernel_descriptor_t descriptor{};
    uint32_t selectedKernelIndex = 0;
    uint32_t selectedDieId = 0;
    uint32_t selectedInstructionCount = 0;
    std::string selectedKernelName;
    std::string target;
    std::vector<uint32_t> kernelIndices;

    void finalizePointers()
    {
        image.target = target.c_str();
        descriptor.image = &image;
        descriptor.kernel_indices = kernelIndices.data();
    }
};

struct ValidatedDescriptor {
    struct KernelData {
        std::string name;
        const uint8_t* microcode = nullptr;
        uint32_t taskArgCount = 0;
        uint32_t instrCount = 0;
        uint32_t missionStartInstrId = 0;
        uint32_t missionInstrCount = 0;
        uint32_t channelArgCount = 0;
    };
    std::unordered_map<uint32_t, KernelData> elfKernels;
    uint32_t selectedKernelIndex = 0;
    uint32_t selectedDieId = 0;
};

void readElfKernelEntry(const ccu_kernel_descriptor_t* source, uint32_t index, ccu_elf_kernel_entry_t& entry)
{
    const auto* entries = static_cast<const ccu_elf_kernel_entry_t*>(source->jit_plans);
    entry = entries[index];
}

const ValidatedDescriptor::KernelData* findValidatedKernel(const ValidatedDescriptor& validated, uint32_t kernelIndex)
{
    const auto it = validated.elfKernels.find(kernelIndex);
    return it == validated.elfKernels.end() ? nullptr : &it->second;
}

ccu_status_t validateDescriptorHeader(const ccu_kernel_descriptor_t* source)
{
    if (!source || !source->image || source->descriptor_flags != kDescriptorElfDieJitFlags || source->reserved != 0)
        return invalidObject("descriptor-header");
    return CCU_STATUS_SUCCESS;
}
ccu_status_t validateImageHeader(const ccu_image_descriptor_t& image)
{
    if (!image.target || std::strcmp(image.target, kNpuArch) != 0)
        return invalidObject("image-target");
    return CCU_STATUS_SUCCESS;
}

ccu_status_t validateElfKernelTable(
    const ccu_kernel_descriptor_t* source, ValidatedDescriptor& validated, uint32_t selectedDieId)
{
    if (source->communicator_size == 0 || source->descriptor_flags != kDescriptorElfDieJitFlags || !source->jit_plans ||
        !source->kernel_indices)
        return invalidObject("elf-kernel-table-header");

    const uint32_t rankCount = source->communicator_size;
    if (rankCount > UINT32_MAX / kCcuPhysicalDieCount)
        return invalidObject("elf-kernel-table-header");
    if (source->jit_plan_count != rankCount * kCcuPhysicalDieCount)
        return invalidObject("elf-kernel-table-header");

    validated.selectedDieId = selectedDieId;
    std::unordered_set<uint64_t> entriesSeen;
    for (uint32_t index = 0; index < source->jit_plan_count; ++index) {
        ccu_elf_kernel_entry_t entry{};
        readElfKernelEntry(source, index, entry);
        if (entry.kernel_index == UINT32_MAX || !entry.instructions || entry.instruction_size == 0 ||
            entry.instruction_size % kCcuInstructionSize != 0 || !entry.metadata || entry.reserved != 0)
            return invalidObject("elf-kernel-table-entry");
        if (entry.die_id > 1)
            return invalidObject("elf-kernel-table-die-id");

        const uint64_t key = (static_cast<uint64_t>(entry.kernel_index) << 32) | entry.die_id;
        if (!entriesSeen.insert(key).second)
            return invalidObject("elf-kernel-table-duplicate-entry");

        ccu::experimental::detail::CcuElfMetadata metadata;
        if (!ccu::experimental::detail::parseCcuElfMetadata(entry.metadata, entry.metadata_size, metadata))
            return invalidObject("elf-kernel-metadata-parse");
        if (metadata.kernelType != ccu::experimental::detail::ccuElfMetadataDetail::kCcuKernelType)
            return invalidObject("elf-kernel-metadata-kernel-type");
        if (metadata.instructionCount != entry.instruction_size / kCcuInstructionSize)
            return invalidObject("elf-kernel-metadata-instruction-count");
        if (metadata.maxArgs != source->task_arg_count)
            return invalidObject("elf-kernel-metadata-task-argument-count");

        ccu::experimental::detail::KernelResources resources;
        if (entry.resources_reserved != 0 ||
            !ccu::experimental::detail::parseKernelResources(
                entry.resources, entry.resources_size, metadata.instructionCount, resources))
            return invalidObject("elf-kernel-resources");
        ValidatedDescriptor::KernelData kernel{};
        kernel.taskArgCount = metadata.maxArgs;
        kernel.instrCount = metadata.instructionCount;
        kernel.missionStartInstrId = metadata.missionStart;
        kernel.missionInstrCount = metadata.missionCount;
        kernel.channelArgCount = resources.channelCount;
        if (entry.die_id == selectedDieId) {
            kernel.name = std::move(resources.name);
            kernel.microcode = entry.instructions;
            kernel.instrCount = metadata.instructionCount;
            if (!validated.elfKernels.emplace(entry.kernel_index, std::move(kernel)).second)
                return invalidObject("elf-kernel-table-duplicate-selected-entry");
        }
    }
    for (uint32_t rank = 0; rank < rankCount; ++rank) {
        const uint64_t kernelKey = static_cast<uint64_t>(source->kernel_indices[rank]) << 32;
        if (entriesSeen.count(kernelKey) == 0 || entriesSeen.count(kernelKey | 1u) == 0)
            return invalidObject("elf-kernel-table-missing-die");
    }
    return CCU_STATUS_SUCCESS;
}

ccu_status_t validateDescriptorSchema(
    const ccu_kernel_descriptor_t* source, uint32_t contextRank, uint32_t contextRankSize)
{
    if (source->communicator_size == 0 || source->communicator_size != contextRankSize ||
        contextRank >= contextRankSize || !source->kernel_indices)
        return CCU_STATUS_SCHEMA_MISMATCH;
    return CCU_STATUS_SUCCESS;
}

ccu_status_t validateRanks(const ccu_kernel_descriptor_t* source, uint32_t contextRank, ValidatedDescriptor& validated)
{
    for (uint32_t index = 0; index < source->communicator_size; ++index) {
        const uint32_t kernelIndex = source->kernel_indices[index];
        const ValidatedDescriptor::KernelData* kernel = findValidatedKernel(validated, kernelIndex);
        if (!kernel || !kernel->microcode || kernel->instrCount == 0 ||
            kernel->taskArgCount != source->task_arg_count || kernel->channelArgCount > source->communicator_size - 1)
            return CCU_STATUS_SCHEMA_MISMATCH;

        if (index == contextRank)
            validated.selectedKernelIndex = kernelIndex;
    }
    return CCU_STATUS_SUCCESS;
}

ccu_status_t validateJitPlanTable(const ccu_kernel_descriptor_t* source, const ValidatedDescriptor& validated)
{
    if (source->descriptor_flags != kDescriptorElfDieJitFlags || source->reserved != 0 ||
        source->communicator_size > UINT32_MAX / kCcuPhysicalDieCount ||
        source->jit_plan_count != source->communicator_size * kCcuPhysicalDieCount || !source->jit_plans)
        return invalidObject("jit-plan-table-flags");
    for (uint32_t index = 0; index < source->jit_plan_count; ++index) {
        ccu_elf_kernel_entry_t entry{};
        readElfKernelEntry(source, index, entry);
        if (entry.die_id > 1 || !entry.instructions || entry.instruction_size == 0 ||
            entry.instruction_size % kCcuInstructionSize != 0 || !entry.metadata || entry.metadata_size == 0)
            return invalidObject("elf-kernel-data-entry");
        if (!entry.plan || entry.plan_size < ccu::experimental::detail::kJitPlanHeaderSize ||
            !findValidatedKernel(validated, entry.kernel_index))
            return invalidObject("jit-plan-table-entry");
        const ValidatedDescriptor::KernelData& kernel = *findValidatedKernel(validated, entry.kernel_index);
        const uint64_t expectedInstructionSize = static_cast<uint64_t>(kernel.instrCount) * kCcuInstructionSize;
        if (entry.instruction_size != expectedInstructionSize)
            return invalidObject("elf-kernel-data-instruction-count");
        bool belongsToDescriptor = false;
        for (uint32_t rank = 0; rank < source->communicator_size; ++rank) {
            if (source->kernel_indices[rank] == entry.kernel_index) {
                belongsToDescriptor = true;
                break;
            }
        }
        if (!belongsToDescriptor)
            return invalidObject("jit-plan-kernel-not-in-descriptor");
        for (uint32_t prior = 0; prior < index; ++prior) {
            ccu_elf_kernel_entry_t priorEntry{};
            readElfKernelEntry(source, prior, priorEntry);
            if (priorEntry.kernel_index == entry.kernel_index && priorEntry.die_id == entry.die_id)
                return invalidObject("jit-plan-table-duplicate-kernel");
        }
    }
    return CCU_STATUS_SUCCESS;
}

void copyOwnedArrays(
    OwnedDescriptor& result, const ccu_kernel_descriptor_t* source, const ccu_image_descriptor_t& image,
    uint32_t selectedKernelIndex, uint32_t selectedDieId)
{
    // 所有kernel数据由descriptor引用的只读ELF节持有，不复制旧容器。
    result.target = image.target;
    result.image = image;
    result.descriptor.image = source->image;
    result.descriptor.communicator_size = source->communicator_size;
    result.descriptor.kernel_indices = source->kernel_indices;
    result.descriptor.task_arg_count = source->task_arg_count;
    result.descriptor.descriptor_flags = source->descriptor_flags;
    result.descriptor.jit_plans = source->jit_plans;
    result.descriptor.jit_plan_count = source->jit_plan_count;
    result.descriptor.reserved = source->reserved;

    result.kernelIndices.assign(source->kernel_indices, source->kernel_indices + source->communicator_size);
    result.selectedKernelIndex = selectedKernelIndex;
    result.selectedDieId = selectedDieId;
}

ccu_status_t makeOwnedDescriptor(
    const ccu_kernel_descriptor_t* source, const ccu_image_descriptor_t& image, ValidatedDescriptor& validated,
    std::unique_ptr<OwnedDescriptor>& owned)
{
    try {
        auto result = std::make_unique<OwnedDescriptor>();
        copyOwnedArrays(*result, source, image, validated.selectedKernelIndex, validated.selectedDieId);
        auto selected = validated.elfKernels.find(validated.selectedKernelIndex);
        if (selected == validated.elfKernels.end())
            return CCU_STATUS_SCHEMA_MISMATCH;
        result->selectedInstructionCount = selected->second.instrCount;
        result->selectedKernelName = std::move(selected->second.name);
        result->finalizePointers();
        owned = std::move(result);
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    }
    return CCU_STATUS_SUCCESS;
}

ccu_status_t copyAndValidateDescriptorImpl(
    const ccu_kernel_descriptor_t* source, uint32_t contextRank, uint32_t contextRankSize, uint32_t selectedDieId,
    std::unique_ptr<OwnedDescriptor>& owned)
{
    ccu_status_t status = validateDescriptorHeader(source);
    if (status != CCU_STATUS_SUCCESS)
        return status;

    const ccu_image_descriptor_t& image = *source->image;
    status = validateImageHeader(image);
    if (status != CCU_STATUS_SUCCESS)
        return status;

    ValidatedDescriptor validated;
    validated.selectedDieId = selectedDieId;
    status = validateElfKernelTable(source, validated, selectedDieId);
    if (status != CCU_STATUS_SUCCESS)
        return status;

    status = validateDescriptorSchema(source, contextRank, contextRankSize);
    if (status != CCU_STATUS_SUCCESS)
        return status;
    status = validateRanks(source, contextRank, validated);
    if (status != CCU_STATUS_SUCCESS)
        return status;
    status = validateJitPlanTable(source, validated);
    if (status != CCU_STATUS_SUCCESS)
        return status;
    return makeOwnedDescriptor(source, image, validated, owned);
}

ccu_status_t copyAndValidateDescriptor(
    const ccu_kernel_descriptor_t* source, uint32_t contextRank, uint32_t contextRankSize, uint32_t selectedDieId,
    std::unique_ptr<OwnedDescriptor>& owned)
{
    try {
        return copyAndValidateDescriptorImpl(source, contextRank, contextRankSize, selectedDieId, owned);
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

rt::BackendSyncResult normalizeSyncResult(rt::BackendSyncResult result)
{
    if (!validStatus(result.status) || !validAbortAction(result.abortAction))
        return {CCU_STATUS_RECOVERY_FAILED, CCU_ABORT_NONE, false};
    if (result.status == CCU_STATUS_TIMEOUT_RECOVERED && (result.abortAction != CCU_ABORT_DEVICE || !result.terminal))
        return {CCU_STATUS_RECOVERY_FAILED, result.abortAction, false};
    if (result.status == CCU_STATUS_SUCCESS && !result.terminal)
        return {CCU_STATUS_RECOVERY_FAILED, result.abortAction, false};
    if (result.status == CCU_STATUS_RECOVERY_FAILED)
        result.terminal = false;
    return result;
}

} // namespace

struct ccu_kernel;
struct ccu_launch;
struct ccu_external_event_set;
struct ccu_external_var_set;

struct ccu_context {
    std::mutex mutex;
    rt::Backend* backend = nullptr;
    void* backendContext = nullptr;
    uint32_t profilingDevice = UINT32_MAX;
    uint32_t rank = 0;
    uint32_t rankSize = 0;
    uint64_t defaultSyncTimeoutMs = 0;
    uint64_t abortTimeoutMs = 0;
    ccu_instance_t boundInstance = 0;
    bool runtimeOwned = false;
    bool hasCachedKernel = false;
    bool poisoned = false;
    ccu_launch* pendingLaunch = nullptr;
    std::unordered_set<ccu_external_event_set*> externalEventSets;
    std::unordered_set<ccu_external_var_set*> externalXnSets;
};

/* The generated launcher carries the public instance value, while the
 * compiler runtime still owns the context object.  Keep that association in
 * the facade; the backend receives the communicator-owned HComm instance
 * unchanged. */
std::mutex instanceRegistryMutex;
std::unordered_map<ccu_instance_t, ccu_context*> instanceRegistry;

struct ccu_kernel {
    ccu_context* context = nullptr;
    std::unique_ptr<OwnedDescriptor> owned;
};

struct LaunchResult {
    ccu_status_t status = CCU_STATUS_RUNTIME_ERROR;
    ccu_abort_action_t abortAction = CCU_ABORT_NONE;
};

struct ccu_launch {
    ccu_context* context = nullptr;
    ccu_kernel* kernel = nullptr;
    void* backendLaunch = nullptr;
    void* stream = nullptr;
    bool terminal = false;
    bool hasResult = false;
    LaunchResult result{};
};

struct ccu_external_event_set {
    ccu_context* context = nullptr;
    void* backendSet = nullptr;
    uint32_t count = 0;
    std::vector<uint64_t> vas;
    std::vector<uint64_t> tokens;
};

struct ccu_external_var_set {
    ccu_context* context = nullptr;
    void* backendSet = nullptr;
    uint32_t count = 0;
    std::vector<uint64_t> vas;
    std::vector<uint64_t> tokens;
};

struct ExternalTokenValue {
    uint64_t va = 0;
    bool isEvent = false;
};

std::mutex externalTokenMutex;
std::unordered_map<uint64_t, ExternalTokenValue> externalTokenValues;
std::atomic<uint64_t> nextExternalToken{1};

void createExternalTokens(
    const std::vector<uint64_t>& vas, bool isEvent, std::vector<uint64_t>& tokens, uint64_t* output)
{
    tokens.reserve(vas.size());
    std::lock_guard<std::mutex> lock(externalTokenMutex);
    try {
        for (uint64_t va : vas) {
            uint64_t token = nextExternalToken.fetch_add(1);
            while (token == 0 || externalTokenValues.find(token) != externalTokenValues.end())
                token = nextExternalToken.fetch_add(1);
            externalTokenValues.emplace(token, ExternalTokenValue{va, isEvent});
            tokens.push_back(token);
        }
    } catch (...) {
        for (uint64_t token : tokens)
            externalTokenValues.erase(token);
        throw;
    }
    std::copy(tokens.begin(), tokens.end(), output);
}

void removeExternalTokens(const std::vector<uint64_t>& tokens)
{
    std::lock_guard<std::mutex> lock(externalTokenMutex);
    for (uint64_t token : tokens)
        externalTokenValues.erase(token);
}

ccu_status_t getExternalTokenVa(uint64_t token, bool isEvent, uint64_t* va)
{
    if (token == 0 || !va)
        return CCU_STATUS_INVALID_ARGUMENT;
    std::lock_guard<std::mutex> lock(externalTokenMutex);
    const auto it = externalTokenValues.find(token);
    if (it == externalTokenValues.end() || it->second.isEvent != isEvent)
        return CCU_STATUS_INVALID_ARGUMENT;
    *va = it->second.va;
    return CCU_STATUS_SUCCESS;
}

struct BackendExternalSetRollback {
    ccu_context* context = nullptr;
    void* backendSet = nullptr;
    bool isEvent = false;

    ~BackendExternalSetRollback()
    {
        if (!context || !backendSet)
            return;
        if (isEvent)
            (void)context->backend->externalEventRelease(context->backendContext, backendSet);
        else
            (void)context->backend->externalXnRelease(context->backendContext, backendSet);
    }
};

namespace {

ccu_status_t buildBackendExternalArgs(
    ccu_context* context, const ccu_external_arg_t* externalArguments, uint32_t externalArgumentCount,
    std::vector<rt::BackendExternalArg>& backendExternalArguments)
{
    if (externalArgumentCount != 0 && !externalArguments)
        return CCU_STATUS_INVALID_ARGUMENT;
    backendExternalArguments.clear();
    backendExternalArguments.reserve(externalArgumentCount);
    for (uint32_t i = 0; i < externalArgumentCount; ++i) {
        const ccu_external_arg_t& argument = externalArguments[i];
        if (argument.count == 0 || !argument.resource || !allZero(argument.reserved))
            return CCU_STATUS_INVALID_ARGUMENT;
        rt::BackendExternalArg backendArgument{};
        backendArgument.kind = argument.kind;
        backendArgument.count = argument.count;
        if (argument.kind == CCU_EXTERNAL_ARG_EVENT) {
            const auto* values = static_cast<const uint64_t*>(argument.resource);
            ccu_external_event_set* matchingSet = nullptr;
            for (ccu_external_event_set* candidate : context->externalEventSets) {
                if (candidate->count != argument.count)
                    continue;
                bool matches = true;
                for (uint32_t valueIndex = 0; valueIndex < argument.count; ++valueIndex) {
                    if (candidate->tokens[valueIndex] != values[valueIndex]) {
                        matches = false;
                        break;
                    }
                }
                if (matches) {
                    matchingSet = candidate;
                    break;
                }
            }
            if (!matchingSet || matchingSet->context != context)
                return CCU_STATUS_INVALID_ARGUMENT;
            backendArgument.set = matchingSet->backendSet;
        } else if (argument.kind == CCU_EXTERNAL_ARG_VAR) {
            const auto* values = static_cast<const uint64_t*>(argument.resource);
            ccu_external_var_set* matchingSet = nullptr;
            for (ccu_external_var_set* candidate : context->externalXnSets) {
                if (candidate->count != argument.count)
                    continue;
                bool matches = true;
                for (uint32_t valueIndex = 0; valueIndex < argument.count; ++valueIndex) {
                    if (candidate->tokens[valueIndex] != values[valueIndex]) {
                        matches = false;
                        break;
                    }
                }
                if (matches) {
                    matchingSet = candidate;
                    break;
                }
            }
            if (!matchingSet || matchingSet->context != context)
                return CCU_STATUS_INVALID_ARGUMENT;
            backendArgument.set = matchingSet->backendSet;
        } else {
            return CCU_STATUS_INVALID_ARGUMENT;
        }
        if (!backendArgument.set)
            return CCU_STATUS_RUNTIME_ERROR;
        backendExternalArguments.push_back(backendArgument);
    }
    return CCU_STATUS_SUCCESS;
}

ccu_status_t synchronizeLocked(ccu_launch* launch, uint64_t timeoutMs)
{
    if (launch->terminal)
        return launch->hasResult ? launch->result.status : CCU_STATUS_SUCCESS;
    const uint64_t effectiveTimeout = timeoutMs == 0 ? launch->context->defaultSyncTimeoutMs : timeoutMs;
    rt::BackendSyncResult backendResult = normalizeSyncResult(launch->context->backend->synchronize(
        launch->backendLaunch, effectiveTimeout, launch->context->abortTimeoutMs));
    launch->result = {backendResult.status, backendResult.abortAction};
    launch->hasResult = true;
    launch->terminal = backendResult.terminal;
    // HComm's device-abort callback suspends and cleans its communicator. Once
    // device-wide recovery was entered, or recovery could not prove a terminal
    // state, this context is teardown-only and must never submit another mission.
    if (backendResult.abortAction == CCU_ABORT_DEVICE || backendResult.status == CCU_STATUS_RECOVERY_FAILED)
        launch->context->poisoned = true;
    return backendResult.status;
}

struct CleanupResult {
    ccu_status_t status;
    bool released;
};

CleanupResult cleanupLaunchLocked(ccu_launch* launch)
{
    ccu_context* context = launch->context;
    ccu_status_t status = CCU_STATUS_SUCCESS;
    if (!launch->terminal) {
        status = synchronizeLocked(launch, 0);
        if (!launch->terminal)
            return {status, false};
    } else if (launch->hasResult) {
        status = launch->result.status;
    }
    const ccu_status_t releaseStatus = normalizeStatus(context->backend->launchDestroy(launch->backendLaunch));
    if (releaseStatus != CCU_STATUS_SUCCESS)
        return {releaseStatus, false};
    if (context->pendingLaunch == launch)
        context->pendingLaunch = nullptr;
    delete launch->kernel;
    delete launch;
    return {status, true};
}

ccu_status_t getOrCreateInstanceContext(ccu_instance_t instance, ccu_context_t** result)
{
    if (instance == 0 || !result || *result)
        return CCU_STATUS_INVALID_ARGUMENT;
    {
        std::lock_guard<std::mutex> instanceLock(instanceRegistryMutex);
        auto it = instanceRegistry.find(instance);
        if (it != instanceRegistry.end()) {
            *result = it->second;
            return CCU_STATUS_SUCCESS;
        }
    }

    ccu_context_options_t options{};
    options.struct_size = sizeof(options);
    options.default_sync_timeout_ms = kDefaultSyncTimeoutMs;
    options.abort_timeout_ms = kDefaultAbortTimeoutMs;
    ccu_context_t* context = nullptr;
    ccu_status_t status = ccu_context_create(&options, &context);
    if (status != CCU_STATUS_SUCCESS)
        return status;
    context->runtimeOwned = true;
    ccu_instance_t boundInstance = instance;
    status = ccu_context_bind_instance(context, &boundInstance);
    if (status == CCU_STATUS_BUSY) {
        (void)ccu_context_destroy(&context);
        std::lock_guard<std::mutex> instanceLock(instanceRegistryMutex);
        auto it = instanceRegistry.find(instance);
        if (it != instanceRegistry.end()) {
            *result = it->second;
            return CCU_STATUS_SUCCESS;
        }
    }
    if (status != CCU_STATUS_SUCCESS) {
        (void)ccu_context_destroy(&context);
        return status;
    }
    *result = context;
    return status;
}

} // namespace

#pragma GCC visibility push(default)
extern "C" {
ccu_status_t ccu_context_create(const ccu_context_options_t* options, ccu_context_t** context)
{
    if (!context || !options || options->struct_size != sizeof(*options) || options->default_sync_timeout_ms == 0 ||
        options->abort_timeout_ms == 0 || !allZero(options->reserved))
        return CCU_STATUS_INVALID_ARGUMENT;
    try {
        auto result = std::make_unique<ccu_context>();
        result->backend = &rt::systemBackend();
        result->defaultSyncTimeoutMs = options->default_sync_timeout_ms;
        result->abortTimeoutMs = options->abort_timeout_ms;
        rt::profiling::DeviceCapture capture;
        const ccu_status_t status = normalizeStatus(result->backend->contextCreate(
            options->communicator, &result->backendContext, &result->rank, &result->rankSize));
        if (status != CCU_STATUS_SUCCESS) {
            if (result->backendContext &&
                normalizeStatus(result->backend->contextDestroy(result->backendContext)) != CCU_STATUS_SUCCESS)
                return CCU_STATUS_RECOVERY_FAILED;
            return status;
        }
        if (!result->backendContext || result->rankSize == 0 || result->rank >= result->rankSize) {
            if (result->backendContext &&
                normalizeStatus(result->backend->contextDestroy(result->backendContext)) != CCU_STATUS_SUCCESS)
                return CCU_STATUS_RECOVERY_FAILED;
            return CCU_STATUS_RUNTIME_ERROR;
        }
        // 提前挂接订阅者，复用 broker 已收到的设备采集状态。
        result->profilingDevice = capture.device();
        (void)rt::profiling::currentSession(result->profilingDevice);
        ccu_context* created = result.release();
        {
            std::lock_guard<std::mutex> instanceLock(instanceRegistryMutex);
            instanceRegistry[reinterpret_cast<ccu_instance_t>(created)] = created;
        }
        *context = created;
        return CCU_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

ccu_status_t cleanupPendingLaunchesLocked(ccu_context* context)
{
    ccu_status_t overall = CCU_STATUS_SUCCESS;
    while (context->pendingLaunch) {
        CleanupResult cleanup = cleanupLaunchLocked(context->pendingLaunch);
        if (!cleanup.released)
            return cleanup.status;
        if (overall == CCU_STATUS_SUCCESS && cleanup.status != CCU_STATUS_SUCCESS)
            overall = cleanup.status;
    }
    return overall;
}

void deleteExternalEventSets(ccu_context* context)
{
    while (!context->externalEventSets.empty()) {
        ccu_external_event_set* set = *context->externalEventSets.begin();
        context->externalEventSets.erase(set);
        removeExternalTokens(set->tokens);
        delete set;
    }
}

void deleteExternalXnSets(ccu_context* context)
{
    while (!context->externalXnSets.empty()) {
        ccu_external_var_set* set = *context->externalXnSets.begin();
        context->externalXnSets.erase(set);
        removeExternalTokens(set->tokens);
        delete set;
    }
}

void unregisterContextInstance(ccu_context* context)
{
    std::lock_guard<std::mutex> instanceLock(instanceRegistryMutex);
    if (context->boundInstance != 0) {
        auto bound = instanceRegistry.find(context->boundInstance);
        if (bound != instanceRegistry.end() && bound->second == context)
            instanceRegistry.erase(bound);
    }
    auto address = instanceRegistry.find(reinterpret_cast<ccu_instance_t>(context));
    if (address != instanceRegistry.end() && address->second == context)
        instanceRegistry.erase(address);
}

ccu_status_t destroyContextLocked(
    ccu_context* context, std::unique_lock<std::mutex>& lock, ccu_status_t cleanupStatus,
    ccu_context_t** owner = nullptr)
{
    const ccu_status_t destroyStatus = normalizeStatus(context->backend->contextDestroy(context->backendContext));
    if (destroyStatus != CCU_STATUS_SUCCESS)
        return destroyStatus;

    deleteExternalEventSets(context);
    deleteExternalXnSets(context);

    unregisterContextInstance(context);
    // 后端销毁成功后再清空调用方的 Context 句柄，销毁失败时调用方仍可用原句柄重试。
    if (owner)
        *owner = nullptr;
    lock.unlock();
    delete context;
    return cleanupStatus;
}

ccu_status_t ccu_context_destroy(ccu_context_t** contextPointer)
{
    try {
        if (!contextPointer)
            return CCU_STATUS_INVALID_ARGUMENT;
        ccu_context* context = *contextPointer;
        if (!context)
            return CCU_STATUS_SUCCESS;

        std::unique_lock<std::mutex> lock(context->mutex);
        const ccu_status_t cleanupStatus = cleanupPendingLaunchesLocked(context);
        if (context->pendingLaunch)
            return cleanupStatus;
        return destroyContextLocked(context, lock, cleanupStatus, contextPointer);
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

// 通过 backend 申请 CKE，同时缓存集合内 VA；失败时由 rollback guard 归还已申请的句柄。
ccu_status_t ccu_context_external_event_va(
    ccu_context_t* context, uint32_t dieId, uint32_t count, ccu_external_event_set** eventSet, uint64_t* vas)
{
    BackendExternalSetRollback rollback{context, nullptr, true};
    try {
        if (!context || dieId >= kCcuPhysicalDieCount || count == 0 || !eventSet || *eventSet || !vas)
            return CCU_STATUS_INVALID_ARGUMENT;
        auto created = std::make_unique<ccu_external_event_set>();
        created->context = context;
        created->count = count;
        std::vector<uint64_t> allocatedVas(count);
        std::lock_guard<std::mutex> lock(context->mutex);
        if (context->poisoned)
            return CCU_STATUS_CONTEXT_POISONED;
        void* backendSet = nullptr;
        const ccu_status_t status = normalizeStatus(
            context->backend->externalEventVa(context->backendContext, dieId, count, &backendSet, allocatedVas.data()));
        if (status != CCU_STATUS_SUCCESS || !backendSet)
            return status == CCU_STATUS_SUCCESS ? CCU_STATUS_RUNTIME_ERROR : status;
        rollback.backendSet = backendSet;
        for (uint32_t i = 0; i < count; ++i)
            if (allocatedVas[i] == 0)
                return CCU_STATUS_RUNTIME_ERROR;
        created->backendSet = backendSet;
        created->vas = allocatedVas;
        createExternalTokens(allocatedVas, true, created->tokens, vas);
        try {
            context->externalEventSets.insert(created.get());
        } catch (...) {
            removeExternalTokens(created->tokens);
            throw;
        }
        *eventSet = created.release();
        rollback.backendSet = nullptr;
        return CCU_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

// 通过 backend 申请 XN，并与 CKE 路径保持相同的句柄登记和失败回滚规则。
ccu_status_t ccu_context_external_xn_va(
    ccu_context_t* context, uint32_t dieId, uint32_t count, ccu_external_var_set** varSet, uint64_t* vas)
{
    BackendExternalSetRollback rollback{context, nullptr, false};
    try {
        if (!context || dieId >= kCcuPhysicalDieCount || count == 0 || !varSet || *varSet || !vas)
            return CCU_STATUS_INVALID_ARGUMENT;
        auto created = std::make_unique<ccu_external_var_set>();
        created->context = context;
        created->count = count;
        std::vector<uint64_t> allocatedVas(count);
        std::lock_guard<std::mutex> lock(context->mutex);
        if (context->poisoned)
            return CCU_STATUS_CONTEXT_POISONED;
        void* backendSet = nullptr;
        const ccu_status_t status = normalizeStatus(
            context->backend->externalXnVa(context->backendContext, dieId, count, &backendSet, allocatedVas.data()));
        if (status != CCU_STATUS_SUCCESS || !backendSet)
            return status == CCU_STATUS_SUCCESS ? CCU_STATUS_RUNTIME_ERROR : status;
        rollback.backendSet = backendSet;
        for (uint32_t i = 0; i < count; ++i)
            if (allocatedVas[i] == 0)
                return CCU_STATUS_RUNTIME_ERROR;
        created->backendSet = backendSet;
        created->vas = allocatedVas;
        createExternalTokens(allocatedVas, false, created->tokens, vas);
        try {
            context->externalXnSets.insert(created.get());
        } catch (...) {
            removeExternalTokens(created->tokens);
            throw;
        }
        *varSet = created.release();
        rollback.backendSet = nullptr;
        return CCU_STATUS_SUCCESS;
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

// 按 instance 找到或创建 runtime context，再把 XN 集合登记到该 context。
ccu_status_t ccu_reserve_external_var(ccu_instance_t instance, uint32_t dieId, uint32_t count, uint64_t* values)
{
    if (dieId >= kCcuPhysicalDieCount || !values || count == 0)
        return CCU_STATUS_INVALID_ARGUMENT;
    ccu_context_t* context = nullptr;
    const ccu_status_t status = getOrCreateInstanceContext(instance, &context);
    if (status != CCU_STATUS_SUCCESS)
        return status;
    try {
        ccu_external_var_set* internalSet = nullptr;
        return ccu_context_external_xn_va(context, dieId, count, &internalSet, values);
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

// 按 instance 找到或创建 runtime context，再把 CKE 集合登记到该 context。
ccu_status_t ccu_reserve_external_event(ccu_instance_t instance, uint32_t dieId, uint32_t count, uint64_t* values)
{
    if (dieId >= kCcuPhysicalDieCount || !values || count == 0)
        return CCU_STATUS_INVALID_ARGUMENT;
    ccu_context_t* context = nullptr;
    const ccu_status_t status = getOrCreateInstanceContext(instance, &context);
    if (status != CCU_STATUS_SUCCESS)
        return status;
    try {
        ccu_external_event_set* internalSet = nullptr;
        return ccu_context_external_event_va(context, dieId, count, &internalSet, values);
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

ccu_status_t ccu_get_external_var_va(uint64_t value, uint64_t* va) { return getExternalTokenVa(value, false, va); }

ccu_status_t ccu_get_external_event_va(uint64_t value, uint64_t* va) { return getExternalTokenVa(value, true, va); }

ccu_status_t ccu_compiler_submit_with_schedule(
    ccu_context_t* context, const ccu_kernel_descriptor_t* descriptor, HcomCcuSchd schd, void* stream,
    const uint64_t* arguments, uint32_t argumentCount, const ccu_external_arg_t* externalArguments,
    uint32_t externalArgumentCount)
{
    if (!context || !descriptor || !stream || (argumentCount != 0 && !arguments) ||
        (externalArgumentCount != 0 && !externalArguments))
        return CCU_STATUS_INVALID_ARGUMENT;
    try {
        std::lock_guard<std::mutex> lock(context->mutex);
        if (context->poisoned)
            return CCU_STATUS_CONTEXT_POISONED;
        if (context->pendingLaunch)
            return CCU_STATUS_BUSY;

        uint32_t selectedRank = context->rank;
        uint32_t selectedRankSize = context->rankSize;
        if (schd.rankSize != 0) {
            if (schd.rankId >= schd.rankSize)
                return CCU_STATUS_INVALID_ARGUMENT;
            selectedRank = schd.rankId;
            selectedRankSize = schd.rankSize;
        } else if (schd.rankId != 0) {
            if (schd.rankId >= context->rankSize)
                return CCU_STATUS_INVALID_ARGUMENT;
            selectedRank = schd.rankId;
        }

        uint32_t selectedDieId = 0;
        ccu_status_t status =
            normalizeStatus(context->backend->selectDie(context->backendContext, schd, &selectedDieId));
        if (status != CCU_STATUS_SUCCESS)
            return status;
        std::unique_ptr<OwnedDescriptor> owned;
        status = copyAndValidateDescriptor(descriptor, selectedRank, selectedRankSize, selectedDieId, owned);
        if (status != CCU_STATUS_SUCCESS)
            return status;
        if (argumentCount != owned->descriptor.task_arg_count)
            return CCU_STATUS_SCHEMA_MISMATCH;
        std::vector<ccu_jit_action_t> descriptorActions;
        // 每个 descriptor 都按 kernel/rank/die 保存计划，只取本次 launch 对应的项。
        ccu_elf_kernel_entry_t selectedPlan{};
        bool foundSelectedPlan = false;
        for (uint32_t index = 0; index < owned->descriptor.jit_plan_count; ++index) {
            ccu_elf_kernel_entry_t candidate{};
            readElfKernelEntry(&owned->descriptor, index, candidate);
            if (candidate.kernel_index == owned->selectedKernelIndex && candidate.die_id == owned->selectedDieId) {
                selectedPlan = candidate;
                foundSelectedPlan = true;
                break;
            }
        }
        if (!foundSelectedPlan || !ccu::experimental::detail::parseJitPlan(
                                      selectedPlan.kernel_index, selectedPlan.plan, selectedPlan.plan_size,
                                      argumentCount, owned->selectedInstructionCount, descriptorActions))
            return invalidObject("jit-plan-parse");
        // descriptorActions 必须存活到 backend->launch 返回，因为 backend 注册 kernel 时会同步读取这个视图。
        const ccu_jit_action_t* jitActions = descriptorActions.empty() ? nullptr : descriptorActions.data();
        const uint32_t jitActionCount = static_cast<uint32_t>(descriptorActions.size());
        std::vector<rt::BackendExternalArg> backendExternalArguments;
        status = buildBackendExternalArgs(context, externalArguments, externalArgumentCount, backendExternalArguments);
        if (status != CCU_STATUS_SUCCESS)
            return status;

        auto kernel = std::make_unique<ccu_kernel>();
        kernel->context = context;
        kernel->owned = std::move(owned);
        auto launch = std::make_unique<ccu_launch>();
        launch->context = context;
        launch->kernel = kernel.get();
        launch->stream = stream;

        const auto& kernelName = kernel->owned->selectedKernelName;
        rt::profiling::LaunchScope profile(
            context->profilingDevice, stream, kernelName.data(), static_cast<uint32_t>(kernelName.size()), selectedRank,
            selectedRankSize);
        status = normalizeStatus(context->backend->launch(
            context->backendContext, &kernel->owned->descriptor, kernel->owned->selectedKernelIndex, stream, schd,
            selectedDieId, arguments, argumentCount,
            backendExternalArguments.empty() ? nullptr : backendExternalArguments.data(),
            static_cast<uint32_t>(backendExternalArguments.size()), jitActions, jitActionCount,
            &launch->backendLaunch));
        if (!launch->backendLaunch) {
            return status == CCU_STATUS_SUCCESS ? CCU_STATUS_RUNTIME_ERROR : status;
        }

        if (status == CCU_STATUS_SUCCESS)
            profile.report();

        if (schd.cacheTag != 0)
            context->hasCachedKernel = true;
        launch->kernel = kernel.release();
        context->pendingLaunch = launch.release();
        return status;
    } catch (const std::bad_alloc&) {
        return CCU_STATUS_RESOURCE_EXHAUSTED;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

ccu_status_t ccu_compiler_submit(
    ccu_context_t* context, const ccu_kernel_descriptor_t* descriptor, void* stream, const uint64_t* arguments,
    uint32_t argumentCount, const ccu_external_arg_t* externalArguments, uint32_t externalArgumentCount)
{
    return ccu_compiler_submit_with_schedule(
        context, descriptor, HcomCcuSchd{}, stream, arguments, argumentCount, externalArguments, externalArgumentCount);
}

ccu_status_t ccu_context_bind_instance(ccu_context_t* context, ccu_instance_t* instance)
{
    if (!context || !instance || *instance == 0)
        return CCU_STATUS_INVALID_ARGUMENT;
    ccu_instance_t requested = *instance;
    std::lock_guard<std::mutex> contextLock(context->mutex);
    std::lock_guard<std::mutex> instanceLock(instanceRegistryMutex);
    auto it = instanceRegistry.find(requested);
    if (it != instanceRegistry.end() && it->second != context)
        return CCU_STATUS_BUSY;
    if (context->boundInstance != 0 && context->boundInstance != requested)
        return CCU_STATUS_BUSY;
    const ccu_status_t bindStatus = context->backend->bindInstance(context->backendContext, requested);
    if (bindStatus != CCU_STATUS_SUCCESS)
        return bindStatus;
    instanceRegistry[requested] = context;
    context->boundInstance = requested;
    *instance = requested;
    return CCU_STATUS_SUCCESS;
}

ccu_status_t ccu_compiler_submit_by_instance(
    ccu_instance_t instance, const ccu_kernel_descriptor_t* descriptor, HcomCcuSchd schd, void* stream,
    const uint64_t* arguments, uint32_t argumentCount, const ccu_external_arg_t* externalArguments,
    uint32_t externalArgumentCount)
{
    if (instance == 0)
        return CCU_STATUS_INVALID_ARGUMENT;
    if (schd.rankSize != 0 && schd.rankId >= schd.rankSize)
        return CCU_STATUS_INVALID_ARGUMENT;
    ccu_context_t* context = nullptr;
    ccu_status_t status = getOrCreateInstanceContext(instance, &context);
    if (status != CCU_STATUS_SUCCESS)
        return status;
    // HComm backend contexts start with the single-rank default. The launch
    // schedule is the authoritative source for distributed rank topology.
    if (schd.rankSize != 0) {
        std::lock_guard<std::mutex> lock(context->mutex);
        context->rank = schd.rankId;
        context->rankSize = schd.rankSize;
    } else if (schd.rankId != 0) {
        std::lock_guard<std::mutex> lock(context->mutex);
        if (schd.rankId >= context->rankSize)
            return CCU_STATUS_INVALID_ARGUMENT;
        context->rank = schd.rankId;
    }
    status = ccu_compiler_submit_with_schedule(
        context, descriptor, schd, stream, arguments, argumentCount, externalArguments, externalArgumentCount);
    if (status != CCU_STATUS_SUCCESS) {
        // These statuses mean this submission was rejected before creating a
        // launch. Do not retry cleanup of an existing pending launch here:
        // especially after recovery failure, that can replace the original
        // poisoned-context status with another recovery result.
        if (status == CCU_STATUS_BUSY || status == CCU_STATUS_CONTEXT_POISONED)
            return status;

        std::unique_lock<std::mutex> lock(context->mutex);
        const ccu_status_t cleanupStatus = cleanupPendingLaunchesLocked(context);
        const bool idle = context->pendingLaunch == nullptr;
        const bool poisoned = context->poisoned;
        lock.unlock();
        if (idle && !poisoned && context->runtimeOwned && !context->hasCachedKernel)
            (void)ccu_context_destroy(&context);
        if (cleanupStatus != CCU_STATUS_SUCCESS)
            return cleanupStatus;
    }
    return status;
}

ccu_status_t ccu_synchronize(ccu_instance_t instance, void* stream, uint64_t timeoutMs)
{
    if (instance == 0)
        return CCU_STATUS_INVALID_ARGUMENT;
    ccu_context_t* context = nullptr;
    {
        std::lock_guard<std::mutex> instanceLock(instanceRegistryMutex);
        auto it = instanceRegistry.find(instance);
        if (it == instanceRegistry.end())
            return CCU_STATUS_SUCCESS;
        context = it->second;
    }
    if (!context)
        return CCU_STATUS_SUCCESS;
    if (!stream)
        return CCU_STATUS_INVALID_ARGUMENT;
    try {
        std::unique_lock<std::mutex> lock(context->mutex);
        if (!context->pendingLaunch) {
            if (context->poisoned)
                return CCU_STATUS_CONTEXT_POISONED;
            if (context->runtimeOwned && !context->hasCachedKernel)
                return destroyContextLocked(context, lock, CCU_STATUS_SUCCESS);
            return CCU_STATUS_SUCCESS;
        }
        if (context->pendingLaunch->stream != stream)
            return CCU_STATUS_INVALID_ARGUMENT;

        ccu_launch* launch = context->pendingLaunch;
        const ccu_status_t syncStatus = synchronizeLocked(launch, timeoutMs);
        if (!launch->terminal)
            return syncStatus;
        const CleanupResult cleanup = cleanupLaunchLocked(launch);
        if (!cleanup.released)
            return cleanup.status;
        if (context->poisoned)
            return syncStatus;
        if (context->runtimeOwned && !context->hasCachedKernel)
            return destroyContextLocked(context, lock, syncStatus);
        return syncStatus;
    } catch (...) {
        return CCU_STATUS_RUNTIME_ERROR;
    }
}

const char* ccu_status_string(ccu_status_t status)
{
    if (status == CCU_STATUS_SUCCESS) {
        return "success";
    }
    if (status == CCU_STATUS_INVALID_ARGUMENT) {
        return "invalid argument";
    }
    if (status == CCU_STATUS_VERSION_MISMATCH) {
        return "version mismatch";
    }
    if (status == CCU_STATUS_INVALID_OBJECT) {
        return "invalid object";
    }
    if (status == CCU_STATUS_KERNEL_NOT_FOUND) {
        return "kernel not found";
    }
    if (status == CCU_STATUS_SCHEMA_MISMATCH) {
        return "schema mismatch";
    }
    if (status == CCU_STATUS_RESOURCE_EXHAUSTED) {
        return "resource exhausted";
    }
    if (status == CCU_STATUS_RUNTIME_ERROR) {
        return "runtime error";
    }
    if (status == CCU_STATUS_TIMEOUT_RECOVERED) {
        return "timeout recovered";
    }
    if (status == CCU_STATUS_RECOVERY_FAILED) {
        return "recovery failed";
    }
    if (status == CCU_STATUS_BUSY) {
        return "busy";
    }
    if (status == CCU_STATUS_CONTEXT_POISONED) {
        return "context poisoned";
    }
    return "unknown status";
}

} // extern "C"
#pragma GCC visibility pop
