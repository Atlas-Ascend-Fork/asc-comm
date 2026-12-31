/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <cstdint>
#include <condition_variable>
#include <chrono>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "profiling/aprof_pub.h"
#include "runtime/rt_external_base.h"

namespace {
struct Event {
    std::string kind;
    uint32_t number = 0U;
    uint64_t value = 0U;
    uint32_t level = 0U;
    uint32_t type = 0U;
    uint32_t threadId = 0U;
    uint32_t dataLen = 0U;
    uint64_t beginTime = 0U;
    uint64_t endTime = 0U;
    uint64_t timeStamp = 0U;
    uint64_t itemId = 0U;
    uint32_t task = UINT32_MAX;
    uint16_t stream = UINT16_MAX;
    uint8_t die = UINT8_MAX;
    uint8_t mission = UINT8_MAX;
    uint16_t instr = UINT16_MAX;
    std::string text;
};

std::mutex gMutex;
ProfCommandHandle gCallback = nullptr;
std::vector<Event> gEvents;
int32_t gRegisterTypeResult = 0;
uint64_t gItemId = 12345U;
uint64_t gNextCycle = 67890U;
uint64_t gCycleStep = 0U;
uint32_t gFailedTask = UINT32_MAX;
int32_t gRegisterCallbackResult = 0;
uint32_t failType = UINT32_MAX;
uint32_t failures = 0;
std::mutex reportMutex;
std::condition_variable reportCv;
std::atomic<bool> nestedStop{false};
std::atomic<bool> stopDuringType{false};
bool blockReport = false;
bool entered = false;
// 首次 registerCallback 的闸门：用于构造"线程 A 正在注册、线程 B 已进入 attach"的窗口。
std::mutex gGateMutex;
std::condition_variable gGateCv;
bool gGateArmed = false;
bool gGateRelease = false;
int gGateHits = 0;
} // namespace

extern "C" {
__attribute__((visibility("default"))) void FakeStopDuringType() { stopDuringType.store(true); }
__attribute__((visibility("default"))) void FakeNestedStop() { nestedStop.store(true); }
__attribute__((visibility("default"))) uint32_t FakeProfApiTask(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].task : UINT32_MAX;
}

__attribute__((visibility("default"))) uint32_t FakeProfApiStream(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].stream : UINT32_MAX;
}

__attribute__((visibility("default"))) bool FakeProfApiMatchesTaskIdentity(
    std::size_t index, uint8_t die, uint8_t mission, uint16_t instr)
{
    std::lock_guard<std::mutex> lock(gMutex);
    if (index >= gEvents.size())
        return false;
    const auto& event = gEvents[index];
    return event.die == die && event.mission == mission && event.instr == instr;
}

__attribute__((visibility("default"))) void FakeProfApiArmRegisterGate()
{
    std::lock_guard<std::mutex> lock(gGateMutex);
    gGateArmed = true;
    gGateRelease = false;
    gGateHits = 0;
}

__attribute__((visibility("default"))) void FakeProfApiWaitRegisterGate()
{
    std::unique_lock<std::mutex> lock(gGateMutex);
    gGateCv.wait(lock, [] { return gGateHits > 0; });
}

__attribute__((visibility("default"))) void FakeProfApiReleaseRegisterGate()
{
    std::lock_guard<std::mutex> lock(gGateMutex);
    gGateRelease = true;
    gGateCv.notify_all();
}

__attribute__((visibility("default"))) int FakeProfApiRegisterGateHits()
{
    std::lock_guard<std::mutex> lock(gGateMutex);
    return gGateHits;
}

__attribute__((visibility("default"))) void FakeProfApiReset(int32_t registerTypeResult)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gCallback = nullptr;
    gEvents.clear();
    gRegisterTypeResult = registerTypeResult;
    gItemId = 12345U;
    gNextCycle = 67890U;
    gCycleStep = 0U;
    gFailedTask = UINT32_MAX;
}

__attribute__((visibility("default"))) void FakeProfApiSetItemId(uint64_t id)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gItemId = id;
}

__attribute__((visibility("default"))) void FakeProfApiSetClock(uint64_t start, uint64_t step)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gNextCycle = start;
    gCycleStep = step;
}

__attribute__((visibility("default"))) void FakeProfApiFailTaskReport(uint32_t task)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gFailedTask = task;
}

