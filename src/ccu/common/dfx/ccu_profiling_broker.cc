/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "ccu_profiling_broker.h"
#include "ccu_profiling_values.h"

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <condition_variable>
#include <vector>

#include "base/dlog_pub.h"
#include "runtime/rt_external_base.h"

namespace asc::ccu_profiling::common {
namespace {

constexpr int32_t kCcuLogModuleId = 5;
constexpr uint32_t kReportNonPersistent = 1U;
constexpr size_t kMaxTypeNameLength = 64U;
constexpr size_t kMaxRegisteredTypes = 16U;
constexpr const char* kProfApiLibraryName = "libprofapi.so";

// dlopen 句柄的 RAII 包装：构造时持有引用，析构时 dlclose。
// 失败路径靠析构自动释放，成功路径把所有权转移给函数表，与进程同生命周期。
struct DlCloser final {
    void operator()(void* handle) const noexcept
    {
        if (handle != nullptr) {
            // 忽略返回值：析构不允许失败，也没有可上报的错误通道。
            (void)dlclose(handle);
        }
    }
};

using DlHandle = std::unique_ptr<void, DlCloser>;

// 打开库并立即交给 RAII 管理，避免后续分支遗漏 dlclose。
DlHandle openLibrary(const char* name, int flags) noexcept { return DlHandle(dlopen(name, flags)); }

#define ASCCOMM_CCU_PROF_BROKER_LOG_ERROR(format, ...)                             \
    do {                                                                           \
        if (DlogRecord != nullptr) {                                               \
            dlog_error(kCcuLogModuleId, "[CcuProfBroker] " format, ##__VA_ARGS__); \
        }                                                                          \
    } while (false)

#define ASCCOMM_CCU_PROF_BROKER_LOG_INFO(format, ...)                                         \
    do {                                                                                      \
        if (DlogRecord != nullptr) {                                                          \
            DlogRecord(kCcuLogModuleId, DLOG_INFO, "[CcuProfBroker] " format, ##__VA_ARGS__); \
        }                                                                                     \
    } while (false)

// profapi 的函数表。加载成功后一次填满，之后只读，避免热路径反复 dlsym。
struct ProfApiTable final {
    // 保持库的引用：只要函数表还在被使用，符号地址就必须有效。
    DlHandle handle;
    int32_t (*registerCallback)(uint32_t moduleId, ProfCommandHandle handle) = nullptr;
    int32_t (*registerTypeInfo)(uint16_t level, uint32_t typeId, const char* typeName) = nullptr;
    int32_t (*reportAdditionalInfo)(uint32_t nonPersistent, const MsprofAdditionalInfo* data, uint32_t length) =
        nullptr;
    int32_t (*reportApi)(uint32_t nonPersistent, const MsprofApi* data) = nullptr;
    int32_t (*reportCompactInfo)(uint32_t nonPersistent, const MsprofCompactInfo* data, uint32_t length) = nullptr;
    uint64_t (*str2Id)(const char* text, size_t length) = nullptr;
    uint64_t (*sysCycleTime)() = nullptr;
};

// 只包含 task/stream 查询。句柄随函数表常驻：成功时与进程同生命周期，失败时由 RAII 释放。
struct RuntimeApiTable final {
    DlHandle handle;
    int32_t (*getTaskIdAndStreamId)(uint32_t* taskId, uint32_t* streamId) = nullptr;
};

constexpr const char* kRuntimeApiLibraryName = "libruntime.so";

// 类型登记的本地缓存，用于让 ensureTypeInfo 幂等。
struct TypeInfo final {
    uint16_t level = 0U;
    uint32_t typeId = 0U;
    char name[kMaxTypeNameLength] = {};
};

// 缓存里只存得下 kMaxTypeNameLength - 1 字节，比较时必须用同样的截断规则，
// 否则超长类型名每次都会判定为"未登记"，导致每次 launch 都重复向 profapi 登记。
size_t cachedTypeNameLength(const char* typeName) noexcept
{
    const size_t length = std::strlen(typeName);
    return length < kMaxTypeNameLength ? length : kMaxTypeNameLength - 1U;
}

// 加载 libprofapi.so 并解析全部接口。
bool loadProfApi(ProfApiTable& table) noexcept
{
    // RTLD_GLOBAL：profapi 内部的符号需要对进程内其他 dlopen 的库可见。
    DlHandle handle = openLibrary(kProfApiLibraryName, RTLD_NOW | RTLD_GLOBAL);
    if (!handle) {
        return false;
    }

    table.registerCallback =
        reinterpret_cast<decltype(table.registerCallback)>(dlsym(handle.get(), "MsprofRegisterCallback"));
    table.registerTypeInfo =
        reinterpret_cast<decltype(table.registerTypeInfo)>(dlsym(handle.get(), "MsprofRegTypeInfo"));
    table.reportAdditionalInfo =
        reinterpret_cast<decltype(table.reportAdditionalInfo)>(dlsym(handle.get(), "MsprofReportAdditionalInfo"));
    table.reportApi = reinterpret_cast<decltype(table.reportApi)>(dlsym(handle.get(), "MsprofReportApi"));
    table.reportCompactInfo =
        reinterpret_cast<decltype(table.reportCompactInfo)>(dlsym(handle.get(), "MsprofReportCompactInfo"));
    table.str2Id = reinterpret_cast<decltype(table.str2Id)>(dlsym(handle.get(), "MsprofStr2Id"));
    table.sysCycleTime = reinterpret_cast<decltype(table.sysCycleTime)>(dlsym(handle.get(), "MsprofSysCycleTime"));

    // 七个接口必须全部存在。缺任何一个都说明 profapi 版本不匹配，
    // 此时整体禁用，而不是让部分功能在运行中才失败。
    const bool complete = table.registerCallback != nullptr && table.registerTypeInfo != nullptr &&
                          table.reportAdditionalInfo != nullptr && table.reportApi != nullptr &&
                          table.reportCompactInfo != nullptr && table.str2Id != nullptr &&
                          table.sysCycleTime != nullptr;
    if (complete) {
        // 只有函数表完整时才转移句柄所有权；失败时局部 handle 自动 dlclose。
        table.handle = std::move(handle);
    }
    return complete;
}

// 加载 libruntime.so 并解析 task/stream 查询接口。
bool loadRuntimeApi(RuntimeApiTable& table) noexcept
{
    // 先用 RTLD_NOLOAD 复用进程里已加载的 libruntime.so：
    // 重复加载会产生第二份全局状态，导致 task/stream 查询结果与实际提交不一致。
    DlHandle handle = openLibrary(kRuntimeApiLibraryName, RTLD_NOW | RTLD_NOLOAD);
    if (!handle) {
        // 确实未加载时才真正加载。成功后句柄随函数表常驻，失败时自动 dlclose。
        handle = openLibrary(kRuntimeApiLibraryName, RTLD_NOW | RTLD_GLOBAL);
    }
    if (!handle) {
        return false;
    }

    table.getTaskIdAndStreamId =
        reinterpret_cast<decltype(table.getTaskIdAndStreamId)>(dlsym(handle.get(), "rtGetTaskIdAndStreamID"));
    if (table.getTaskIdAndStreamId == nullptr) {
        return false;
    }
    table.handle = std::move(handle);
    return true;
}

// 判断缓存条目与本次登记请求是否完全一致。
// typeName 先按缓存时的规则截断到临时缓冲，再整体 strcmp：
// 只比较前缀会让 "ccu_task" 误命中已缓存的 "ccu_task_info"，跳过本次注册。
bool sameTypeInfo(const TypeInfo& info, uint16_t level, uint32_t typeId, const char* typeName) noexcept
{
    if (info.level != level || info.typeId != typeId || typeName == nullptr) {
        return false;
    }
    char truncated[kMaxTypeNameLength] = {};
    const size_t copyLength = cachedTypeNameLength(typeName);
    std::memcpy(truncated, typeName, copyLength);
    truncated[copyLength] = '\0';
    return std::strcmp(info.name, truncated) == 0;
}

// A synchronous control callback must never wait for its own report.
thread_local uint32_t reportingDevice = UINT32_MAX;
thread_local bool cancelled = false;

// 注册给 msprof 的回调入口，转调单例的命令处理。
int32_t dispatchCommand(uint32_t rtType, void* data, uint32_t length) noexcept
{
    return detail::BrokerCallbackAccess::dispatch(rtType, data, length);
}

} // namespace

namespace detail {
int32_t BrokerCallbackAccess::dispatch(uint32_t rtType, void* data, uint32_t length) noexcept
{
    // 供友元结构体调用，使 handleCommand 可以保持 private。
    ProfilingBroker::instance().handleCommand(rtType, data, length);
    return 0;
}
} // namespace detail

std::atomic<bool> ProfilingBroker::collecting_{false};

struct ProfilingBroker::Impl final {
    // 三把锁的职责互不重叠，获取顺序固定为 commandMutex -> mutex，不能反过来：
    //   mutex         保护 profApi / subscribers / runtimeApi；
    //   initMutex     只用于串行化"首次加载 profapi + 注册回调"；
    //   commandMutex  串行化类型注册和命令广播，并让"订阅者入队"与"广播"互斥，
    //                 防止新订阅者入队后正好错过一次正在进行的广播。
    std::mutex mutex;
    std::mutex initMutex;
    std::recursive_mutex commandMutex;
    // ready 表示 profapi 已就绪，置位后不再回退；active 表示当前处于采集窗口内。
    std::atomic<bool> ready{false};
    std::atomic<bool> active{false};
    ProfApiTable profApi{};
    // runtime API 首次查询时加载，之后常驻；发布后函数表只读，
    // 热路径只读 runtimeApiReady 原子量即可，无需加锁。
    RuntimeApiTable runtimeApi{};
    std::atomic<bool> runtimeApiReady{false};
    std::vector<ProfCommandHandle> subscribers;
    struct Window {
        std::mutex reports;
        std::condition_variable idle;
        uint32_t readers = 0;
        uint64_t pending = 0;
        uint64_t completed = 0;
        uint64_t closing = 0;
        std::atomic<uint64_t> session{0};
        bool started = false; // protected by commandMutex
        uint64_t mask = 0;
    };
    std::array<Window, RT_PROF_MAX_DEV_NUM> windows{};
    uint64_t generation = 0;
    uint64_t commandSequence = 0;
    std::atomic<bool> taskReady{false};
    std::atomic<bool> dataReady{false};
    // Clear registrations only when the last collection window closes.
    std::array<TypeInfo, kMaxRegisteredTypes> registeredTypes{};
    size_t registeredTypeCount = 0U;
};

ProfilingBroker& ProfilingBroker::instance() noexcept
{
    static ProfilingBroker broker;
    return broker;
}

// 返回实际持有状态的 Impl，使头文件无需暴露成员细节。
ProfilingBroker::Impl& ProfilingBroker::impl() const noexcept
{
    static Impl state;
    return state;
}

// 挂接订阅者：首次调用时加载 profapi 并注册回调，采集已开启时补发 START。
bool ProfilingBroker::attach(const char* owner, ProfCommandHandle subscriber) noexcept
{
    if (subscriber == nullptr) {
        return false;
    }

    Impl& state = impl();

    ProfApiTable table;
    {
        std::lock_guard<std::mutex> initLock(state.initMutex);
        bool initializeBroker = false;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            initializeBroker = !state.ready.load(std::memory_order_acquire);
        }

        // 这里刻意不持有 mutex / commandMutex：profapi 可能在注册过程中同步回调
        // dispatchCommand，而 handleCommand 会去拿这两把锁，持锁注册会直接死锁。
        if (initializeBroker) {
            if (!loadProfApi(table)) {
                ASCCOMM_CCU_PROF_BROKER_LOG_ERROR(
                    "load libprofapi.so failed, owner[%s].", owner == nullptr ? "unknown" : owner);
                return false;
            }
            const int32_t ret = table.registerCallback(kProfModuleId, &dispatchCommand);
            if (ret != 0) {
                ASCCOMM_CCU_PROF_BROKER_LOG_ERROR("register callback failed, ret[%d].", ret);
                return false;
            }
            // 二次检查 ready：initMutex 保证了同一时刻只有一个线程执行初始化，
            // 但注册回调期间 ready 仍可能被前一个已完成的初始化置位。
            std::lock_guard<std::mutex> lock(state.mutex);
            if (!state.ready.load(std::memory_order_acquire)) {
                state.profApi = std::move(table);
                state.ready.store(true, std::memory_order_release);
                ASCCOMM_CCU_PROF_BROKER_LOG_INFO(
                    "profapi callback registered for owner[%s].", owner == nullptr ? "unknown" : owner);
            }
        }
    }

    std::unique_lock<std::recursive_mutex> commandLock(state.commandMutex);
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (!state.ready.load(std::memory_order_acquire)) {
            return false;
        }
        // 去重键是函数地址：同一个订阅者重复 attach 只保留一份。
        if (std::find(state.subscribers.begin(), state.subscribers.end(), subscriber) != state.subscribers.end()) {
            return true;
        }

        try {
            state.subscribers.push_back(subscriber);
        } catch (const std::bad_alloc&) {
            return false;
        }
    }

