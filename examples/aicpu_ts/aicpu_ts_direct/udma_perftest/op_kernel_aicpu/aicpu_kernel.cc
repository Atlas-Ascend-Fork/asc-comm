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
#include <vector>
#include <asccomm/asccomm_primitives.h>
#include "aicpu_timing.h"
#include "asccomm_custom_udma_perftest.h"

namespace {
using asccomm_perftest::AsmCntfrq;
using asccomm_perftest::AsmCntvc;
using asccomm_perftest::WaitForLocalRtsq;
constexpr uint32_t BLOCK_COUNT = 1U;
constexpr uint32_t UB_SIZE_KIB = 16U;

enum class UdmaApi : uint32_t {
    WRITE = 0U,
    WRITE_REDUCE = 1U,
    WRITE_WITH_NOTIFY = 2U,
    WRITE_REDUCE_WITH_NOTIFY = 3U,
    READ = 4U,
    READ_REDUCE = 5U,
    BATCH_TRANSFER = 6U,
};

const char* ApiName(UdmaApi api)
{
    switch (api) {
        case UdmaApi::WRITE:
            return "asccomm_write_on_thread";
        case UdmaApi::WRITE_REDUCE:
            return "asccomm_write_reduce_on_thread";
        case UdmaApi::WRITE_WITH_NOTIFY:
            return "asccomm_write_with_notify_on_thread";
        case UdmaApi::WRITE_REDUCE_WITH_NOTIFY:
            return "asccomm_write_reduce_with_notify_on_thread";
        case UdmaApi::READ:
            return "asccomm_read_on_thread";
        case UdmaApi::READ_REDUCE:
            return "asccomm_read_reduce_on_thread";
        case UdmaApi::BATCH_TRANSFER:
            return "asccomm_batch_transfer_on_thread";
        default:
            return "unknown";
    }
}

asccomm_result CheckResult(int32_t ret, const char* stage)
{
    if (ret != ASCCOMM_SUCCESS) {
        HCCL_ERROR("[UDMA_PERFTEST] stage[%s] failed, ret[%d]", stage, ret);
        return ASCCOMM_E_INTERNAL;
    }
    return ASCCOMM_SUCCESS;
}

asccomm_result SyncChannel(ThreadHandle thread, ChannelHandle channel, uint32_t notifyIdx, const char* stage)
{
    CHK_RET(CheckResult(asccomm_channel_notify_record_on_thread(thread, channel, notifyIdx), stage));
    CHK_RET(CheckResult(asccomm_channel_notify_wait_on_thread(thread, channel, notifyIdx, CUSTOM_TIMEOUT), stage));
    return ASCCOMM_SUCCESS;
}

asccomm_result MeasureApi(
    UdmaApi api, ThreadHandle thread, ChannelHandle channel, void* remoteBase, void* localBase, uint64_t payloadBytes,
    const OpParam& param, uint64_t& elapsedTicks)
{
    // The preceding SyncChannel has resolved this AICPU thread's RTSQ.
    const auto& entity = *reinterpret_cast<const HcommThreadEntity*>(static_cast<uintptr_t>(thread));
    auto measure = [&](auto op, auto... args) -> asccomm_result {
        if (param.drain != 0U) {
            auto runBatch = [&](uint32_t count) -> asccomm_result {
                CHK_RET(CheckResult(asccomm_batch_mode_start(param.tag), "batch start"));
                asccomm_result ret = ASCCOMM_SUCCESS;
                for (uint32_t i = 0; i < count && ret == ASCCOMM_SUCCESS; ++i) {
                    ret = CheckResult(op(thread, channel, args...), "batch submit");
                }
                if (ret == ASCCOMM_SUCCESS) {
                    ret = CheckResult(asccomm_channel_drain_on_thread(thread, channel), "batch drain");
                }
                CHK_RET(CheckResult(asccomm_batch_mode_end(param.tag), "batch end"));
                CHK_RET(ret);
                return WaitForLocalRtsq(entity);
            };
            if (param.warmup != 0U) {
                CHK_RET(runBatch(param.warmup));
                CHK_RET(SyncChannel(thread, channel, NOTIFY_IDX_WARMUP_DONE, "warmup complete"));
            }
            CHK_RET(WaitForLocalRtsq(entity));
            uint64_t begin, end;
            AsmCntvc(begin);
            CHK_RET(runBatch(param.loopCount));
            AsmCntvc(end);
            elapsedTicks = end - begin;
            CHK_RET(SyncChannel(thread, channel, NOTIFY_IDX_BATCH_DONE, "timed complete"));
            return WaitForLocalRtsq(entity);
        }

        for (uint32_t i = 0; i < param.warmup; ++i) {
            CHK_RET(WaitForLocalRtsq(entity));
            CHK_RET(CheckResult(op(thread, channel, args...), "warmup submit"));
        }
        for (uint32_t i = 0; i < param.loopCount; ++i) {
            CHK_RET(WaitForLocalRtsq(entity));
            uint64_t begin, end;
            AsmCntvc(begin);
            const int32_t ret = op(thread, channel, args...);
            AsmCntvc(end);
            elapsedTicks += end - begin;
            CHK_RET(CheckResult(ret, "timed submit"));
        }
        // Queue the drain wait before the peer notification on the same RTSQ.
        CHK_RET(CheckResult(asccomm_channel_drain_on_thread(thread, channel), "latency drain"));
        CHK_RET(SyncChannel(thread, channel, NOTIFY_IDX_BATCH_DONE, "latency complete"));
        return WaitForLocalRtsq(entity);
    };

    if (api == UdmaApi::WRITE) {
        return measure(asccomm_write_on_thread, remoteBase, localBase, payloadBytes);
    }
    if (api == UdmaApi::WRITE_REDUCE) {
        return measure(
            asccomm_write_reduce_on_thread, remoteBase, localBase, payloadBytes / sizeof(uint32_t),
            ASCCOMM_DATA_TYPE_UINT32, ASCCOMM_REDUCE_SUM);
    }
    if (api == UdmaApi::WRITE_WITH_NOTIFY) {
        return measure(
            asccomm_write_with_notify_on_thread, remoteBase, localBase, payloadBytes, NOTIFY_IDX_DATA_SIGNAL);
    }
    if (api == UdmaApi::WRITE_REDUCE_WITH_NOTIFY) {
        return measure(
            asccomm_write_reduce_with_notify_on_thread, remoteBase, localBase, payloadBytes / sizeof(uint32_t),
            ASCCOMM_DATA_TYPE_UINT32, ASCCOMM_REDUCE_SUM, NOTIFY_IDX_DATA_SIGNAL);
    }
    if (api == UdmaApi::READ) {
        return measure(asccomm_read_on_thread, localBase, remoteBase, payloadBytes);
    }
    if (api == UdmaApi::READ_REDUCE) {
        return measure(
            asccomm_read_reduce_on_thread, localBase, remoteBase, payloadBytes / sizeof(uint32_t),
            ASCCOMM_DATA_TYPE_UINT32, ASCCOMM_REDUCE_SUM);
    }

    asccomm_batch_transfer_desc desc = {};
    desc.transType = ASCCOMM_TRANSFER_TYPE_WRITE_WITH_NOTIFY;
    desc.transferInfo.writeWithNotify.dst = remoteBase;
    desc.transferInfo.writeWithNotify.src = localBase;
    desc.transferInfo.writeWithNotify.len = payloadBytes;
    desc.transferInfo.writeWithNotify.notifyIdx = NOTIFY_IDX_DATA_SIGNAL;
    return measure(asccomm_batch_transfer_on_thread, &desc, 1U);
}

asccomm_result FillPattern(void* base, uint64_t payloadBytes, uint32_t value)
{
    const uint64_t wordCount = payloadBytes / sizeof(uint32_t);
    auto* words = reinterpret_cast<uint32_t*>(base);
    for (uint64_t i = 0U; i < wordCount; ++i) {
        words[i] = value;
    }
    return ASCCOMM_SUCCESS;
}

asccomm_result RunOperation(
    UdmaApi api, ThreadHandle thread, ChannelHandle channel, void* remoteBase, void* localBase, uint64_t payloadBytes,
    const OpParam& param, PerfResult* result)
{
    CHK_RET(FillPattern(localBase, payloadBytes, param.myRank + 1U));
    CHK_RET(SyncChannel(thread, channel, NOTIFY_IDX_ACK, "prepare"));
    uint64_t elapsedTicks = 0;
    CHK_RET(MeasureApi(api, thread, channel, remoteBase, localBase, payloadBytes, param, elapsedTicks));

    uint64_t freqHz;
    AsmCntfrq(freqHz);
    const uint64_t elapsed = static_cast<uint64_t>(static_cast<double>(elapsedTicks) * 1e9 / freqHz);
    const double avgTimeUs = static_cast<double>(elapsed) / static_cast<double>(param.loopCount) / 1000.0;
    if (param.drain != 0U) {
        const double bandwidthGbs = static_cast<double>(payloadBytes * param.loopCount) / static_cast<double>(elapsed);
        HCCL_INFO(
            "[UDMA_PERFTEST] API[%s] Drain[Yes] DataSize/B[%llu] "
            "Npus[%u] Blocks[%u] UBsize/KB[%u] Loop[%u] Bandwidth/GBps[%.6f] "
            "SingleCoreTime/us[%.6f]",
            ApiName(api), static_cast<unsigned long long>(payloadBytes), param.rankSize, BLOCK_COUNT, UB_SIZE_KIB,
            param.loopCount, bandwidthGbs, avgTimeUs);
    } else {
        HCCL_INFO(
            "[UDMA_PERFTEST] API[%s] Drain[No] DataSize/B[%llu] "
            "Npus[%u] Blocks[%u] UBsize/KB[%u] Loop[%u] SingleCoreTime/us[%.6f]",
            ApiName(api), static_cast<unsigned long long>(payloadBytes), param.rankSize, BLOCK_COUNT, UB_SIZE_KIB,
            param.loopCount, avgTimeUs);
    }

    result->api = static_cast<uint32_t>(api);
    result->exponent = static_cast<uint32_t>(__builtin_ctzll(payloadBytes));
    result->elapsedNsHigh = static_cast<uint32_t>(elapsed >> 32);
    result->elapsedNsLow = static_cast<uint32_t>(elapsed & 0xFFFFFFFFULL);

    return ASCCOMM_SUCCESS;
}
asccomm_result ExecOp(const OpParam& param, const AlgResourceCtx& resCtx)
{
    if (param.testType > UDMA_PERFTEST_ALL || param.minExponent > param.maxExponent ||
        param.minExponent < UDMA_PERFTEST_MIN_EXPONENT || param.maxExponent > UDMA_PERFTEST_MAX_EXPONENT ||
        param.loopCount == 0U) {
        HCCL_ERROR(
            "[UDMA_PERFTEST] invalid configuration, testType[%u] (valid<=[%u]), exponent[%u-%u] (valid range [%u, "
            "%u]), "
            "loop[%u] (must be >0)",
            param.testType, UDMA_PERFTEST_ALL, param.minExponent, param.maxExponent, UDMA_PERFTEST_MIN_EXPONENT,
            UDMA_PERFTEST_MAX_EXPONENT, param.loopCount);
        return ASCCOMM_E_PARA;
    }

    ThreadHandle thread = resCtx.threads[0];
    ChannelHandle channel = resCtx.channels[0].handle;
    // UB drain silently skips the completion wait when its reserved slots are empty.
    const auto* ch = reinterpret_cast<const ChannelEntity*>(static_cast<uintptr_t>(channel));
    if (ch == nullptr || ch->localNotifyNum == 0 || ch->localNotifyAddr == nullptr || ch->remoteBufferNum == 0 ||
        ch->remoteBufferAddr == nullptr || ch->localNotifyAddr[0].type != REGED_NOTIFY_RMA_RT ||
        ch->localNotifyAddr[0].notifyInfo.rmaRt.size == 0 || ch->remoteBufferAddr[0].type != REGED_BUFFER_RMA ||
        ch->remoteBufferAddr[0].bufferInfo.rma.size == 0) {
        const bool hasCh = (ch != nullptr);
        const bool hasNotify = hasCh && ch->localNotifyAddr != nullptr;
        const bool hasBuffer = hasCh && ch->remoteBufferAddr != nullptr;
        HCCL_ERROR(
            "[UDMA_PERFTEST] UB drain requires a valid local notify and remote buffer, localNotifyNum[%u], "
            "remoteBufferNum[%u], notifyType[%d], notifySize[%u], bufferType[%d], bufferSize[%llu]",
            hasCh ? ch->localNotifyNum : 0U, hasCh ? ch->remoteBufferNum : 0U,
            hasNotify ? static_cast<int32_t>(ch->localNotifyAddr[0].type) : -1,
            hasNotify ? ch->localNotifyAddr[0].notifyInfo.rmaRt.size : 0U,
            hasBuffer ? static_cast<int32_t>(ch->remoteBufferAddr[0].type) : -1,
            hasBuffer ? static_cast<unsigned long long>(ch->remoteBufferAddr[0].bufferInfo.rma.size) : 0ULL);
        return ASCCOMM_E_NOT_SUPPORT;
    }
    uint8_t* localBase = static_cast<uint8_t*>(resCtx.cclMem.addr);
    uint8_t* remoteBase = static_cast<uint8_t*>(resCtx.channels[0].remoteCclMem.addr);
    const uint64_t maxPayloadBytes = 1ULL << param.maxExponent;
    if (resCtx.cclMem.size < maxPayloadBytes || resCtx.channels[0].remoteCclMem.size < maxPayloadBytes) {
        HCCL_ERROR(
            "[UDMA_PERFTEST] ccl buffer is too small, local[%llu bytes] remote[%llu bytes] required[%llu bytes]",
            static_cast<unsigned long long>(resCtx.cclMem.size),
            static_cast<unsigned long long>(resCtx.channels[0].remoteCclMem.size),
            static_cast<unsigned long long>(maxPayloadBytes));
        return ASCCOMM_E_PARA;
    }

    CHK_RET(CheckResult(asccomm_set_notify_wait_timeout(static_cast<float>(CUSTOM_TIMEOUT)), "prepare"));
    const uint32_t beginApi = param.testType == UDMA_PERFTEST_ALL ? 0U : param.testType;
    const uint32_t endApi =
        param.testType == UDMA_PERFTEST_ALL ? static_cast<uint32_t>(UdmaApi::BATCH_TRANSFER) : param.testType;
    auto* results = static_cast<PerfResult*>(param.outputPtr);
    uint64_t resultIndex = 0U;
    const uint64_t maxResults = param.resultCount;
    for (uint32_t apiValue = beginApi; apiValue <= endApi; ++apiValue) {
        const UdmaApi api = static_cast<UdmaApi>(apiValue);
        for (uint32_t exponent = param.minExponent; exponent <= param.maxExponent; ++exponent) {
            const uint64_t payloadBytes = 1ULL << exponent;
            if (resultIndex < maxResults) {
                results[resultIndex] = {};
                CHK_RET(RunOperation(
                    api, thread, channel, remoteBase, localBase, payloadBytes, param, &results[resultIndex]));
                results[resultIndex].result = static_cast<uint32_t>(param.myRank + 1U);
                ++resultIndex;
            }
        }
    }

    if (resultIndex < maxResults) {
        results[resultIndex].api = 0xFFFFFFFFU;
    }
    return ASCCOMM_SUCCESS;
}
} // namespace

