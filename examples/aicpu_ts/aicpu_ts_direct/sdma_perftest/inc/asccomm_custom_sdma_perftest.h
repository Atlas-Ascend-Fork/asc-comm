/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef OPS_SDMA_PERFTEST_CUSTOM_H
#define OPS_SDMA_PERFTEST_CUSTOM_H

#include <acl/acl.h>
#include <hccl/hccl_comm.h>
#include <hccl/hccl_res.h>
#include <hccl/hccl_types.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SDMA_PERFTEST_MIN_EXPONENT = 2, SDMA_PERFTEST_MAX_EXPONENT = 28 };

enum { SDMA_PERFTEST_ALL = 2 };

enum { SDMA_PERFTEST_MEM_DEVICE = 0, SDMA_PERFTEST_MEM_HOST = 1 };

// host内存的访问方式：local为本端SDMA访问本端host，peer为本端SDMA访问对端host，
// mte为本端device按指针直接访问本端host（用于和SDMA对比）。
enum { SDMA_PERFTEST_TARGET_LOCAL = 0, SDMA_PERFTEST_TARGET_PEER = 1, SDMA_PERFTEST_TARGET_MTE = 2 };

#define SDMA_PERFTEST_HOST_MEM_TAG "asccomm_custom_sdma_perftest_host_mem"

/* Host peer mode: caller registers the mapped device VA returned by HcommMemHostMap2Dev with
 * SDMA_PERFTEST_HOST_MEM_TAG as COMM_MEM_TYPE_DEVICE, and keeps the registration handle and the original host
 * buffer alive until all ranks finish and the communicator is destroyed. Cached channels reuse that same handle.
 * Other modes pass nullptr. sendBuf is the device VA (the mapped dVA in host mode), never the raw host hVA;
 * hostReadableSize is the byte capacity that the mapping guarantees readable, and must be at least
 * 1ULL << maxExponent in host mode. */
HcclResult SdmaPerftestCustom(
    void* sendBuf, HcclMemHandle hostMemHandle, void* recvBuf, uint64_t sendCount, HcclDataType dataType, HcclComm comm,
    aclrtStream stream, uint32_t testType, uint32_t memoryType, uint32_t target, uint32_t minExponent,
    uint32_t maxExponent, uint32_t warmup, uint32_t loopCount, uint32_t drain, uint64_t resultCount,
    uint64_t hostReadableSize = 0);

#ifdef __cplusplus
}
#endif

#endif // OPS_SDMA_PERFTEST_CUSTOM_H
