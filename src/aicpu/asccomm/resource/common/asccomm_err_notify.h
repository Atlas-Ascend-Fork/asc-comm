/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// 错误回传接收与对上通知：hcomm 异常回调送入，查账本拼报告并通知上层
#ifndef ASCCOMM_ERR_NOTIFY_H
#define ASCCOMM_ERR_NOTIFY_H

#include <stdint.h>

#include "asccomm_task_ledger.h"

// HcommExceptionInfo 契约镜像（与 hcomm pkg_inc/hcomm/hcomm_exception.h 同源，改字段需两仓同步）
struct CommAbiHeaderMirror {
    uint32_t version;
    uint32_t magicWord;
    uint32_t size;
    uint32_t reserved;
};

struct StarsExDetailInfoMirror {
    uint32_t starsErrcode;
    uint8_t sqeType;
    uint8_t statusMerged;
    uint8_t rsvd[122];
};

struct HcommExceptionExpandInfoMirror {
    int32_t type; // HcommExceptionExpandType 镜像
    union {
        StarsExDetailInfoMirror starsInfo;
    } detail;
};

struct HcommExceptionInfoMirror {
    CommAbiHeaderMirror header;
    uint64_t thread;
    uint64_t channel;
    uint32_t taskId;  // hcomm 侧填 GetSqeId 拼合的 32 位全量
    uint32_t retCode; // hcomm 侧装原始 CQE errorCode
    uint8_t rsvd[40];
    HcommExceptionExpandInfoMirror expandInfo;
};
static_assert(sizeof(HcommExceptionInfoMirror) == 216, "hcomm exception info mirror ABI drift");

// 回传异常事件（sqId 由账目补）
struct AsccommExcEvent {
    uint32_t sqId;
    uint32_t taskId;
    uint32_t errorCode;
    uint8_t errorType;
    uint8_t sqeType;
};

// 对上错误报告：事件 + 命中的任务账目（devkit/MC2 消费）
struct AsccommErrReport {
    AsccommExcEvent event; // 回传的异常事件（未命中时 sqId 为 0）
    uint8_t taskFound;     // 1=账本命中（task 字段有效），0=未命中（覆盖或非本仓任务）
    uint8_t reserved[3];
    AsccommTaskRecord task; // 命中时的任务账目（未命中时为零值）
};

// 对上通知回调（hcomm daemon 线程上下文，须轻量不阻塞；report 生命周期仅限本次调用）
typedef void (*AsccommErrNotifyCallback)(const AsccommErrReport* report);

#if defined(__cplusplus)
extern "C" {
#endif

// 注册对上通知回调（导出符号，dlsym 调用）；传空返回失败
int32_t asccomm_err_notify_register(AsccommErrNotifyCallback cb);

#if defined(__cplusplus)
}
#endif

// 惰性触发回传注册（进程内一次，首笔记账时调用）
void asccomm_err_notify_ensure_register();

#endif // ASCCOMM_ERR_NOTIFY_H
