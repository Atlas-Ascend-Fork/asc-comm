/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "../../primitives/task_cache/binary_template.h"

#include <cmath>
#include "../task_cache/binary_capture.h"
#include <limits>
#include "asccomm_primitives.h"
#include "asccomm_adpt_internal.h"
#include "asccomm_res_defs.h"
#include "hcomm_res_entity_defs.h"
#include "asccomm_launch.h"
#include "asccomm_runtime.h"
#include "asccomm_thread_notify.h"
#include "asccomm_transport.h"
#include "../../common/utils/exception_util.h"
#include "asccomm_log.h"

// This translation unit is the privileged implementation of the internal primitives, so it opts in explicitly to keep
// their declarations (and thus the default visibility carried by ASCCOMM_API) in scope.
#ifndef ASCCOMM_ENABLE_INTERNAL_APIS
#define ASCCOMM_ENABLE_INTERNAL_APIS
#endif
#include "asccomm_primitives_internal.h"

namespace {

using asccomm_adpt::CommContext;
using asccomm_adpt::execute_api;
using asccomm_adpt::get_context;
using asccomm_adpt::get_thread_entity;
using asccomm_adpt::validate_local_memory_range;

constexpr uint64_t SDMA_SEND_MAX_SIZE = std::numeric_limits<uint32_t>::max();

asccomm_result get_thread_notify_id(const ThreadEntity& thread, uint32_t notifyIdx, uint32_t& notifyId)
{
    CHK_PRT_RET(
        notifyIdx >= thread.localNotifyNum || thread.localNotifyAddr == nullptr,
        ASCCOMM_ERROR("[%s] local notify index[%u] out of range[%u].", __func__, notifyIdx, thread.localNotifyNum),
        ASCCOMM_E_PARA);

    const auto* notify = Asc::ResolveThreadNotify(thread, notifyIdx);
    CHK_PTR_NULL(notify);
    CHK_PRT_RET(
        notify->type != HCOMM_REGED_NOTIFY_IPC_RT,
        ASCCOMM_ERROR("[%s] invalid local notify type[%u].", __func__, notify->type), ASCCOMM_E_PARA);
    const int32_t resourceId = notify->notifyInfo.ipcRt.notifyId;
    CHK_PRT_RET(resourceId < 0, ASCCOMM_ERROR("[%s] invalid notify id[%d].", __func__, resourceId), ASCCOMM_E_PARA);
    const uint64_t binding[2] = {notifyIdx, static_cast<uint32_t>(resourceId)};
    AsccommBinaryCache::CaptureTask(
        AsccommBinaryCache::Kind::ThreadNotifyGuard, reinterpret_cast<uint64_t>(&thread), binding, sizeof(binding));
    notifyId = static_cast<uint32_t>(resourceId);
    return ASCCOMM_SUCCESS;
}

asccomm_result convert_reduce_in(
    asccomm_data_type dataType, asccomm_reduce_op reduceOp, Asc::DataType& innerDataType, Asc::ReduceOp& innerReduceOp,
    uint32_t& typeSize)
{
    switch (dataType) {
        case ASCCOMM_DATA_TYPE_INT8:
            innerDataType = Asc::DataType::INT8;
            typeSize = 1;
            break;
        case ASCCOMM_DATA_TYPE_INT16:
            innerDataType = Asc::DataType::INT16;
            typeSize = 2;
            break;
        case ASCCOMM_DATA_TYPE_INT32:
            innerDataType = Asc::DataType::INT32;
            typeSize = 4;
            break;
        case ASCCOMM_DATA_TYPE_FP16:
            innerDataType = Asc::DataType::FP16;
            typeSize = 2;
            break;
        case ASCCOMM_DATA_TYPE_FP32:
            innerDataType = Asc::DataType::FP32;
            typeSize = 4;
            break;
        case ASCCOMM_DATA_TYPE_INT64:
            innerDataType = Asc::DataType::INT64;
            typeSize = 8;
            break;
        case ASCCOMM_DATA_TYPE_UINT64:
            innerDataType = Asc::DataType::UINT64;
            typeSize = 8;
            break;
        case ASCCOMM_DATA_TYPE_UINT8:
            innerDataType = Asc::DataType::UINT8;
            typeSize = 1;
            break;
        case ASCCOMM_DATA_TYPE_UINT16:
            innerDataType = Asc::DataType::UINT16;
            typeSize = 2;
            break;
        case ASCCOMM_DATA_TYPE_UINT32:
            innerDataType = Asc::DataType::UINT32;
            typeSize = 4;
            break;
        case ASCCOMM_DATA_TYPE_FP64:
            innerDataType = Asc::DataType::FP64;
            typeSize = 8;
            break;
        case ASCCOMM_DATA_TYPE_BFP16:
            innerDataType = Asc::DataType::BFP16;
            typeSize = 2;
            break;
        case ASCCOMM_DATA_TYPE_INT128:
            innerDataType = Asc::DataType::INT128;
            typeSize = 16;
            break;
#ifndef OPEN_BUILD_PROJECT
        case ASCCOMM_DATA_TYPE_HIF8:
            innerDataType = Asc::DataType::HIF8;
            typeSize = 1;
            break;
        case ASCCOMM_DATA_TYPE_FP8E4M3:
            innerDataType = Asc::DataType::FP8E4M3;
            typeSize = 1;
            break;
        case ASCCOMM_DATA_TYPE_FP8E5M2:
            innerDataType = Asc::DataType::FP8E5M2;
            typeSize = 1;
            break;
        case ASCCOMM_DATA_TYPE_FP8E8M0:
            innerDataType = Asc::DataType::FP8E8M0;
            typeSize = 1;
            break;
#endif
        default:
            ASCCOMM_ERROR("[%s] dataType[%u] is not supported.", __func__, dataType);
            return ASCCOMM_E_PARA;
    }
    switch (reduceOp) {
        case ASCCOMM_REDUCE_SUM:
            innerReduceOp = Asc::ReduceOp::SUM;
            break;
        case ASCCOMM_REDUCE_PROD:
            innerReduceOp = Asc::ReduceOp::PROD;
            break;
        case ASCCOMM_REDUCE_MAX:
            innerReduceOp = Asc::ReduceOp::MAX;
            break;
        case ASCCOMM_REDUCE_MIN:
            innerReduceOp = Asc::ReduceOp::MIN;
            break;
        default:
            ASCCOMM_ERROR("[%s] reduceOp[%u] is not supported.", __func__, reduceOp);
            return ASCCOMM_E_PARA;
    }
    return ASCCOMM_SUCCESS;
}

asccomm_result get_reduce_params(
    asccomm_data_type dataType, asccomm_reduce_op reduceOp, uint64_t count, uint64_t& len, Asc::ReduceIn& reduceIn,
    uint32_t* typeSizeOut = nullptr)
{
    Asc::DataType innerDataType = Asc::DataType::INVALID;
    Asc::ReduceOp innerReduceOp = Asc::ReduceOp::INVALID;
    uint32_t typeSize = 0;
    CHK_RET(convert_reduce_in(dataType, reduceOp, innerDataType, innerReduceOp, typeSize));
    CHK_PRT_RET(
        count > std::numeric_limits<uint64_t>::max() / typeSize,
        ASCCOMM_ERROR("[%s] reduce length overflow.", __func__), ASCCOMM_E_PARA);
    len = count * typeSize;
    reduceIn = Asc::ReduceIn(innerDataType, innerReduceOp);
    if (typeSizeOut != nullptr) {
        *typeSizeOut = typeSize;
    }
    return ASCCOMM_SUCCESS;
}

asccomm_result convert_timeout(float timeout, uint32_t& timeoutSeconds)
{
    if (std::isnan(timeout) || timeout < 0.0f || static_cast<double>(timeout) > static_cast<double>(UINT32_MAX)) {
        ASCCOMM_ERROR("[%s] timeout[%f] is invalid.", __func__, timeout);
        return ASCCOMM_E_PARA;
    }
    timeoutSeconds = static_cast<uint32_t>(timeout);
    return ASCCOMM_SUCCESS;
}

} // namespace