    // Replay the exact set of active devices, including different collection levels.
    rtProfCommandHandle_t command{};
    command.type = PROF_COMMANDHANDLE_TYPE_START;
    command.devNums = 1;
    for (uint32_t device = 0; device < state.windows.size(); ++device) {
        const auto& window = state.windows[device];
        if (!window.started) {
            continue;
        }
        command.devIdList[0] = device;
        command.profSwitch = window.mask;
        if (device == 0 && std::all_of(state.windows.begin(), state.windows.end(), [&](const auto& other) {
                return other.started && other.mask == window.mask;
            })) {
            command.devNums = 0;
        }
        (void)subscriber(RT_PROF_CTRL_SWITCH, &command, sizeof(command));
        if (command.devNums == 0) {
            break;
        }
    }
    return true;
}

// profapi 是否已就绪（不代表采集已开启）。
bool ProfilingBroker::available() const noexcept { return impl().ready.load(std::memory_order_acquire); }

// 是否处于采集窗口内（已就绪且收到 START、未收到 STOP）。
bool ProfilingBroker::enabled() const noexcept { return available() && impl().active.load(std::memory_order_acquire); }

bool ProfilingBroker::prepareTypes(bool dataPlane) noexcept
{
    Impl& state = impl();
    std::lock_guard<std::recursive_mutex> lock(state.commandMutex);
    constexpr uint16_t level = MSPROF_REPORT_HCCL_NODE_LEVEL;
    if (!state.taskReady.load()) {
        if (!ensureTypeInfo(level, kCcuTaskInfo, "ccu_task_info")) {
            return false;
        }
        state.taskReady.store(true);
    }
    if (dataPlane && !state.dataReady.load()) {
        if (!ensureTypeInfo(level, kCcuWaitSignalInfo, "ccu_wait_signal_info") ||
            !ensureTypeInfo(level, kCcuGroupInfo, "ccu_group_info") ||
            !ensureTypeInfo(level, kHcclTaskInfo, "hccl_info")) {
            return false;
        }
        state.dataReady.store(true);
    }
    return true;
}

uint64_t ProfilingBroker::sessionFor(uint32_t device, bool dataPlane) noexcept
{
    Impl& state = impl();
    if (device >= state.windows.size()) {
        return 0;
    }
    auto& window = state.windows[device];
    const uint64_t session = window.session.load();
    if (!session || (dataPlane ? state.dataReady : state.taskReady).load()) {
        return session;
    }
    // Only a failed registration or a concurrent START needs the slow path.
    std::lock_guard<std::recursive_mutex> lock(state.commandMutex);
    return window.session.load() == session && prepareTypes(dataPlane) ? session : 0;
}

bool ProfilingBroker::beginReport(uint32_t device, uint64_t session) noexcept
{
    Impl& state = impl();
    if (!session || device >= state.windows.size()) {
        return false;
    }
    auto& window = state.windows[device];
    if (reportingDevice != UINT32_MAX) {
        return false;
    }
    std::lock_guard<std::mutex> lock(window.reports);
    if (window.session.load() != session) {
        return false;
    }
    ++window.readers;
    reportingDevice = device;
    cancelled = false;
    return true;
}

void ProfilingBroker::endReport(uint32_t device) noexcept
{
    reportingDevice = UINT32_MAX;
    cancelled = false;
    auto& window = impl().windows[device];
    std::lock_guard<std::mutex> lock(window.reports);
    if (--window.readers == 0 && window.closing != window.completed) {
        window.completed = window.closing;
        window.session.store(window.pending);
        window.pending = 0;
        window.idle.notify_all();
    }
}

// 登记类型名，供 msprof 解析附加信息；重复登记幂等。
bool ProfilingBroker::ensureTypeInfo(uint16_t level, uint32_t typeId, const char* typeName) noexcept
{
    if (typeName == nullptr || typeName[0] == '\0') {
        return false;
    }

    Impl& state = impl();
    // "查重"和"插入"必须在同一把锁内完成：分开的话，两个线程同时登记同一类型
    // 会双双查重失败，导致 MsprofRegTypeInfo 被调用两次。
    std::lock_guard<std::recursive_mutex> lock(state.commandMutex);
    if (!state.ready.load(std::memory_order_acquire)) {
        return false;
    }
    for (size_t i = 0U; i < state.registeredTypeCount; ++i) {
        const TypeInfo& info = state.registeredTypes[i];
        if (sameTypeInfo(info, level, typeId, typeName)) {
            return true;
        }
    }
    if (state.registeredTypeCount >= kMaxRegisteredTypes) {
        return false;
    }
    const auto sequence = state.commandSequence;
    const int32_t ret = state.profApi.registerTypeInfo(level, typeId, typeName);
    if (sequence != state.commandSequence) {
        return false; // a synchronous nested command superseded registration
    }
    if (ret != 0) {
        ASCCOMM_CCU_PROF_BROKER_LOG_ERROR("register type failed, level[%u], type[%u], ret[%d].", level, typeId, ret);
        // 登记失败不写缓存，下次调用会重新向 profapi 登记。
        return false;
    }

    TypeInfo info{};
    info.level = level;
    info.typeId = typeId;
    const size_t nameLength = std::strlen(typeName);
    const size_t copyLength = nameLength < kMaxTypeNameLength ? nameLength : kMaxTypeNameLength - 1U;
    std::memcpy(info.name, typeName, copyLength);
    info.name[copyLength] = '\0';
    state.registeredTypes[state.registeredTypeCount] = info;
    ++state.registeredTypeCount;
    return true;
}

// 查询本次提交对应的 task/stream 编号。
bool ProfilingBroker::queryTaskAndStreamId(uint32_t& taskId, uint32_t& streamId) noexcept
{
    taskId = UINT32_MAX;
    streamId = UINT32_MAX;
    Impl& state = impl();
    if (!state.ready.load(std::memory_order_acquire)) {
        return false;
    }

    if (!state.runtimeApiReady.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (!state.runtimeApiReady.load(std::memory_order_acquire)) {
            RuntimeApiTable table;
            if (!loadRuntimeApi(table)) {
                return false;
            }
            state.runtimeApi = std::move(table);
            state.runtimeApiReady.store(true, std::memory_order_release);
        }
    }
    return state.runtimeApi.getTaskIdAndStreamId(&taskId, &streamId) == 0;
}

// 把字符串登记到 msprof 并返回哈希。
uint64_t ProfilingBroker::str2Id(const char* text, size_t length) noexcept
{
    const Impl& state = impl();
    if (!state.ready.load(std::memory_order_acquire) || text == nullptr) {
        return UINT64_MAX;
    }
    return state.profApi.str2Id(text, length);
}

// 返回 msprof 时基的当前时间戳。
uint64_t ProfilingBroker::sysCycleTime() noexcept
{
    const Impl& state = impl();
    return state.ready.load(std::memory_order_acquire) ? state.profApi.sysCycleTime() : 0U;
}

// 透传 API 耗时条。
bool ProfilingBroker::reportApi(const MsprofApi& data) noexcept
{
    const Impl& state = impl();
    return !cancelled && state.ready.load(std::memory_order_acquire) &&
           state.profApi.reportApi(kReportNonPersistent, &data) == 0;
}

// 透传附加信息（ccu_task_info、ccu_wait_signal_info、ccu_group_info、hccl_info 等）。
bool ProfilingBroker::reportAdditionalInfo(const MsprofAdditionalInfo& data) noexcept
{
    const Impl& state = impl();
    return !cancelled && state.ready.load(std::memory_order_acquire) &&
           state.profApi.reportAdditionalInfo(kReportNonPersistent, &data, sizeof(data)) == 0;
}

// 透传紧凑型附加信息。
bool ProfilingBroker::reportCompactInfo(const MsprofCompactInfo& data) noexcept
{
    const Impl& state = impl();
    return !cancelled && state.ready.load(std::memory_order_acquire) &&
           state.profApi.reportCompactInfo(kReportNonPersistent, &data, sizeof(data)) == 0;
}

// 处理 msprof 下发的 START/STOP，更新状态并广播给订阅者。
void ProfilingBroker::handleCommand(uint32_t rtType, void* data, uint32_t length) noexcept
{
    if (data == nullptr || length < sizeof(rtProfCommandHandle_t) || rtType != RT_PROF_CTRL_SWITCH) {
        ASCCOMM_CCU_PROF_BROKER_LOG_ERROR(
            "invalid command, rtType[%u], expect RT_PROF_CTRL_SWITCH[%u], data[%s], length[%u], minLength[%zu].",
            rtType, static_cast<uint32_t>(RT_PROF_CTRL_SWITCH), (data == nullptr ? "nullptr" : "valid"), length,
            sizeof(rtProfCommandHandle_t));
        return;
    }

    const auto* command = static_cast<const rtProfCommandHandle_t*>(data);
    const bool finalize = command->type == PROF_COMMANDHANDLE_TYPE_FINALIZE;
    if (!finalize && command->type != PROF_COMMANDHANDLE_TYPE_START && command->type != PROF_COMMANDHANDLE_TYPE_STOP) {
        return;
    }

    Impl& state = impl();
    // Serialize the full broadcast with replay. Callbacks may attach new subscribers
    // or register types, so do not hold the state mutex while calling them.
    std::unique_lock<std::recursive_mutex> commandLock(state.commandMutex);
    if (!finalize && command->devNums > RT_PROF_MAX_DEV_NUM) {
        return;
    }
    std::array<bool, RT_PROF_MAX_DEV_NUM> affected{};
    // Empty device list denotes a process-wide command.
    affected.fill(finalize || command->devNums == 0);
    std::array<uint64_t, RT_PROF_MAX_DEV_NUM> drains{};
    for (uint32_t i = 0; !finalize && i < command->devNums; ++i) {
        if (command->devIdList[i] < affected.size()) {
            affected[command->devIdList[i]] = true;
        } else {
            return;
        }
    }
    const auto sequence = ++state.commandSequence;
    const bool start = command->type == PROF_COMMANDHANDLE_TYPE_START;
    const bool l1 = start && (command->profSwitch & PROF_TASK_TIME_L1_MASK);
    bool active = false;
    bool anyL1 = false;
    for (size_t i = 0; i < affected.size(); ++i) {
        auto& window = state.windows[i];
        if (affected[i]) {
            window.started = start;
            window.mask = start ? command->profSwitch : 0;
            if (!l1) {
                // Close admission before waiting. In-flight reporters never take
                // commandMutex or the type registry lock.
                std::lock_guard<std::mutex> lock(window.reports);
                window.session.store(0);
                window.pending = 0;
                if (window.readers) {
                    drains[i] = ++window.closing;
                }
                if (reportingDevice == i) {
                    cancelled = true;
                }
            }
        }
        active |= window.started;
        anyL1 |= (window.mask & PROF_TASK_TIME_L1_MASK) != 0;
    }
    state.active.store(active);
    if (!anyL1) {
        state.registeredTypeCount = 0;
        state.taskReady.store(false);
        state.dataReady.store(false);
    }

    const size_t count = state.subscribers.size();
    // Reentrant attach can grow the vector. Copy one pointer at a time and
    // leave new subscribers to attach's replay path.
    for (size_t i = 0; i < count; ++i) {
        const auto subscriber = state.subscribers[i];
        (void)subscriber(RT_PROF_CTRL_SWITCH, data, length);
        if (sequence != state.commandSequence) {
            break;
        }
    }
    if (l1) {
        for (size_t i = 0; i < affected.size(); ++i) {
            if (affected[i] && (state.windows[i].mask & PROF_TASK_TIME_L1_MASK) && !state.windows[i].session.load()) {
                auto& window = state.windows[i];
                std::lock_guard<std::mutex> lock(window.reports);
                if (window.closing != window.completed) {
                    window.pending = ++state.generation;
                } else if (!window.session.load()) {
                    window.session.store(++state.generation);
                }
            }
        }
    }
    if (sequence == state.commandSequence) {
        collecting_.store(anyL1, std::memory_order_release);
    }
    commandLock.unlock();
    // Wait only for the closed generation. A concurrent restart is published
    // by the last writer, and cannot prolong this STOP. Nested commands defer
    // draining to endReport to avoid circular waits between reporting threads.
    if (!l1 && reportingDevice == UINT32_MAX) {
        for (size_t i = 0; i < drains.size(); ++i) {
            if (drains[i]) {
                auto& window = state.windows[i];
                std::unique_lock<std::mutex> lock(window.reports);
                window.idle.wait(lock, [&] { return window.completed >= drains[i]; });
            }
        }
    }
}

namespace {
#ifdef ASCCOMM_CCU_EARLY_PROFILING
// Observe commands at load time and defer type registration until first use.
int32_t observe(uint32_t, void*, uint32_t) noexcept { return 0; }
const bool observing = ProfilingBroker::instance().attach("ccu-owner", observe);
#endif

int32_t onLaunchCommand(uint32_t, void* data, uint32_t) noexcept
{
    const auto& cmd = *static_cast<const rtProfCommandHandle_t*>(data);
    if (cmd.type == PROF_COMMANDHANDLE_TYPE_START && (cmd.profSwitch & PROF_TASK_TIME_L1_MASK)) {
        (void)ProfilingBroker::instance().prepareTypes(false);
    }
    return 0;
}

uint64_t launchSession(uint32_t device) noexcept
{
    static std::atomic<bool> attached{false};
    if (!attached.load(std::memory_order_acquire)) {
        if (!ProfilingBroker::instance().attach("ccu-2.0-runtime", onLaunchCommand)) {
            return 0;
        }
        attached.store(true, std::memory_order_release);
    }
    return ProfilingBroker::instance().sessionFor(device, false);
}
} // namespace

extern "C" __attribute__((visibility("default"))) const BrokerApiV2* AscCommCcuProfilingV2() noexcept
{
    static const BrokerApiV2 api{
        launchSession,
        [](uint32_t device, uint64_t session) noexcept {
            return ProfilingBroker::instance().beginReport(device, session);
        },
        [](uint32_t device) noexcept { ProfilingBroker::instance().endReport(device); },
        [](uint32_t& task, uint32_t& stream) noexcept {
            return ProfilingBroker::instance().queryTaskAndStreamId(task, stream);
        },
        [](const char* name, size_t len) noexcept { return ProfilingBroker::instance().str2Id(name, len); },
        []() noexcept { return ProfilingBroker::instance().sysCycleTime(); },
        [](const MsprofApi& data) noexcept { return ProfilingBroker::instance().reportApi(data); },
        [](const MsprofAdditionalInfo& data) noexcept {
            return ProfilingBroker::instance().reportAdditionalInfo(data);
        },
    };
    return &api;
}

} // namespace asc::ccu_profiling::common