extern "C" unsigned int AsccommLaunchUdmaPerftestAicpuKernel(OpParam* param)
{
    if (param == nullptr || param->resCtxDevice == nullptr || param->ctxSize == 0) {
        HCCL_ERROR(
            "[UDMA_PERFTEST] missing resource context, param[0x%llx], resCtxDevice[0x%llx], ctxSize[%llu bytes]",
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(param)),
            static_cast<unsigned long long>(
                reinterpret_cast<uintptr_t>(param != nullptr ? param->resCtxDevice : nullptr)),
            static_cast<unsigned long long>(param != nullptr ? param->ctxSize : 0ULL));
        return 1;
    }
    AlgResourceCtx resCtxDevice;
    char* ctx = static_cast<char*>(param->resCtxDevice);
    std::vector<char> seq(ctx, ctx + param->ctxSize);
    resCtxDevice.DeSerialize(seq);
    if (param->rankSize < 2U || resCtxDevice.threads.empty() || resCtxDevice.channels.empty()) {
        HCCL_ERROR(
            "[UDMA_PERFTEST] rank/thread/channel resource is invalid, rankSize[%u], threadNum[%llu], channelNum[%llu]",
            param->rankSize, static_cast<unsigned long long>(resCtxDevice.threads.size()),
            static_cast<unsigned long long>(resCtxDevice.channels.size()));
        return 1;
    }

    if (asccomm_thread_notify_wait_on_thread(resCtxDevice.threads[0], param->aicpuRecordCpuIdx, CUSTOM_TIMEOUT) !=
        ASCCOMM_SUCCESS) {
        HCCL_ERROR("failed to wait notify from host main stream");
        return 1;
    }

    const asccomm_result execRet = ExecOp(*param, resCtxDevice);
    if (execRet != ASCCOMM_SUCCESS) {
        HCCL_ERROR("udma perftest orchestration failed, ret[%d]", static_cast<int32_t>(execRet));
        return 1;
    }

    if (asccomm_thread_notify_record_on_thread(resCtxDevice.threads[0], param->cpuThreadOnAicpu, 0) !=
        ASCCOMM_SUCCESS) {
        HCCL_ERROR("failed to record host main stream");
        return 1;
    }

    return 0;
}