int32_t asccomm_batch_mode_start(const char* batchTag)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_batch_mode_start);
    return execute_api([&]() { return asccomm_set_batch_launch_mode_with_tag(batchTag, true); });
}

int32_t asccomm_batch_mode_end(const char* batchTag)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_batch_mode_end);
    return execute_api([&]() {
        CHK_RET(asccomm_set_batch_launch_mode_with_tag(batchTag, false));
        CHK_RET(asccomm_launch_registered_threads());
        AsccommBinaryCache::CaptureTask(AsccommBinaryCache::Kind::BatchEnd, 0, nullptr, 0);
        return asccomm_clear_registered_threads(batchTag);
    });
}

int32_t asccomm_local_copy_on_thread(ThreadHandle thread, void* dst, const void* src, uint64_t len)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_local_copy_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        ThreadEntity* threadEntity = nullptr;
        CHK_RET(get_thread_entity(thread, true, true, threadEntity));
        CHK_RET(validate_local_memory_range(dst, src, len));
        const uintptr_t dstAddr = reinterpret_cast<uintptr_t>(dst);
        const uintptr_t srcAddr = reinterpret_cast<uintptr_t>(src);
        CHK_PRT_RET(
            len > std::numeric_limits<uintptr_t>::max() - dstAddr ||
                len > std::numeric_limits<uintptr_t>::max() - srcAddr,
            ASCCOMM_ERROR(
                "[%s] copy range overflows address space, dst[0x%llx], src[0x%llx], len[%llu].", __func__,
                static_cast<unsigned long long>(dstAddr), static_cast<unsigned long long>(srcAddr),
                static_cast<unsigned long long>(len)),
            ASCCOMM_E_PARA);
        uint64_t offset = 0;
        while (offset < len) {
            const uint64_t remaining = len - offset;
            const uint64_t realSize = remaining > SDMA_SEND_MAX_SIZE ? SDMA_SEND_MAX_SIZE : remaining;
            CHK_RET(asccomm_rtsq_sdma_copy(
                *threadEntity, reinterpret_cast<uintptr_t>(dst) + offset, reinterpret_cast<uintptr_t>(src) + offset,
                static_cast<uint32_t>(realSize)));
            offset += realSize;
        }
        return ASCCOMM_SUCCESS;
    });
}

