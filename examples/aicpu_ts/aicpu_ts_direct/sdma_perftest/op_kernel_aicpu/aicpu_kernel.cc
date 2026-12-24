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
#include "asccomm_custom_sdma_perftest.h"

namespace {
using asccomm_perftest::AsmCntfrq;
using asccomm_perftest::AsmCntvc;
using asccomm_perftest::WaitForLocalRtsq;

constexpr uint32_t UB_SIZE_KIB = 16U;

enum class SdmaApi : uint32_t { COPY = 0U, REDUCE = 1U, READ = 2U, MTE_READ = 3U };

const char* ApiName(SdmaApi api)
{
    if (api == SdmaApi::COPY) {
        return "asccomm_local_copy_on_thread";
    }
    if (api == SdmaApi::REDUCE) {
        return "asccomm_local_reduce_on_thread";
    }
    return api == SdmaApi::READ ? "asccomm_read_on_thread" : "aicpu_direct_read";
}

asccomm_result CheckResult(int32_t ret, const char* stage)
{
    if (ret != ASCCOMM_SUCCESS) {
        HCCL_ERROR("[SDMA_PERFTEST] stage[%s] failed, ret[%d]", stage, ret);
        return ASCCOMM_E_INTERNAL;
    }
    return ASCCOMM_SUCCESS;
}

template <typename Submit>
asccomm_result MeasureApi(
    const OpParam& param, const HcommThreadEntity& entity, ThreadHandle thread, ChannelHandle channel, bool needDrain,
    Submit submit, uint64_t& elapsedTicks)
{
    auto drainChannel = [&]() -> asccomm_result {
        if (!needDrain) {
            return ASCCOMM_SUCCESS;
        }
        return CheckResult(asccomm_channel_drain_on_thread(thread, channel), "channel drain");
    };
    if (param.drain == 0U) {
        for (uint32_t i = 0; i < param.warmup; ++i) {
            CHK_RET(WaitForLocalRtsq(entity));
            CHK_RET(CheckResult(submit(), "warmup submit"));
        }
        // Latency mode: keep the completion wait outside the timed region.
        CHK_RET(drainChannel());
        CHK_RET(WaitForLocalRtsq(entity));
        for (uint32_t i = 0; i < param.loopCount; ++i) {
            CHK_RET(WaitForLocalRtsq(entity));
            uint64_t begin, end;
            AsmCntvc(begin);
            const int32_t ret = submit();
            AsmCntvc(end);
            elapsedTicks += end - begin;
            CHK_RET(CheckResult(ret, "timed submit"));
        }
        CHK_RET(drainChannel());
        return WaitForLocalRtsq(entity);
    }

    auto submitBatch = [&](uint32_t count) -> asccomm_result {
        CHK_RET(CheckResult(asccomm_batch_mode_start(param.tag), "batch start"));
        asccomm_result ret = ASCCOMM_SUCCESS;
        for (uint32_t i = 0; i < count && ret == ASCCOMM_SUCCESS; ++i) {
            ret = CheckResult(submit(), "batch submit");
        }
        // A peer read completes asynchronously on the channel; drain it before ending the batch.
        if (ret == ASCCOMM_SUCCESS) {
            ret = drainChannel();
        }
        CHK_RET(CheckResult(asccomm_batch_mode_end(param.tag), "batch end"));
        return ret;
    };
    if (param.warmup != 0U) {
        CHK_RET(submitBatch(param.warmup));
    }
    CHK_RET(WaitForLocalRtsq(entity));
    uint64_t begin, end;
    AsmCntvc(begin);
    CHK_RET(submitBatch(param.loopCount));
    CHK_RET(WaitForLocalRtsq(entity));
    AsmCntvc(end);
    elapsedTicks = end - begin;
    return ASCCOMM_SUCCESS;
}

// 直接按指针访问host内存的device VA，用于和SDMA做对比：
// 若直接访问能读到正确数据而SDMA读不到，说明问题在SDMA的地址寻址而非host内存映射。
asccomm_result RunDirectRead(void* src, void* dst, uint64_t bytes, const OpParam& param, PerfResult* result)
{
    if (src == nullptr || dst == nullptr || result == nullptr) {
        HCCL_ERROR("[SDMA_PERFTEST] direct read requires valid src, dst and result");
        return ASCCOMM_E_PTR;
    }
    const auto* srcWords = static_cast<const uint32_t*>(src);
    auto* dstWords = static_cast<uint32_t*>(dst);
    const uint64_t count = bytes / sizeof(uint32_t);
    if (count == 0U) {
        HCCL_ERROR("[SDMA_PERFTEST] direct read size[%llu] is smaller than %zu", static_cast<unsigned long long>(bytes),
            sizeof(uint32_t));
        return ASCCOMM_E_PARA;
    }

    for (uint32_t i = 0; i < param.warmup; ++i) {
        for (uint64_t word = 0; word < count; ++word) {
            dstWords[word] = srcWords[word];
        }
    }

    uint64_t begin, end;
    AsmCntvc(begin);
    for (uint32_t i = 0; i < param.loopCount; ++i) {
        for (uint64_t word = 0; word < count; ++word) {
            dstWords[word] = srcWords[word];
        }
    }
    AsmCntvc(end);

    uint64_t freqHz;
    AsmCntfrq(freqHz);
    const uint64_t elapsed = static_cast<uint64_t>(static_cast<double>(end - begin) * 1e9 / freqHz);
    const double avgTimeUs = static_cast<double>(elapsed) / static_cast<double>(param.loopCount) / 1000.0;
    const double bandwidthGbs = elapsed == 0U ?
        0.0 : static_cast<double>(bytes * param.loopCount) / static_cast<double>(elapsed);
    HCCL_INFO(
        "[SDMA_PERFTEST] API[aicpu_direct_read] DataSize/B[%llu] Loop[%u] Bandwidth/GBps[%.6f] "
        "SingleCoreTime/us[%.6f]",
        static_cast<unsigned long long>(bytes), param.loopCount, bandwidthGbs, avgTimeUs);

    result->api = static_cast<uint32_t>(SdmaApi::MTE_READ);
    result->exponent = static_cast<uint32_t>(__builtin_ctzll(bytes));
    result->elapsedNsHigh = static_cast<uint32_t>(elapsed >> 32);
    result->elapsedNsLow = static_cast<uint32_t>(elapsed & 0xFFFFFFFFULL);
    return ASCCOMM_SUCCESS;
}

asccomm_result RunOperation(
    SdmaApi api, ThreadHandle thread, ChannelHandle channel, void* src, void* dst, uint64_t bytes, const OpParam& param,
    PerfResult* result)
{
    if (api == SdmaApi::MTE_READ) {
        if (param.drain == 0U) {
            // Plain pointer reads/writes are synchronous as a whole batch; they have no API issue latency semantics.
            HCCL_ERROR("[SDMA_PERFTEST] direct read requires --drain because it measures whole-batch synchronous time");
            return ASCCOMM_E_PARA;
        }
        return RunDirectRead(src, dst, bytes, param, result);
    }
    const auto& entity = *reinterpret_cast<const HcommThreadEntity*>(static_cast<uintptr_t>(thread));
    const bool needDrain = api == SdmaApi::READ;
    uint64_t elapsedTicks = 0;
    if (api == SdmaApi::READ) {
        // 从对端host内存读到本端device buffer，走PCIE SDMA通路。
        auto read = [&] { return asccomm_read_on_thread(thread, channel, dst, src, bytes); };
        CHK_RET(MeasureApi(param, entity, thread, channel, needDrain, read, elapsedTicks));
    } else if (api == SdmaApi::COPY) {
        auto copy = [&] { return asccomm_local_copy_on_thread(thread, dst, src, bytes); };
        CHK_RET(MeasureApi(param, entity, thread, channel, needDrain, copy, elapsedTicks));
    } else {
        const uint64_t count = bytes / sizeof(int32_t);
        auto reduce = [&] {
            return asccomm_local_reduce_on_thread(thread, dst, src, count, ASCCOMM_DATA_TYPE_INT32, ASCCOMM_REDUCE_SUM);
        };
        CHK_RET(MeasureApi(param, entity, thread, channel, needDrain, reduce, elapsedTicks));
    }

    uint64_t freqHz;
    AsmCntfrq(freqHz);
    const uint64_t elapsed = static_cast<uint64_t>(static_cast<double>(elapsedTicks) * 1e9 / freqHz);
    const double avgTimeUs = static_cast<double>(elapsed) / static_cast<double>(param.loopCount) / 1000.0;
    if (param.drain != 0U) {
        const double bandwidthGbs = static_cast<double>(bytes * param.loopCount) / static_cast<double>(elapsed);
        HCCL_INFO(
            "[SDMA_PERFTEST] API[%s] Drain[Yes] DataSize/B[%llu] Blocks[1] "
            "UBsize/KB[%u] Loop[%u] Bandwidth/GBps[%.6f] SingleCoreTime/us[%.6f]",
            ApiName(api), static_cast<unsigned long long>(bytes), UB_SIZE_KIB, param.loopCount, bandwidthGbs,
            avgTimeUs);
    } else {
        HCCL_INFO(
            "[SDMA_PERFTEST] API[%s] Drain[No] DataSize/B[%llu] Blocks[1] "
            "UBsize/KB[%u] Loop[%u] SingleCoreTime/us[%.6f]",
            ApiName(api), static_cast<unsigned long long>(bytes), UB_SIZE_KIB, param.loopCount, avgTimeUs);
    }
    result->api = static_cast<uint32_t>(api);
    result->exponent = static_cast<uint32_t>(__builtin_ctzll(bytes));
    result->elapsedNsHigh = static_cast<uint32_t>(elapsed >> 32);
    result->elapsedNsLow = static_cast<uint32_t>(elapsed & 0xFFFFFFFFULL);
    return ASCCOMM_SUCCESS;
}
asccomm_result ExecOp(const OpParam& param, const AlgResourceCtx& resCtx)
{
    if (param.testType > SDMA_PERFTEST_ALL || param.minExponent > param.maxExponent ||
        param.minExponent < SDMA_PERFTEST_MIN_EXPONENT || param.maxExponent > SDMA_PERFTEST_MAX_EXPONENT ||
        param.loopCount == 0U) {
        HCCL_ERROR(
            "[SDMA_PERFTEST] invalid configuration, testType[%u] (valid<=[%u]), exponent[%u-%u] (valid range [%u, "
            "%u]), "
            "loop[%u] (must be >0)",
            param.testType, SDMA_PERFTEST_ALL, param.minExponent, param.maxExponent, SDMA_PERFTEST_MIN_EXPONENT,
            SDMA_PERFTEST_MAX_EXPONENT, param.loopCount);
        return ASCCOMM_E_PARA;
    }

    if (resCtx.threads.empty() || resCtx.cclMem.addr == nullptr) {
        return ASCCOMM_E_PARA;
    }
    ThreadHandle thread = resCtx.threads[0];
    uint8_t* localBase = static_cast<uint8_t*>(resCtx.cclMem.addr);
    const uint64_t maxBytes = 1ULL << param.maxExponent;
    if (resCtx.cclMem.size < maxBytes * 2U) {
        HCCL_ERROR(
            "[SDMA_PERFTEST] ccl buffer is too small for source and destination, size[%llu], required[%llu]",
            static_cast<unsigned long long>(resCtx.cclMem.size), static_cast<unsigned long long>(maxBytes * 2U));
        return ASCCOMM_E_PARA;
    }
    uint8_t* reduceBase = localBase + maxBytes;
    auto* words = reinterpret_cast<uint32_t*>(localBase);
    for (uint64_t i = 0U; i < maxBytes / sizeof(uint32_t); ++i) {
        words[i] = param.myRank + 1U;
    }
    auto* reduceWords = reinterpret_cast<uint32_t*>(reduceBase);
    for (uint64_t i = 0U; i < maxBytes / sizeof(uint32_t); ++i) {
        reduceWords[i] = param.myRank + 1U;
    }

    const uint32_t beginApi = param.testType == SDMA_PERFTEST_ALL ? 0U : param.testType;
    const uint32_t endApi = param.testType == SDMA_PERFTEST_ALL ? 1U : param.testType;
    if (param.memoryType == SDMA_PERFTEST_MEM_HOST && param.testType == 1U) {
        HCCL_ERROR("[SDMA_PERFTEST] reduce is not supported for host memory; use copy or all");
        return ASCCOMM_E_PARA;
    }
    // host模式支持两种目标：local为本端device访问本端host，peer为本端device访问对端host。
    const bool isHostMode = param.memoryType == SDMA_PERFTEST_MEM_HOST;
    const bool isHostPeerRead = isHostMode && param.target == SDMA_PERFTEST_TARGET_PEER;
    const bool isHostMteRead = isHostMode && param.target == SDMA_PERFTEST_TARGET_MTE;
    if (isHostMode && param.hostReadableSize < maxBytes) {
        HCCL_ERROR(
            "[SDMA_PERFTEST] host mapped buffer readable size[%llu] is smaller than max read bytes[%llu]",
            static_cast<unsigned long long>(param.hostReadableSize), static_cast<unsigned long long>(maxBytes));
        return ASCCOMM_E_PARA;
    }
    const SdmaApi hostApi = isHostPeerRead ? SdmaApi::READ : (isHostMteRead ? SdmaApi::MTE_READ : SdmaApi::COPY);
    const uint32_t firstApi = isHostMode ? static_cast<uint32_t>(hostApi) : beginApi;
    const uint32_t lastApi = isHostMode ? static_cast<uint32_t>(hostApi) : endApi;
    ChannelHandle channel = 0;
    uint8_t* srcBase = localBase;
    if (isHostPeerRead) {
        if (resCtx.channels.empty()) {
            HCCL_ERROR("[SDMA_PERFTEST] host read requires a peer channel");
            return ASCCOMM_E_PARA;
        }
        channel = resCtx.channels[0].handle;
        srcBase = static_cast<uint8_t*>(resCtx.channels[0].remoteHostMem.addr);
        if (srcBase == nullptr || resCtx.channels[0].remoteHostMem.size < maxBytes) {
            HCCL_ERROR("[SDMA_PERFTEST] remote host memory is not registered on the peer channel");
            return ASCCOMM_E_PARA;
        }
    } else if (isHostMode) {
        // local/mte模式：源是本端host内存的device VA，目的是本端device buffer。
        srcBase = static_cast<uint8_t*>(param.inputPtr);
    }
    auto* results = static_cast<PerfResult*>(param.outputPtr);
    uint64_t resultIndex = 0U;
    const uint64_t maxResults = param.resultCount;
    for (uint32_t apiValue = firstApi; apiValue <= lastApi; ++apiValue) {
        const SdmaApi api = static_cast<SdmaApi>(apiValue);
        for (uint32_t exponent = param.minExponent; exponent <= param.maxExponent; ++exponent) {
            const uint64_t bytes = 1ULL << exponent;
            if (resultIndex < maxResults) {
                results[resultIndex] = {};
                CHK_RET(RunOperation(
                    api, thread, channel, srcBase, reduceBase, bytes, param, &results[resultIndex]));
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

extern "C" unsigned int AsccommLaunchSdmaPerftestAicpuKernel(OpParam* param)
{
    if (param == nullptr || param->resCtxDevice == nullptr || param->ctxSize == 0) {
        HCCL_ERROR("[SDMA_PERFTEST] missing resource context");
        return 1;
    }
    AlgResourceCtx resCtxDevice;
    char* ctx = static_cast<char*>(param->resCtxDevice);
    std::vector<char> seq(ctx, ctx + param->ctxSize);
    resCtxDevice.DeSerialize(seq);
    if (resCtxDevice.threads.empty()) {
        HCCL_ERROR("[SDMA_PERFTEST] thread resource is empty");
        return 1;
    }

    if (asccomm_thread_notify_wait_on_thread(resCtxDevice.threads[0], param->aicpuRecordCpuIdx, CUSTOM_TIMEOUT) !=
        ASCCOMM_SUCCESS) {
        HCCL_ERROR("failed to wait notify from host main stream");
        return 1;
    }

    if (ExecOp(*param, resCtxDevice) != ASCCOMM_SUCCESS) {
        HCCL_ERROR("sdma perftest orchestration failed");
        return 1;
    }

    if (asccomm_thread_notify_record_on_thread(resCtxDevice.threads[0], param->cpuThreadOnAicpu, 0) !=
        ASCCOMM_SUCCESS) {
        HCCL_ERROR("failed to record host main stream");
        return 1;
    }

    return 0;
}