__attribute__((visibility("default"))) void FakeProfApiSetRegisterTypeResult(int32_t result)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gRegisterTypeResult = result;
}

__attribute__((visibility("default"))) void FakeProfApiSetRegisterCallbackResult(int32_t result)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gRegisterCallbackResult = result;
}

__attribute__((visibility("default"))) void FakeFailType(uint32_t type, uint32_t count)
{
    std::lock_guard<std::mutex> lock(gMutex);
    failType = type;
    failures = count;
}

__attribute__((visibility("default"))) void FakeBlockReport(bool block)
{
    std::lock_guard<std::mutex> lock(reportMutex);
    blockReport = block;
    entered = false;
    reportCv.notify_all();
}

__attribute__((visibility("default"))) bool FakeWaitForReport()
{
    std::unique_lock<std::mutex> lock(reportMutex);
    return reportCv.wait_for(lock, std::chrono::seconds(3), [] { return entered; });
}

__attribute__((visibility("default"))) void FakeDeviceCommand(uint32_t type, uint64_t profSwitch, uint32_t device)
{
    ProfCommandHandle callback = nullptr;
    {
        std::lock_guard<std::mutex> lock(gMutex);
        callback = gCallback;
    }
    if (callback == nullptr) {
        return;
    }
    rtProfCommandHandle_t command{};
    if (device != UINT32_MAX) {
        command.devNums = 1;
        command.devIdList[0] = device;
    }
    command.type = type;
    command.profSwitch = profSwitch;
    callback(RT_PROF_CTRL_SWITCH, &command, sizeof(command));
}

__attribute__((visibility("default"))) void FakeProfApiCommand(uint32_t type, uint64_t profSwitch)
{
    FakeDeviceCommand(type, profSwitch, UINT32_MAX);
}

__attribute__((visibility("default"))) const char* FakeProfApiEvent(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].kind.c_str() : nullptr;
}

__attribute__((visibility("default"))) uint32_t FakeProfApiEventNumber(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].number : 0U;
}

__attribute__((visibility("default"))) uint64_t FakeProfApiEventValue(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].value : 0U;
}

__attribute__((visibility("default"))) uint32_t FakeProfApiEventLevel(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].level : 0U;
}

__attribute__((visibility("default"))) uint32_t FakeProfApiEventType(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].type : 0U;
}

__attribute__((visibility("default"))) uint32_t FakeProfApiEventThreadId(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].threadId : 0U;
}

__attribute__((visibility("default"))) uint32_t FakeProfApiEventDataLen(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].dataLen : 0U;
}

__attribute__((visibility("default"))) uint64_t FakeProfApiEventBeginTime(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].beginTime : 0U;
}

__attribute__((visibility("default"))) uint64_t FakeProfApiEventEndTime(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].endTime : 0U;
}

__attribute__((visibility("default"))) uint64_t FakeProfApiEventTimeStamp(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].timeStamp : 0U;
}

__attribute__((visibility("default"))) uint64_t FakeProfApiEventItemId(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].itemId : 0U;
}

__attribute__((visibility("default"))) const char* FakeProfApiEventText(std::size_t index)
{
    std::lock_guard<std::mutex> lock(gMutex);
    return index < gEvents.size() ? gEvents[index].text.c_str() : nullptr;
}

__attribute__((visibility("default"))) std::size_t FakeProfApiEventCount()
{
    std::lock_guard<std::mutex> lock(gMutex);
    return gEvents.size();
}

__attribute__((visibility("default"))) void FakeProfApiClearEvents()
{
    std::lock_guard<std::mutex> lock(gMutex);
    gEvents.clear();
}

__attribute__((visibility("default"))) int32_t MsprofRegisterCallback(uint32_t moduleId, ProfCommandHandle handle)
{
    {
        // 闸门在 armed 后的每一次调用上都阻塞，直到被放行。
        std::unique_lock<std::mutex> gateLock(gGateMutex);
        if (gGateArmed) {
            ++gGateHits;
            gGateCv.notify_all();
            gGateCv.wait(gateLock, [] { return gGateRelease; });
        }
    }
    std::lock_guard<std::mutex> lock(gMutex);
    if (gRegisterCallbackResult == 0) {
        gCallback = handle;
    }
    Event event;
    event.kind = "register_callback";
    event.number = moduleId;
    gEvents.push_back(std::move(event));
    return gRegisterCallbackResult;
}

