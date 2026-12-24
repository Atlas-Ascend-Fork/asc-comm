/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#ifndef ASC_COMM_CCU_PROFILING_BROKER_H
#define ASC_COMM_CCU_PROFILING_BROKER_H

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "profiling/aprof_pub.h"

namespace asc::ccu_profiling::common {

// Private, versioned entry point for the static runtime. Only libasccomm_ccu.so owns state.
struct BrokerApiV2 {
    uint64_t (*launchSession)(uint32_t device) noexcept;
    bool (*beginReport)(uint32_t device, uint64_t session) noexcept;
    void (*endReport)(uint32_t device) noexcept;
    bool (*queryTaskAndStreamId)(uint32_t&, uint32_t&) noexcept;
    uint64_t (*str2Id)(const char*, size_t) noexcept;
    uint64_t (*sysCycleTime)() noexcept;
    bool (*reportApi)(const MsprofApi&) noexcept;
    bool (*reportAdditionalInfo)(const MsprofAdditionalInfo&) noexcept;
};

extern "C" const BrokerApiV2* AscCommCcuProfilingV2() noexcept;

// msprof 的 module id。1.0 与 2.0 共用同一个编号，因此整个进程只能注册一次回调，
// 这也是 broker 必须做成单例的原因。
constexpr uint32_t kProfModuleId = 3U;

namespace detail {
struct BrokerCallbackAccess;
} // namespace detail

// 1.0 数据面与 2.0 runtime 共用的 msprof 通道。
//
// 职责边界：只负责 profapi/runtime 的加载、命令收发与数据转发，
// 不关心上报内容——各订阅者自己决定报什么、什么时候报。
//
// 可用性：libprofapi.so 只在装了 msprof 的机器上存在，加载失败只关闭 profiling，
// 不影响通信功能。
class ProfilingBroker {
public:
    ProfilingBroker(const ProfilingBroker&) = delete;
    ProfilingBroker& operator=(const ProfilingBroker&) = delete;

    static ProfilingBroker& instance() noexcept;

    bool attach(const char* owner, ProfCommandHandle subscriber) noexcept;
    bool available() const noexcept;
    bool enabled() const noexcept;
    static bool collecting() noexcept { return collecting_.load(std::memory_order_acquire); }

    // Type registrations are shared across devices. Collection windows are not.
    bool prepareTypes(bool dataPlane) noexcept;
    uint64_t sessionFor(uint32_t device, bool dataPlane) noexcept;
    bool beginReport(uint32_t device, uint64_t session) noexcept;
    void endReport(uint32_t device) noexcept;

    bool ensureTypeInfo(uint16_t level, uint32_t typeId, const char* typeName) noexcept;
    bool queryTaskAndStreamId(uint32_t& taskId, uint32_t& streamId) noexcept;

    uint64_t str2Id(const char* text, size_t length) noexcept;
    uint64_t sysCycleTime() noexcept;

    bool reportApi(const MsprofApi& data) noexcept;
    bool reportAdditionalInfo(const MsprofAdditionalInfo& data) noexcept;
    bool reportCompactInfo(const MsprofCompactInfo& data) noexcept;

private:
    static std::atomic<bool> collecting_;
    ProfilingBroker() = default;
    ~ProfilingBroker() = default;

    struct Impl;
    Impl& impl() const noexcept;

    void handleCommand(uint32_t rtType, void* data, uint32_t length) noexcept;

    friend struct detail::BrokerCallbackAccess;
};

namespace detail {
struct BrokerCallbackAccess final {
    static int32_t dispatch(uint32_t rtType, void* data, uint32_t length) noexcept;
};
} // namespace detail

} // namespace asc::ccu_profiling::common

#endif // ASC_COMM_CCU_PROFILING_BROKER_H