int32_t asccomm_local_reduce_on_thread(
    ThreadHandle thread, void* dst, const void* src, uint64_t count, asccomm_data_type dataType,
    asccomm_reduce_op reduceOp)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_local_reduce_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        // Resolve and validate the ThreadHandle before reduce-parameter arithmetic.
        // ThreadHandle is a resource-address ABI, so it must be checked before use.
        ThreadEntity* threadEntity = nullptr;
        CHK_RET(get_thread_entity(thread, true, true, threadEntity));
        Asc::ReduceIn reduceIn{Asc::DataType::INVALID, Asc::ReduceOp::INVALID};
        uint64_t len = 0;
        uint32_t dataTypeSize = 1;
        CHK_RET(get_reduce_params(dataType, reduceOp, count, len, reduceIn, &dataTypeSize));
        CHK_RET(validate_local_memory_range(dst, src, len));
        const uint64_t maxReduceSize = SDMA_SEND_MAX_SIZE / dataTypeSize * dataTypeSize;
        const uintptr_t dstAddr = reinterpret_cast<uintptr_t>(dst);
        const uintptr_t srcAddr = reinterpret_cast<uintptr_t>(src);
        CHK_PRT_RET(
            len > std::numeric_limits<uintptr_t>::max() - dstAddr ||
                len > std::numeric_limits<uintptr_t>::max() - srcAddr,
            ASCCOMM_ERROR(
                "[%s] reduce range overflows address space, dst[0x%llx], src[0x%llx], len[%llu].", __func__,
                static_cast<unsigned long long>(dstAddr), static_cast<unsigned long long>(srcAddr),
                static_cast<unsigned long long>(len)),
            ASCCOMM_E_PARA);
        uint64_t offset = 0;
        while (offset < len) {
            const uint64_t remaining = len - offset;
            const uint64_t realSize = remaining > maxReduceSize ? maxReduceSize : remaining;
            CHK_RET(asccomm_rtsq_sdma_reduce(
                *threadEntity, reinterpret_cast<uintptr_t>(dst) + offset, reinterpret_cast<uintptr_t>(src) + offset,
                static_cast<uint32_t>(realSize), reduceIn));
            offset += realSize;
        }
        return ASCCOMM_SUCCESS;
    });
}

int32_t asccomm_thread_notify_record_on_thread(ThreadHandle thread, ThreadHandle dstThread, uint32_t dstNotifyIdx)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_thread_notify_record_on_thread);
    return execute_api([&]() {
        ThreadEntity* threadEntity = nullptr;
        ThreadEntity* dstThreadEntity = nullptr;
        CHK_RET(get_thread_entity(thread, true, true, threadEntity));
        CHK_RET(get_thread_entity(dstThread, false, false, dstThreadEntity));
        uint32_t notifyId = 0;
        CHK_RET(get_thread_notify_id(*dstThreadEntity, dstNotifyIdx, notifyId));
        return asccomm_rtsq_notify_record(*threadEntity, notifyId);
    });
}

