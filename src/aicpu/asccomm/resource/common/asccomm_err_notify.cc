/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// 错误回传接收、报告生成与对上通知（hcomm daemon 线程上下文，回调须轻量）

#include <dlfcn.h>
#include <mutex>

#include "asccomm_err_notify.h"
#include "asccomm_log.h"

namespace {

// hcomm 契约镜像的注册签名（与 HcommExceptionRegisterCallback 同布局）
using HcommExceptionCallbackMirror = void (*)(const HcommExceptionInfoMirror* info, void* userData);
using HcommExceptionRegisterMirror = int32_t (*)(HcommExceptionCallbackMirror cb, void* userData);

std::once_flag g_registerOnce;
std::mutex g_notifyMutex;
AsccommErrNotifyCallback g_errNotifyCb = nullptr;

const char* TaskKindName(uint8_t taskKind)
{
    switch (taskKind) {
        case ASCCOMM_TASK_KIND_SDMA:
            return "SDMA";
        case ASCCOMM_TASK_KIND_REDUCE_INLINE:
            return "REDUCE_INLINE";
        case ASCCOMM_TASK_KIND_NOTIFY_RECORD:
            return "NOTIFY_RECORD";
        case ASCCOMM_TASK_KIND_NOTIFY_WAIT:
            return "NOTIFY_WAIT";
        case ASCCOMM_TASK_KIND_ADDR_NOTIFY_WAIT:
            return "ADDR_NOTIFY_WAIT";
        case ASCCOMM_TASK_KIND_ADDR_NOTIFY_RECORD:
            return "ADDR_NOTIFY_RECORD";
        case ASCCOMM_TASK_KIND_WRITE_VALUE:
            return "WRITE_VALUE";
        case ASCCOMM_TASK_KIND_UB:
            return "UB";
        default:
            return "UNKNOWN";
    }
}

// hcomm 异常回调
void OnHcommException(const HcommExceptionInfoMirror* info, void* userData)
{
    (void)userData;
    if (info == nullptr) {
        return;
    }
    AsccommErrReport report{};
    report.event.taskId = info->taskId;
    report.event.errorCode = info->retCode;
    report.event.errorType = static_cast<uint8_t>(info->expandInfo.detail.starsInfo.starsErrcode);
    report.event.sqeType = info->expandInfo.detail.starsInfo.sqeType;

    AsccommTaskRecord record{};
    report.taskFound = asccomm_ledger_lookup(info->taskId, record) ? 1 : 0;
    if (report.taskFound != 0) {
        report.event.sqId = record.sqId; // 事件不携带 sqId，从账目补
        report.task = record;
        ASCCOMM_ERROR(
            "[asccomm err report] sqId[%u], taskId[%u], taskKind[%s], errorCode[0x%x], errorType[0x%x], "
            "srcAddr[0x%llx], dstAddr[0x%llx], size[%llu], notifyId[%u], reduceOp[%u], jettyId[%u]",
            record.sqId, report.event.taskId, TaskKindName(record.taskKind), report.event.errorCode,
            report.event.errorType, static_cast<unsigned long long>(record.srcAddr),
            static_cast<unsigned long long>(record.dstAddr), static_cast<unsigned long long>(record.size),
            record.notifyId, record.reduceOp, record.jettyId);
        // notify 类型额外打前序上下文
        if (record.taskKind == ASCCOMM_TASK_KIND_ADDR_NOTIFY_WAIT || record.taskKind == ASCCOMM_TASK_KIND_NOTIFY_WAIT) {
            asccomm_ledger_print_preceding(info->taskId, 50);
        }
    } else {
        // 未命中：非本仓任务或已被覆盖，丢弃不误报
        ASCCOMM_WARNING(
            "[asccomm err report] taskId[%u], errorCode[0x%x], task not in asccomm ledger (foreign "
            "or overwritten), drop",
            report.event.taskId, report.event.errorCode);
    }

    // 对上通知（MC2 终止链触发源）：无注册方空转
    AsccommErrNotifyCallback cb = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_notifyMutex);
        cb = g_errNotifyCb;
    }
    if (cb != nullptr) {
        cb(&report);
    }
}

void RegisterHcommExceptionOnce()
{
    auto* reg = reinterpret_cast<HcommExceptionRegisterMirror>(dlsym(RTLD_DEFAULT, "HcommExceptionRegisterCallback"));
    if (reg == nullptr) {
        // 旧 hcomm 混装：缺符号静默跳过
        return;
    }
    (void)reg(OnHcommException, nullptr);
}

} // namespace

void asccomm_err_notify_ensure_register() { std::call_once(g_registerOnce, RegisterHcommExceptionOnce); }

extern "C" __attribute__((visibility("default"))) int32_t asccomm_err_notify_register(AsccommErrNotifyCallback cb)
{
    if (cb == nullptr) {
        return ASCCOMM_E_PARA;
    }
    std::lock_guard<std::mutex> lock(g_notifyMutex);
    g_errNotifyCb = cb;
    return ASCCOMM_SUCCESS;
}
