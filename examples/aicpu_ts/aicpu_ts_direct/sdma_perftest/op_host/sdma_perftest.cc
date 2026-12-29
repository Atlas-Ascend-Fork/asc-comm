/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "asccomm_custom_sdma_perftest.h"
#include "host_resources.h"
#include "device_type.h"
#include "kernel_launch.h"
#include "host_memory.h"

HcclResult SdmaPerftestCustom(
    void* sendBuf, HcclMemHandle hostMemHandle, void* recvBuf, uint64_t sendCount, HcclDataType dataType, HcclComm comm,
    aclrtStream stream, uint32_t testType, uint32_t memoryType, uint32_t target, uint32_t minExponent,
    uint32_t maxExponent, uint32_t warmup, uint32_t loopCount, uint32_t drain, uint64_t resultCount,
    uint64_t hostReadableSize)
{
    CHK_PTR_NULL(sendBuf);
    CHK_PTR_NULL(recvBuf);
    CHK_PTR_NULL(comm);
    CHK_PTR_NULL(stream);

    OpParam param{};
    int ret = sprintf_s(param.tag, sizeof(param.tag), "sdma_perftest_%u_%u_%u", memoryType, target, maxExponent);
    if (ret <= 0) {
        HCCL_ERROR("[SdmaPerftestCustom] Failed to fill param.tag, ret[%d]", ret);
        return HCCL_E_INTERNAL;
    }
    CHK_RET(GetDeviceType(&param.devType));
    if (param.devType != DEVICE_TYPE_A5 && param.devType != DEVICE_TYPE_A6) {
        HCCL_ERROR(
            "[SdmaPerftestCustom] Unsupported device type [%u], expect [%u] or [%u]",
            static_cast<uint32_t>(param.devType), static_cast<uint32_t>(DEVICE_TYPE_A5),
            static_cast<uint32_t>(DEVICE_TYPE_A6));
        return HCCL_E_INTERNAL;
    }

    CHK_RET(HcclGetCommName(comm, param.commName));
    HCCL_INFO("[SdmaPerftestCustom] commName: %s", param.commName);
    param.inputPtr = sendBuf;
    param.outputPtr = recvBuf;
    param.count = sendCount;
    param.dataType = dataType;
    param.opType = HcclCMDType::HCCL_CMD_ALLGATHER;
    param.testType = testType;
    param.memoryType = memoryType;
    param.target = target;
    param.minExponent = minExponent;
    param.maxExponent = maxExponent;
    param.warmup = warmup;
    param.loopCount = loopCount;
    param.drain = drain;
    param.resultCount = resultCount;
    param.hostReadableSize = hostReadableSize;

    if (param.memoryType != SDMA_PERFTEST_MEM_DEVICE && param.memoryType != SDMA_PERFTEST_MEM_HOST) {
        HCCL_ERROR(
            "[SdmaPerftestCustom] invalid memory type [%u], valid range [%u, %u]", param.memoryType,
            static_cast<uint32_t>(SDMA_PERFTEST_MEM_DEVICE), static_cast<uint32_t>(SDMA_PERFTEST_MEM_HOST));
        return HCCL_E_PARA;
    }
    if (param.target > SDMA_PERFTEST_TARGET_PEER) {
        HCCL_ERROR(
            "[SdmaPerftestCustom] invalid target [%u], valid range [%u, %u]", param.target,
            static_cast<uint32_t>(SDMA_PERFTEST_TARGET_LOCAL), static_cast<uint32_t>(SDMA_PERFTEST_TARGET_PEER));
        return HCCL_E_PARA;
    }
    if (minExponent < SDMA_PERFTEST_MIN_EXPONENT || maxExponent > SDMA_PERFTEST_MAX_EXPONENT ||
        minExponent > maxExponent || loopCount == 0U) {
        HCCL_ERROR(
            "[SdmaPerftestCustom] invalid exponent[%u-%u] (valid range [%u, %u] with min <= max), or "
            "loopCount[%u] (must be > 0)",
            minExponent, maxExponent, static_cast<uint32_t>(SDMA_PERFTEST_MIN_EXPONENT),
            static_cast<uint32_t>(SDMA_PERFTEST_MAX_EXPONENT), loopCount);
        return HCCL_E_PARA;
    }
    if (param.memoryType == SDMA_PERFTEST_MEM_HOST && param.testType == 1U) {
        HCCL_ERROR("[SdmaPerftestCustom] reduce is not supported for host memory; use copy or all");
        return HCCL_E_PARA;
    }
    const bool isHostPeerRead = memoryType == SDMA_PERFTEST_MEM_HOST && target == SDMA_PERFTEST_TARGET_PEER;
    if (param.memoryType == SDMA_PERFTEST_MEM_HOST && param.hostReadableSize < (1ULL << param.maxExponent)) {
        HCCL_ERROR(
            "[SdmaPerftestCustom] host mapped buffer readable size[%llu] is smaller than max read bytes[%llu]",
            static_cast<unsigned long long>(param.hostReadableSize),
            static_cast<unsigned long long>(1ULL << param.maxExponent));
        return HCCL_E_PARA;
    }
    if (isHostPeerRead) {
        CHK_PTR_NULL(hostMemHandle);
    } else if (hostMemHandle != nullptr) {
        HCCL_ERROR(
            "[SdmaPerftestCustom] hostMemHandle must be nullptr unless host memory peer read is selected, "
            "memoryType[%u] target[%u]",
            memoryType, target);
        return HCCL_E_PARA;
    }

    // ==============================================
    // STEP 1: 解析拓扑信息
    // ==============================================
    CHK_RET(HcclGetRankId(comm, &param.myRank));
    CHK_RET(HcclGetRankSize(comm, &param.rankSize));
    param.peerRank = (param.myRank + 1U) % param.rankSize;

    // ==============================================
    // STEP 2: 申请host同步thread (从stream转换)
    // 该thread与stream绑定，每次调用都必须重新申请，不能随context复用
    // ==============================================
    CHK_RET(HcclThreadAcquireWithStream(comm, COMM_ENGINE_CPU_TS, stream, 1, &param.cpuThread));
    // 将host cpu thread导出到aicpu引擎，供device侧通知host使用(每次调用刷新)
    CHK_RET(HcclThreadExportToCommEngine(comm, 1, &param.cpuThread, COMM_ENGINE_AICPU_TS, &param.cpuThreadOnAicpu));

    // ==============================================
    // STEP 3: 创建/复用资源
    // ==============================================
    CHK_RET(asccomm_perftest::InitAicpuResource(
        comm, param, nullptr, hostMemHandle, isHostPeerRead ? sdma_perftest::PrepareHostPeerChannels : nullptr,
        !isHostPeerRead, isHostPeerRead ? param.peerRank : INVALID_VALUE_RANKID));
    // STEP 4: 下发 AICPU Kernel
    // ==============================================
    CHK_RET(asccomm_perftest::LaunchKernel(
        param, stream, "libcustom_sdma_perftest_kernel.json", "AsccommLaunchSdmaPerftestAicpuKernel",
        g_binKernelHandle));

    return HCCL_SUCCESS;
}
