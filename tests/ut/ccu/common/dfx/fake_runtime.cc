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
#include <mutex>

namespace {
std::mutex gMutex;
thread_local uint32_t gTask = 101U;
thread_local uint32_t gStream = 202U;
int32_t gQueryResult = 0;
} // namespace

extern "C" {
__attribute__((visibility("default"))) void FakeRuntimeSetLastTask(uint32_t task, uint32_t stream)
{
    gTask = task;
    gStream = stream;
}

__attribute__((visibility("default"))) void FakeRuntimeReset(int32_t queryResult)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gQueryResult = queryResult;
}

__attribute__((visibility("default"))) void FakeRuntimeSetQueryResult(int32_t result)
{
    std::lock_guard<std::mutex> lock(gMutex);
    gQueryResult = result;
}

__attribute__((visibility("default"))) int32_t rtGetTaskIdAndStreamID(uint32_t* taskId, uint32_t* streamId)
{
    if (taskId == nullptr || streamId == nullptr) {
        return 1;
    }
    *taskId = gTask;
    *streamId = gStream;
    std::lock_guard<std::mutex> lock(gMutex);
    return gQueryResult;
}

} // extern "C"
