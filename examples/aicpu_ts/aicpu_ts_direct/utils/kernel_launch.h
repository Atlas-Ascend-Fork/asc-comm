/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_PERFTEST_KERNEL_LAUNCH_H
#define ASCCOMM_PERFTEST_KERNEL_LAUNCH_H

#include <asccomm_cpu_primitives.h>
#include "common.h"
#include "log.h"
#include "kernel_loader.h"

namespace asccomm_perftest {

static HcclResult LaunchKernel(
    OpParam& param, aclrtStream stream, const char* configName, const char* kernelName, aclrtBinHandle& binHandle)
{
    // 加载 AICPU Kernel，获取 AICPU 侧链接库的句柄
    CHK_RET(LoadAICPUKernel(configName, binHandle));

    // Host stream通知Device主thread，使用maxNotifyNum作为host/device同步的notify索引
    CHK_RET(static_cast<HcclResult>(
        asccomm_cpu_thread_notify_record_on_thread(param.cpuThread, param.aicpuThreadOnCpu, param.aicpuRecordCpuIdx)));

    // 获取 Kernel 函数句柄
    aclrtFuncHandle funcHandle;
    aclrtArgsHandle argsHandle;
    ACLCHECK(aclrtBinaryGetFunction(binHandle, kernelName, &funcHandle));

    // 构造 Kernel 函数入参
    ACLCHECK(aclrtKernelArgsInit(funcHandle, &argsHandle));
    aclrtParamHandle paraHandle;
    ACLCHECK(aclrtKernelArgsAppend(argsHandle, &param, sizeof(OpParam), &paraHandle));
    ACLCHECK(aclrtKernelArgsFinalize(argsHandle));

    // 下发 Kernel
    aclrtLaunchKernelCfg cfg;
    aclrtLaunchKernelAttr attr;
    attr.id = ACL_RT_LAUNCH_KERNEL_ATTR_TIMEOUT;
    attr.value.timeout = CUSTOM_TIMEOUT;
    cfg.numAttrs = 1;
    cfg.attrs = &attr;
    constexpr uint32_t numBlocks = 1;
    ACLCHECK(aclrtLaunchKernelWithConfig(funcHandle, numBlocks, stream, &cfg, argsHandle, nullptr));

    // Host stream等待Device的通知
    CHK_RET(static_cast<HcclResult>(asccomm_cpu_thread_notify_wait_on_thread(param.cpuThread, 0, CUSTOM_TIMEOUT)));
    return HCCL_SUCCESS;
}
} // namespace asccomm_perftest

#endif // ASCCOMM_PERFTEST_KERNEL_LAUNCH_H