int32_t asccomm_thread_notify_wait_on_thread(ThreadHandle thread, uint32_t notifyIdx, uint32_t timeOut)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_thread_notify_wait_on_thread);
    return execute_api([&]() {
        ThreadEntity* threadEntity = nullptr;
        CHK_RET(get_thread_entity(thread, true, true, threadEntity));
        uint32_t notifyId = 0;
        CHK_RET(get_thread_notify_id(*threadEntity, notifyIdx, notifyId));
        return asccomm_rtsq_notify_wait(*threadEntity, notifyId, timeOut);
    });
}

int32_t asccomm_addr_notify_wait_on_thread(ThreadHandle thread, uint64_t waitAddr, uint64_t valueAddr, uint8_t last)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_addr_notify_wait_on_thread);
    return execute_api([&]() {
        ThreadEntity* threadEntity = nullptr;
        CHK_RET(get_thread_entity(thread, true, true, threadEntity));
        return asccomm_rtsq_addr_notify_wait(*threadEntity, waitAddr, valueAddr, last);
    });
}

int32_t asccomm_addr_notify_record_on_thread(ThreadHandle thread, uint64_t recordAddr, uint64_t valueAddr)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_addr_notify_record_on_thread);
    return execute_api([&]() {
        ThreadEntity* threadEntity = nullptr;
        CHK_RET(get_thread_entity(thread, true, true, threadEntity));
        return asccomm_rtsq_addr_notify_record(*threadEntity, recordAddr, valueAddr);
    });
}

int32_t asccomm_write_on_thread(ThreadHandle thread, ChannelHandle channel, void* dst, const void* src, uint64_t len)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_write_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_write(
            *context.thread, *context.channel, reinterpret_cast<uintptr_t>(src), reinterpret_cast<uintptr_t>(dst), len);
    });
}

int32_t asccomm_write_reduce_on_thread(
    ThreadHandle thread, ChannelHandle channel, void* dst, const void* src, uint64_t count, asccomm_data_type dataType,
    asccomm_reduce_op reduceOp)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_write_reduce_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        Asc::ReduceIn reduceIn{Asc::DataType::INVALID, Asc::ReduceOp::INVALID};
        uint64_t len = 0;
        CHK_RET(get_reduce_params(dataType, reduceOp, count, len, reduceIn));
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_write_reduce(
            *context.thread, *context.channel, reinterpret_cast<uintptr_t>(src), reinterpret_cast<uintptr_t>(dst), len,
            reduceIn);
    });
}

int32_t asccomm_write_with_notify_on_thread(
    ThreadHandle thread, ChannelHandle channel, void* dst, const void* src, uint64_t len, uint32_t remoteNotifyIdx)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_write_with_notify_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_write_with_notify(
            *context.thread, *context.channel, reinterpret_cast<uintptr_t>(src), reinterpret_cast<uintptr_t>(dst), len,
            remoteNotifyIdx);
    });
}

int32_t asccomm_write_reduce_with_notify_on_thread(
    ThreadHandle thread, ChannelHandle channel, void* dst, const void* src, uint64_t count, asccomm_data_type dataType,
    asccomm_reduce_op reduceOp, uint32_t remoteNotifyIdx)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_write_reduce_with_notify_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        Asc::ReduceIn reduceIn{Asc::DataType::INVALID, Asc::ReduceOp::INVALID};
        uint64_t len = 0;
        CHK_RET(get_reduce_params(dataType, reduceOp, count, len, reduceIn));
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_write_reduce_with_notify(
            *context.thread, *context.channel, reinterpret_cast<uintptr_t>(src), reinterpret_cast<uintptr_t>(dst), len,
            reduceIn, remoteNotifyIdx);
    });
}

int32_t asccomm_read_on_thread(ThreadHandle thread, ChannelHandle channel, void* dst, const void* src, uint64_t len)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_read_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_read(
            *context.thread, *context.channel, reinterpret_cast<uintptr_t>(dst), reinterpret_cast<uintptr_t>(src), len);
    });
}

