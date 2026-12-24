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

#include <sys/syscall.h>
#include <unistd.h>
#include <dlfcn.h>

#include <algorithm>
#include <cstring>

#include "common/dfx/ccu_profiling_broker.h"
#include "common/dfx/ccu_profiling_values.h"
#include "profiling/aprof_pub.h"
#include "runtime/rt_external_base.h"

namespace ccu::runtime::profiling {
namespace {

// 协议常量定义在公共头，与 1.0 数据面共用；这里引入短名，保持调用点可读。
using asc::ccu_profiling::common::kCcuTaskInfo;
using asc::ccu_profiling::common::kInvalidU16;
using asc::ccu_profiling::common::kInvalidU32;
using asc::ccu_profiling::common::kInvalidU64;
using asc::ccu_profiling::common::kInvalidU8;
using asc::ccu_profiling::common::kWorkFlowModeOpBase;

// ccu_task_info 的 payload 布局，msprof 侧按相同布局解析，属于跨组件二进制契约，
// 字段顺序和宽度不能单方面调整。
struct MsprofCcuTaskInfo {
    uint8_t version;
    uint8_t workFlowMode;
    uint64_t itemId;
    uint64_t groupName;
    uint32_t rankId;
    uint32_t rankSize;
    uint16_t streamId;
    uint32_t taskId;
    uint8_t dieId;
    uint8_t missionId;
    uint16_t instrId;
};
static_assert(sizeof(MsprofCcuTaskInfo) <= MSPROF_ADDTIONAL_INFO_DATA_LENGTH);

using asc::ccu_profiling::common::AscCommCcuProfilingV2;
using asc::ccu_profiling::common::BrokerApiV2;

// Keep the owner loaded for the lifetime of the callbacks. No private fallback
// broker: a missing or incompatible DSO disables profiling only.
const BrokerApiV2* loadBroker() noexcept
{
#ifndef ASCCOMM_CCU_PROFILING_LIB
#define ASCCOMM_CCU_PROFILING_LIB "libasccomm_ccu.so"
#endif
    // Retain a reference so msprof callbacks stay valid.
    void* handle = dlopen(ASCCOMM_CCU_PROFILING_LIB, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        return nullptr;
    }
    const auto getApi = reinterpret_cast<decltype(&AscCommCcuProfilingV2)>(dlsym(handle, "AscCommCcuProfilingV2"));
    if (!getApi) {
        (void)dlclose(handle);
        return nullptr;
    }
    return getApi();
}

#ifdef ASCCOMM_CCU_EARLY_PROFILING
// Observe device commands before first context creation. Retry a failed
// preload once at first use when the application's loader is ready.
const auto* const earlyOwner = loadBroker();
#else
constexpr const BrokerApiV2* earlyOwner = nullptr;
#endif

const BrokerApiV2* brokerApi() noexcept
{
    static const BrokerApiV2* const api = earlyOwner ? earlyOwner : loadBroker();
    return api;
}

// 用系统线程号而非 pthread 自编号，才能与 msprof 侧的线程轨道对上。
uint32_t currentThreadId() noexcept { return static_cast<uint32_t>(::syscall(SYS_gettid)); }

// 在给定长度内提取 kernel 展示名，去掉参数列表和命名空间。
void getDisplayKernelName(const LaunchContext& context, char (&display)[LaunchContext::maxKernelNameLength]) noexcept
{
    const char* name = context.kernelName;
    uint32_t length = context.kernelNameLength;
    if (name == nullptr || length == 0U) {
        std::memcpy(display, "ccu_kernel", sizeof("ccu_kernel"));
        return;
    }

    length = std::min(length, LaunchContext::maxKernelNameCopyLength);
    // 先按 '\0' 收缩，再找 '('：顺序不能反，否则找 '(' 时可能越过字符串真实结尾。
    const void* terminator = std::memchr(name, '\0', length);
    if (terminator != nullptr) {
        length = static_cast<uint32_t>(static_cast<const char*>(terminator) - name);
    }
    const void* parameters = std::memchr(name, '(', length);
    if (parameters != nullptr) {
        length = static_cast<uint32_t>(static_cast<const char*>(parameters) - name);
    }

    uint32_t begin = 0U;
    if (length >= 2U) {
        // 从尾部倒序找 "::"，只保留最后一段命名空间之后的名字。
        for (uint32_t end = length; end > 2U; --end) {
            if (name[end - 1U] == ':' && name[end - 2U] == ':') {
                begin = end;
                break;
            }
        }
        if (begin == 0U && name[0] == ':' && name[1] == ':') {
            begin = 2U;
        }
    }
    length -= begin;
    std::memcpy(display, name + begin, length);
    display[length] = '\0';
}

// 上报 Node@launch 耗时条。
bool reportNodeApi(const LaunchContext& context, uint32_t threadId, uint64_t itemId) noexcept
{
    MsprofApi report{};
    report.level = static_cast<uint16_t>(MSPROF_REPORT_NODE_LEVEL);
    report.type = MSPROF_REPORT_NODE_LAUNCH_TYPE;
    report.threadId = threadId;
    report.beginTime = context.beginTime;
    report.endTime = context.endTime;
    report.itemId = itemId;
    return brokerApi()->reportApi(report);
}

// 上报 ccu_task_info 身份信息。
bool reportLaunchTaskInfo(
    const LaunchContext& context, uint32_t threadId, uint64_t itemId, const LaunchContext::Task& task) noexcept
{
    MsprofAdditionalInfo report{};
    report.level = static_cast<uint16_t>(MSPROF_REPORT_HCCL_NODE_LEVEL);
    report.type = kCcuTaskInfo;
    report.threadId = threadId;
    report.dataLen = sizeof(MsprofCcuTaskInfo);
    report.timeStamp = context.endTime;

    auto* payload = reinterpret_cast<MsprofCcuTaskInfo*>(report.data);
    payload->version = 0U;
    payload->workFlowMode = kWorkFlowModeOpBase;
    payload->itemId = itemId;
    payload->groupName = kInvalidU64;
    payload->rankId = context.rankId;
    payload->rankSize = context.rankSize == 0U ? kInvalidU32 : context.rankSize;
    payload->streamId = static_cast<uint16_t>(task.stream);
    payload->taskId = task.id;
    payload->dieId = task.dieId;
    payload->missionId = task.missionId;
    payload->instrId = task.instrId;
    return brokerApi()->reportAdditionalInfo(report);
}

} // namespace

uint64_t currentSession(uint32_t device) noexcept { return brokerApi() ? brokerApi()->launchSession(device) : 0U; }

bool isReportReady() noexcept { return currentSession() != 0U; }

// 返回 msprof 时基时间戳。
uint64_t sysCycleTime() noexcept { return brokerApi() ? brokerApi()->sysCycleTime() : 0U; }

namespace {
// Only the calling thread uses these bindings. The joined worker receives
// its launch explicitly, so it never depends on the caller's thread locals.
thread_local DeviceCapture* deviceCapture = nullptr;
thread_local LaunchScope* activeLaunch = nullptr;
} // namespace

DeviceCapture::DeviceCapture() noexcept : previous_(deviceCapture) { deviceCapture = this; }
DeviceCapture::~DeviceCapture() { deviceCapture = previous_; }

void DeviceCapture::record(uint32_t device) noexcept
{
    if (deviceCapture) {
        deviceCapture->device_ = device;
        deviceCapture = nullptr;
    }
}

LaunchScope::LaunchScope(
    uint32_t device, void* stream, const char* name, uint32_t length, uint32_t rank, uint32_t size) noexcept
    : previous_(activeLaunch), stream_(stream)
{
    activeLaunch = nullptr;
    context_.device = device;
    context_.session = currentSession(device);
    if (!context_.session)
        return;
    context_.kernelName = name;
    context_.kernelNameLength = length;
    context_.rankId = rank;
    context_.rankSize = size;
    activeLaunch = this;
}

LaunchScope::~LaunchScope() { activeLaunch = previous_; }

LaunchContext* LaunchScope::take(uint32_t device, void* stream) noexcept
{
    auto* scope = activeLaunch;
    if (!scope || scope->context_.device != device || scope->stream_ != stream)
        return nullptr;
    activeLaunch = nullptr;
    return &scope->context_;
}

void LaunchScope::report() noexcept
{
    if (context_.submitted) {
        reportLaunchAfterSubmit(context_);
        context_.submitted = false;
    }
}

void LaunchContext::beginSubmission() noexcept
{
    submitThreadId = currentThreadId();
    beginTime = sysCycleTime();
}

void LaunchContext::finishSubmission() noexcept
{
    endTime = sysCycleTime();
    submitted = true;
}

void LaunchContext::captureTask(uint8_t dieId, uint32_t missionId, uint32_t kernelInstrBase) noexcept
{
    Task task{};
    if (!brokerApi() || !brokerApi()->queryTaskAndStreamId(task.id, task.stream) || task.id == kInvalidU32 ||
        task.stream >= kInvalidU16) {
        return;
    }
    task.dieId = dieId;
    task.missionId = missionId < kInvalidU8 ? static_cast<uint8_t>(missionId) : kInvalidU8;
    task.instrId = kernelInstrBase < kInvalidU16 ? static_cast<uint16_t>(kernelInstrBase) : kInvalidU16;
    try {
        tasks.push_back(task);
    } catch (...) {
        // Profiling allocation failure must not change communication status.
    }
}

// 提交成功后上报 Node@launch 与 ccu_task_info 两条记录。
void reportLaunchAfterSubmit(const LaunchContext& context) noexcept
{
    const auto* api = brokerApi();
    if (!context.submitted || !api || !api->beginReport(context.device, context.session)) {
        return;
    }
    struct ReportGuard {
        const BrokerApiV2* owner;
        uint32_t device;
        ~ReportGuard() { owner->endReport(device); }
    } guard{api, context.device};

    char display[LaunchContext::maxKernelNameLength] = {};
    getDisplayKernelName(context, display);
    // 同一次 launch 的所有任务与 Node 记录共用 itemId。
    const uint64_t itemId = brokerApi()->str2Id(display, std::strlen(display));
    const uint32_t threadId = context.submitThreadId;
    // Node@launch 失败就不再报 ccu_task_info：否则会出现有身份、无耗时的孤儿记录。
    if (!reportNodeApi(context, threadId, itemId)) {
        return;
    }

    for (const auto& task : context.tasks) {
        (void)reportLaunchTaskInfo(context, threadId, itemId, task);
    }
}

} // namespace ccu::runtime::profiling
