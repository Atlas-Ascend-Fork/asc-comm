/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_EXPERIMENTAL_LAUNCH_PROFILING_H
#define CCU_EXPERIMENTAL_LAUNCH_PROFILING_H

#include <cstdint>
#include <vector>

namespace ccu::runtime::profiling {

// 一次 launch 中 runtime 采集到的信息，由 ccu_runtime.cpp 填充。
// kernelName 借用运行时持有的 ELF 资源名称，读取范围由 kernelNameLength 限定。
struct LaunchContext {
    static constexpr uint32_t maxKernelNameLength = 128U;
    static constexpr uint32_t maxKernelNameCopyLength = maxKernelNameLength - 1U;

    struct Task {
        uint32_t id;
        uint32_t stream;
        uint8_t dieId;
        uint8_t missionId;
        uint16_t instrId;
    };
    // The worker times and captures the whole batch. The caller reports after join.
    std::vector<Task> tasks;
    bool submitted = false;
    uint32_t device = 0U;
    uint64_t session = 0U;
    uint32_t submitThreadId = 0U;
    void beginSubmission() noexcept;
    void finishSubmission() noexcept;
    void captureTask(uint8_t dieId, uint32_t missionId, uint32_t kernelInstrBase) noexcept;

    const char* kernelName = nullptr;
    uint32_t kernelNameLength = 0U;
    // 来自运行上下文，由 <<<>>> 传入的 schd 决定。
    uint32_t rankId = 0U;
    uint32_t rankSize = 0U;
    // 均为 msprof 时基。beginTime 在提交前采样，endTime 在提交成功后采样。
    uint64_t beginTime = 0U;
    uint64_t endTime = 0U;
};

// 判断是否需要上报，首次调用时挂接 msprof 订阅者。
uint64_t currentSession(uint32_t device = 0) noexcept;
bool isReportReady() noexcept;
// 取 msprof 时基的当前时间戳。
uint64_t sysCycleTime() noexcept;
// 提交成功后上报 Node@launch 与 ccu_task_info。
void reportLaunchAfterSubmit(const LaunchContext& context) noexcept;

// Capture the device selected by AOT while the backend creates this context.
class DeviceCapture {
public:
    DeviceCapture() noexcept;
    ~DeviceCapture();
    DeviceCapture(const DeviceCapture&) = delete;
    DeviceCapture& operator=(const DeviceCapture&) = delete;
    static void record(uint32_t device) noexcept;
    uint32_t device() const noexcept { return device_; }

private:
    DeviceCapture* previous_;
    uint32_t device_ = UINT32_MAX;
};

class LaunchScope {
public:
    LaunchScope(
        uint32_t device, void* stream, const char* name, uint32_t length, uint32_t rank, uint32_t size) noexcept;
    ~LaunchScope();
    LaunchScope(const LaunchScope&) = delete;
    LaunchScope& operator=(const LaunchScope&) = delete;
    static LaunchContext* take(uint32_t device, void* stream) noexcept;
    void report() noexcept;

private:
    LaunchScope* previous_;
    void* stream_;
    LaunchContext context_{};
};

} // namespace ccu::runtime::profiling

#endif // CCU_EXPERIMENTAL_LAUNCH_PROFILING_H
