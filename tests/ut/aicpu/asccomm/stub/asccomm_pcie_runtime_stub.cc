/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software: you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "asccomm_runtime_stub.h"

AicpuRuntimeStubState g_runtimeStubState{};

bool HcclCheckLogLevel(int, int) { return false; }

bool IsErrorToWarn() { return false; }

asccomm_result asccomm_resolve_thread_rtsq(HcommThreadEntity* thread)
{
    g_runtimeStubState.resolveCalls.push_back(thread);
    return g_runtimeStubState.resolveResult;
}

asccomm_result asccomm_validate_device_range(uint64_t addr, uint64_t len)
{
    g_runtimeStubState.deviceRangeQueries.push_back({addr, len});
    if (g_runtimeStubState.deviceRangeResult != 0) {
        return ASCCOMM_E_PARA;
    }
    const uint64_t base = g_runtimeStubState.deviceRange.base;
    const uint64_t size = g_runtimeStubState.deviceRange.size;
    if (base > addr || len > size || addr - base > size - len) {
        return ASCCOMM_E_PARA;
    }
    return ASCCOMM_SUCCESS;
}

asccomm_result asccomm_rtsq_sdma_copy(HcommThreadEntity& context, uint64_t dstAddr, uint64_t srcAddr, uint32_t size)
{
    g_runtimeStubState.copyCalls.push_back({&context, dstAddr, srcAddr, size});
    return g_runtimeStubState.copyResult;
}

asccomm_result asccomm_rtsq_sdma_reduce(
    HcommThreadEntity& context, uint64_t dstAddr, uint64_t srcAddr, uint32_t size, const Asc::ReduceIn& reduceIn)
{
    g_runtimeStubState.reduceCalls.push_back({&context, dstAddr, srcAddr, size, reduceIn.dataType, reduceIn.reduceOp});
    return g_runtimeStubState.reduceResult;
}

asccomm_result asccomm_rtsq_pcie_write_value(HcommThreadEntity& context, uint64_t remoteAddr, uint32_t writeValue)
{
    g_runtimeStubState.pcieWriteValueCalls.push_back({&context, remoteAddr, writeValue});
    return g_runtimeStubState.pcieWriteValueResult;
}

asccomm_result asccomm_rtsq_notify_record(HcommThreadEntity& context, uint32_t notifyId)
{
    g_runtimeStubState.notifyRecordCalls.push_back({&context, notifyId});
    return g_runtimeStubState.notifyRecordResult;
}

asccomm_result asccomm_rtsq_notify_wait(HcommThreadEntity& context, uint32_t notifyId, uint32_t timeout)
{
    g_runtimeStubState.notifyWaitCalls.push_back({&context, notifyId, timeout});
    return g_runtimeStubState.notifyWaitResult;
}

asccomm_result asccomm_rtsq_addr_notify_wait(ThreadEntity& context, uint64_t waitAddr, uint64_t valueAddr, uint8_t last)
{
    g_runtimeStubState.addrNotifyWaitCalls.push_back({&context, waitAddr, valueAddr, last});
    ++g_runtimeStubState.launchCalls;
    return g_runtimeStubState.addrNotifyWaitResult;
}

asccomm_result asccomm_rtsq_addr_notify_record(ThreadEntity& context, uint64_t recordAddr, uint64_t valueAddr)
{
    g_runtimeStubState.addrNotifyRecordCalls.push_back({&context, recordAddr, valueAddr});
    ++g_runtimeStubState.launchCalls;
    return g_runtimeStubState.addrNotifyRecordResult;
}

asccomm_result asccomm_task_launch(ThreadHandle* threads, uint32_t threadNum)
{
    g_runtimeStubState.launchThreads.assign(threads, threads + threadNum);
    return g_runtimeStubState.launchResult;
}

asccomm_result asccomm_try_launch(ThreadHandle* threads, uint32_t threadNum)
{
    g_runtimeStubState.tryLaunchThreads.assign(threads, threads + threadNum);
    return g_runtimeStubState.tryLaunchResult;
}

#include "../../../../../src/aicpu/asccomm/primitives/task_cache/binary_template.h"

namespace AsccommBinaryCache {
Result ReplayRtsq(Entry&) { return Result::Fallback; }
bool CompileRtsq(Entry&) { return true; }
} // namespace AsccommBinaryCache

asccomm_result asccomm_rtsq_ub_db_send(
    ThreadEntity& thread, const Asc::UbJettyLiteId&, uint16_t, AsccommUbCompletionTag)
{
    return ASCCOMM_SUCCESS;
}

asccomm_result asccomm_rtsq_ub_checkpoint(
    ThreadEntity& thread, const Asc::UbJettyLiteId& jettyId, uint16_t pi, AsccommUbCompletionTag tag)
{
    return asccomm_rtsq_ub_db_send(thread, jettyId, pi, tag);
}

asccomm_result asccomm_rtsq_wait_ub(ThreadEntity&, AsccommUbCompletion&) { return ASCCOMM_SUCCESS; }

asccomm_result asccomm_rtsq_rdma_db_send(ThreadEntity&, uint64_t, uint64_t) { return ASCCOMM_SUCCESS; }

asccomm_result asccomm_rtsq_launch(ThreadEntity&) { return ASCCOMM_SUCCESS; }

void asccomm_release_retired_ub_ledgers(uint64_t) {}