__attribute__((visibility("default"))) int32_t MsprofRegTypeInfo(uint16_t level, uint32_t typeId, const char* typeName)
{
    if (stopDuringType.exchange(false)) {
        FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0, 0);
    }
    std::lock_guard<std::mutex> lock(gMutex);
    Event event;
    event.kind = "register_type";
    event.number = typeId;
    event.value = level;
    event.level = level;
    event.type = typeId;
    event.text = typeName == nullptr ? "" : typeName;
    gEvents.push_back(std::move(event));
    if (failType == typeId && failures > 0) {
        --failures;
        return -1;
    }
    return gRegisterTypeResult;
}

__attribute__((visibility("default"))) int32_t
MsprofReportAdditionalInfo(uint32_t nonPersistent, const VOID_PTR data, uint32_t length)
{
    std::lock_guard<std::mutex> lock(gMutex);
    const auto* info = static_cast<const MsprofAdditionalInfo*>(data);
    Event event;
    event.kind = "report_additional";
    event.number = nonPersistent;
    event.value = length;
    if (info != nullptr) {
        event.level = info->level;
        event.type = info->type;
        event.threadId = info->threadId;
        event.dataLen = info->dataLen;
        event.timeStamp = info->timeStamp;
        if (info->type == 14U && info->dataLen == 48U) {
            // Decode the wire offsets independently of the production struct.
            const auto* bytes = reinterpret_cast<const uint8_t*>(info->data);
            std::memcpy(&event.itemId, bytes + 8, sizeof(event.itemId));
            std::memcpy(&event.stream, bytes + 32, sizeof(event.stream));
            std::memcpy(&event.task, bytes + 36, sizeof(event.task));
            event.die = bytes[40];
            event.mission = bytes[41];
            std::memcpy(&event.instr, bytes + 42, sizeof(event.instr));
        }
    }
    const bool fail = gFailedTask != UINT32_MAX && event.task == gFailedTask;
    if (fail)
        event.kind = "failed_additional";
    gEvents.push_back(std::move(event));
    return fail ? -1 : 0;
}

__attribute__((visibility("default"))) int32_t MsprofReportApi(uint32_t nonPersistent, const MsprofApi* data)
{
    if (nestedStop.exchange(false)) {
        FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0, 0);
    }
    {
        std::unique_lock<std::mutex> lock(reportMutex);
        if (blockReport && !entered) {
            entered = true;
            reportCv.notify_all();
            reportCv.wait(lock, [] { return !blockReport; });
        }
    }
    std::lock_guard<std::mutex> lock(gMutex);
    Event event;
    event.kind = "report_api";
    event.number = nonPersistent;
    event.value = data == nullptr ? 0U : 1U;
    if (data != nullptr) {
        event.level = data->level;
        event.type = data->type;
        event.threadId = data->threadId;
        event.beginTime = data->beginTime;
        event.endTime = data->endTime;
        event.itemId = data->itemId;
    }
    gEvents.push_back(std::move(event));
    return 0;
}

__attribute__((visibility("default"))) int32_t
MsprofReportCompactInfo(uint32_t nonPersistent, const VOID_PTR data, uint32_t length)
{
    std::lock_guard<std::mutex> lock(gMutex);
    const auto* info = static_cast<const MsprofCompactInfo*>(data);
    Event event;
    event.kind = "report_compact";
    event.number = nonPersistent;
    event.value = length;
    if (info != nullptr) {
        event.level = info->level;
        event.type = info->type;
        event.threadId = info->threadId;
        event.dataLen = info->dataLen;
        event.timeStamp = info->timeStamp;
    }
    gEvents.push_back(std::move(event));
    return 0;
}

__attribute__((visibility("default"))) uint64_t MsprofStr2Id(const char* text, size_t length)
{
    std::lock_guard<std::mutex> lock(gMutex);
    Event event;
    event.kind = "str2id";
    event.number = static_cast<uint32_t>(length);
    if (text != nullptr) {
        event.text.assign(text, length);
    }
    gEvents.push_back(std::move(event));
    return gItemId;
}

__attribute__((visibility("default"))) uint64_t MsprofSysCycleTime()
{
    std::lock_guard<std::mutex> lock(gMutex);
    Event event;
    event.kind = "sys_cycle";
    gEvents.push_back(std::move(event));
    const uint64_t cycle = gNextCycle;
    gNextCycle += gCycleStep;
    return cycle;
}
} // extern "C"
