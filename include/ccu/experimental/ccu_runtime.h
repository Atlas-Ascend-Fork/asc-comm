/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/**
 * @file ccu_runtime.h
 * @brief 实验性 CCU runtime 控制接口（schedule 描述、同步与状态码）。
 */

#ifndef CCU_RUNTIME_H
#define CCU_RUNTIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Schedule descriptor for CCU kernel launch (<<<schd, instance, stream>>>).
 * Carries runtime control-plane values.  The struct follows the expert-
 * reviewed 7-field layout: missionNum, missionStart, rankId, rankSize,
 * cacheTag, channelSize, channelList.  The phyDieMask field from the
 * original ccu 1.0 layout has been removed.
 *
 * When a kernel is declared with __ccu_rank_sizes__(2,4,8), the compiler
 * instantiates all candidates and the runtime dispatcher selects the matching
 * specialization via schd.rankSize.  rankId (3rd field, 0 for legacy code)
 * is used by the runtime to override the per-rank kernel image selection.
 * channelList / channelSize optionally carry explicit peer channel handles;
 * when channelList is NULL the runtime falls back to its internal channel
 * acquisition (HcclChannelAcquire).  When non-NULL, the runtime fills the
 * internal peerChannels table directly from channelList (an array of
 * channelSize ChannelHandle values), skipping HcclChannelAcquire entirely.
 */
typedef struct HcomCcuSchd {
    uint32_t missionNum;
    uint32_t missionStart;
    uint32_t rankId;
    uint32_t rankSize;
    uint64_t cacheTag;
    uint64_t channelSize;
    void* channelList;
} HcomCcuSchd;

/* Compiler-recognized attribute: declares the candidate rank sizes a
 * __global__ __ccu__ kernel supports.  Expands to nothing for the host
 * compiler; ccuc scans it lexically to drive per-rankSize instantiation
 * and runtime dispatch. */
#define __ccu_rank_sizes__(...)

/* Opaque HComm instance handle, passed unchanged as the second chevron slot. */
typedef uint64_t ccu_instance_t;

typedef enum ccu_status_t {
    CCU_STATUS_SUCCESS = 0,
    CCU_STATUS_INVALID_ARGUMENT = 1,
    CCU_STATUS_VERSION_MISMATCH = 2,
    CCU_STATUS_INVALID_OBJECT = 3,
    CCU_STATUS_KERNEL_NOT_FOUND = 4,
    CCU_STATUS_SCHEMA_MISMATCH = 5,
    CCU_STATUS_RESOURCE_EXHAUSTED = 6,
    CCU_STATUS_RUNTIME_ERROR = 7,
    CCU_STATUS_TIMEOUT_RECOVERED = 8,
    CCU_STATUS_RECOVERY_FAILED = 9,
    CCU_STATUS_BUSY = 10,
    CCU_STATUS_CONTEXT_POISONED = 11
} ccu_status_t;

/* Synchronize the mission submitted for this HComm instance on stream. */
ccu_status_t ccu_synchronize(ccu_instance_t instance, void* stream, uint64_t timeout_ms);

/* 按指定 instance 和 die 申请 count 个 var，并把 external 值写入 values。
 * 资源由 runtime context 持有，在 context 销毁时统一归还。 */
ccu_status_t ccu_reserve_external_var(ccu_instance_t instance, uint32_t dieId, uint32_t count, uint64_t* values);
/* 将一个 external var 值解析为 AICore 使用的设备地址。 */
ccu_status_t ccu_get_external_var_va(uint64_t value, uint64_t* va);
/* 按指定 instance 和 die 申请 count 个 event，并把 external 值写入 values。
 * dieId 必须与 launch 绑定的 die 一致；资源由 runtime context 持有。 */
ccu_status_t ccu_reserve_external_event(ccu_instance_t instance, uint32_t dieId, uint32_t count, uint64_t* values);
/* 将一个 external event 值解析为 AICore 使用的设备地址。 */
ccu_status_t ccu_get_external_event_va(uint64_t value, uint64_t* va);

const char* ccu_status_string(ccu_status_t status);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* CCU_RUNTIME_H */