int32_t asccomm_read_reduce_on_thread(
    ThreadHandle thread, ChannelHandle channel, void* dst, const void* src, uint64_t count, asccomm_data_type dataType,
    asccomm_reduce_op reduceOp)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_read_reduce_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(dst);
        CHK_PTR_NULL(src);
        Asc::ReduceIn reduceIn{Asc::DataType::INVALID, Asc::ReduceOp::INVALID};
        uint64_t len = 0;
        CHK_RET(get_reduce_params(dataType, reduceOp, count, len, reduceIn));
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_read_reduce(
            *context.thread, *context.channel, reinterpret_cast<uintptr_t>(dst), reinterpret_cast<uintptr_t>(src), len,
            reduceIn);
    });
}

int32_t asccomm_batch_transfer_on_thread(
    ThreadHandle thread, ChannelHandle channel, const asccomm_batch_transfer_desc* transferDescs,
    uint32_t transferDescNum)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_batch_transfer_on_thread);
    return execute_api([&]() {
        CHK_PTR_NULL(transferDescs);
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_batch_transfer(*context.thread, *context.channel, transferDescs, transferDescNum);
    });
}

int32_t asccomm_channel_notify_record_on_thread(ThreadHandle thread, ChannelHandle channel, uint32_t remoteNotifyIdx)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_channel_notify_record_on_thread);
    return execute_api([&]() {
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_notify_record(*context.thread, *context.channel, remoteNotifyIdx);
    });
}

int32_t asccomm_channel_notify_wait_on_thread(
    ThreadHandle thread, ChannelHandle channel, uint32_t localNotifyIdx, uint32_t timeOut)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_channel_notify_wait_on_thread);
    return execute_api([&]() {
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_notify_wait(*context.thread, *context.channel, localNotifyIdx, timeOut);
    });
}

int32_t asccomm_channel_fence_on_thread(ThreadHandle thread, ChannelHandle channel)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_channel_fence_on_thread);
    return execute_api([&]() {
        CommContext context{};
        CHK_RET(get_context(thread, channel, false, context));
        return asccomm_fence(*context.channel);
    });
}

int32_t asccomm_channel_notify_wait_on_thread_with_default_timeout(
    ThreadHandle thread, ChannelHandle channel, uint32_t localNotifyIdx)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_channel_notify_wait_on_thread_with_default_timeout);
    const uint32_t timeout = asccomm_get_notify_wait_timeout();
    return execute_api([&]() {
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_notify_wait(*context.thread, *context.channel, localNotifyIdx, timeout);
    });
}

int32_t asccomm_thread_notify_wait_on_thread_with_default_timeout(ThreadHandle thread, uint32_t notifyIdx)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_thread_notify_wait_on_thread_with_default_timeout);
    const uint32_t timeout = asccomm_get_notify_wait_timeout();
    return execute_api([&]() {
        ThreadEntity* threadEntity = nullptr;
        CHK_RET(get_thread_entity(thread, true, true, threadEntity));
        uint32_t notifyId = 0;
        CHK_RET(get_thread_notify_id(*threadEntity, notifyIdx, notifyId));
        return asccomm_rtsq_notify_wait(*threadEntity, notifyId, timeout);
    });
}

int32_t asccomm_set_notify_wait_timeout(float timeOut)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_set_notify_wait_timeout);
    return execute_api([&]() {
        uint32_t timeoutSeconds = 0;
        CHK_RET(convert_timeout(timeOut, timeoutSeconds));
        asccomm_set_notify_wait_timeout(timeoutSeconds);
        return ASCCOMM_SUCCESS;
    });
}

int32_t asccomm_thread_res_acquire_timeout(float timeOut)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_thread_res_acquire_timeout);
    return execute_api([&]() {
        uint32_t timeoutSeconds = 0;
        CHK_RET(convert_timeout(timeOut, timeoutSeconds));
        asccomm_set_sq_full_timeout(timeoutSeconds);
        return ASCCOMM_SUCCESS;
    });
}

int32_t asccomm_channel_drain_on_thread(ThreadHandle thread, ChannelHandle channel)
{
    AsccommBinaryCapture::Record(AsccommBinaryCapture::Op::asccomm_channel_drain_on_thread);
    return execute_api([&]() {
        CommContext context{};
        CHK_RET(get_context(thread, channel, true, context));
        return asccomm_drain(*context.thread, *context.channel);
    });
}
