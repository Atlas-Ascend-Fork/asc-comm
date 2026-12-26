/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file roce_api_perf_kernel.cpp
 * \brief Device side of the Hcomm RoCE batch API performance example.
 */

#include "kernel_operator.h"
#include "asccomm/asccomm.h"

#include "roce_api_perf_def.h"

namespace HcommRoceBatchApiPerfExample {

constexpr asc::wqe_entry ROCE_BATCH_NO_CQE_CFG = {
    .odr = 0,
    .fence = 0,
    .se = 0,
    .cqe = 0,
    .inline_en = 0,
};

class KernelRoceBatchApiPerf {
#ifdef ASCCOMM_ROCE_BACKEND_MLX5
    using AsccommType = asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>;
#else
    using AsccommType = asc::asccomm<asc::COMM_PROTOCOL_ROCE>;
#endif

public:
    __aicore__ inline void Init(GM_ADDR context, AscendC::TPipe* pipe)
    {
        context_ = reinterpret_cast<__gm__ KernelContext*>(context);
        localSendBuffer_ = reinterpret_cast<GM_ADDR>(context_->localSendBuffer);
        localRecvBuffer_ = reinterpret_cast<GM_ADDR>(context_->localRecvBuffer);
        remoteSendBuffer_ = reinterpret_cast<GM_ADDR>(context_->remoteSendBuffer);
        remoteRecvBuffer_ = reinterpret_cast<GM_ADDR>(context_->remoteRecvBuffer);
        pipe->InitBuffer(batchBuffer_, BATCH_BUFFER_BYTES);
        batchTensor_ = batchBuffer_.Get<uint8_t>();
    }

    __aicore__ inline bool IsLatencyMetric() const { return context_->metric == PERF_METRIC_LATENCY; }

    // 一次 launch 只测一个指标，由 host 侧保证先跑完所有数据量的时延、再跑所有数据量的带宽。
    template <uint32_t mode, uint32_t api, uint32_t metric>
    __aicore__ inline void Process()
    {
        context_->result = KERNEL_SUCCESS;

        if (!IsAligned64(localSendBuffer_) || !IsAligned64(localRecvBuffer_) || !IsAligned64(remoteSendBuffer_) ||
            !IsAligned64(remoteRecvBuffer_)) {
            context_->result = KERNEL_ADDRESS_UNALIGNED;
            return;
        }

        if constexpr (mode == PERF_MODE_NORMAL) {
            if constexpr (metric == PERF_METRIC_LATENCY) {
                (void)RunNormalLatency<api>();
            } else {
                (void)RunNormalBandwidth<api>();
            }
        } else {
            if constexpr (metric == PERF_METRIC_LATENCY) {
                RunBatchLatency<api>();
            } else {
                RunBatchBandwidth<api>();
            }
        }
    }

private:
    __aicore__ inline bool IsAligned64(GM_ADDR address) const
    {
        return (reinterpret_cast<uint64_t>(address) & (ROCE_ADDRESS_ALIGNMENT_BYTES - 1U)) == 0U;
    }

    template <uint32_t api>
    __aicore__ inline bool MakeBatchHandle(asc::roce_batch_handle& batchHandle)
    {
        batchHandle = asccomm_.make_batch_handle(
            static_cast<AscendC::ChannelHandle>(context_->channelHandle),
            reinterpret_cast<__ubuf__ uint8_t*>(batchTensor_.GetPhyAddr()), BATCH_BUFFER_BYTES,
            api == PERF_API_WRITE ? remoteRecvBuffer_ : remoteSendBuffer_, localSendBuffer_);
        if (batchHandle.channelHandle == 0U) {
            context_->result = KERNEL_MAKE_HANDLE_FAILED;
            return false;
        }
        return true;
    }

    // 时延测试：逐轮在关注接口前后打点，drain 在计时窗口之外，只用于回收本轮请求。
    template <uint32_t api>
    __aicore__ inline bool RunBatchLatency()
    {
        asc::roce_batch_handle batchHandle{};
        if (!MakeBatchHandle<api>(batchHandle)) {
            return false;
        }

        for (uint32_t run = 0U; run < TOTAL_RUN_COUNT; ++run) {
            const bool measure = run >= WARMUP_RUN_COUNT;
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t issueStart = AscendC::GetSystemCycle();
            (void)SubmitBatch<api>(batchHandle);
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t issueElapsed = AscendC::GetSystemCycle() - issueStart;

            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t commitStart = AscendC::GetSystemCycle();
            (void)asccomm_.batch_commit(batchHandle);
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t commitElapsed = AscendC::GetSystemCycle() - commitStart;
            const uint64_t issueCommitElapsed = AscendC::GetSystemCycle() - issueStart;

            (void)asccomm_.drain(batchHandle);

            if (measure) {
                context_->issueCycles += issueElapsed;
                context_->issueCommitCycles += issueCommitElapsed;
                context_->commitCycles += commitElapsed;
            }
        }
        return true;
    }

    // 带宽测试：每轮从 make_batch_handle 之后开始计时，到 drain 结束停止计时。
    template <uint32_t api>
    __aicore__ inline bool RunBatchBandwidth()
    {
        asc::roce_batch_handle batchHandle{};
        if (!MakeBatchHandle<api>(batchHandle)) {
            return false;
        }

        for (uint32_t run = 0U; run < TOTAL_RUN_COUNT; ++run) {
            const bool measure = run >= WARMUP_RUN_COUNT;
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t bandwidthStart = AscendC::GetSystemCycle();
            (void)SubmitBatch<api>(batchHandle);
            (void)asccomm_.batch_commit(batchHandle);
            (void)asccomm_.drain(batchHandle);
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t bandwidthElapsed = AscendC::GetSystemCycle() - bandwidthStart;
            if (measure) {
                context_->bandwidthCycles += bandwidthElapsed;
            }
        }
        return true;
    }

    // 时延测试：逐轮在 write/read 下发前后打点，drain 在计时窗口之外，只用于回收本轮请求。
    template <uint32_t api>
    __aicore__ inline bool RunNormalLatency()
    {
        (void)asccomm_.init(reinterpret_cast<__ubuf__ uint8_t*>(batchTensor_.GetPhyAddr()), asc::ASCCOMM_UB_BUF_SIZE);
        for (uint32_t run = 0U; run < TOTAL_RUN_COUNT; ++run) {
            const bool measure = run >= WARMUP_RUN_COUNT;
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t issueStart = AscendC::GetSystemCycle();
            (void)SubmitNormal<api>();
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t issueElapsed = AscendC::GetSystemCycle() - issueStart;

            (void)asccomm_.drain(static_cast<AscendC::ChannelHandle>(context_->channelHandle));

            if (measure) {
                context_->issueCycles += issueElapsed;
            }
        }
        return true;
    }

    // 带宽测试：分别统计 NORMAL_RUN_LOOP 次 write/read + 一次 drain，以及一次 write/read + 一次 drain。
    template <uint32_t api>
    __aicore__ inline bool RunNormalBandwidth()
    {
        (void)asccomm_.init(reinterpret_cast<__ubuf__ uint8_t*>(batchTensor_.GetPhyAddr()), asc::ASCCOMM_UB_BUF_SIZE);
        for (uint32_t run = 0U; run < TOTAL_RUN_COUNT; ++run) {
            const bool measure = run >= WARMUP_RUN_COUNT;
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t bandwidthStart = AscendC::GetSystemCycle();
            (void)SubmitNormal<api>();
            (void)asccomm_.drain(static_cast<AscendC::ChannelHandle>(context_->channelHandle));
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t bandwidthElapsed = AscendC::GetSystemCycle() - bandwidthStart;
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t onceStart = AscendC::GetSystemCycle();
            (void)SubmitNormalOnce<api>();
            (void)asccomm_.drain(static_cast<AscendC::ChannelHandle>(context_->channelHandle));
            AscendC::PipeBarrier<PIPE_ALL>();
            const uint64_t onceElapsed = AscendC::GetSystemCycle() - onceStart;

            if (measure) {
                context_->bandwidthCycles += bandwidthElapsed;
                context_->bandwidthOnceCycles += onceElapsed;
            }
        }
        return true;
    }

    // 带宽测试：只下发一次请求，commit=true 且 cqe=1，使 drain 可以等待该请求完成。
    template <uint32_t api>
    __aicore__ inline void SubmitNormalOnce()
    {
        if constexpr (api == PERF_API_WRITE) {
            (void)asccomm_.write_nbi<true, PIPE_S, PIPE_MTE3>(
                static_cast<AscendC::ChannelHandle>(context_->channelHandle), remoteRecvBuffer_, localSendBuffer_,
                context_->dataSize);
        } else {
            (void)asccomm_.read_nbi<true, PIPE_S, PIPE_MTE3>(
                static_cast<AscendC::ChannelHandle>(context_->channelHandle), localRecvBuffer_, remoteSendBuffer_,
                context_->dataSize);
        }
    }

    template <uint32_t api>
    __aicore__ inline void SubmitNormal()
    {
        const uint64_t slotStride = GET_ROCE_SLOT_STRIDE(context_->dataSize);
        for (uint32_t i = 0U; i + 1U < NORMAL_RUN_LOOP; ++i) {
            const uint64_t slotOffset = static_cast<uint64_t>(i) * slotStride;
            if constexpr (api == PERF_API_WRITE) {
                (void)asccomm_.write_nbi<false, PIPE_S, PIPE_MTE3, ROCE_BATCH_NO_CQE_CFG>(
                    static_cast<AscendC::ChannelHandle>(context_->channelHandle), remoteRecvBuffer_ + slotOffset,
                    localSendBuffer_ + slotOffset, context_->dataSize);
            } else {
                (void)asccomm_.read_nbi<false, PIPE_S, PIPE_MTE3, ROCE_BATCH_NO_CQE_CFG>(
                    static_cast<AscendC::ChannelHandle>(context_->channelHandle), localRecvBuffer_ + slotOffset,
                    remoteSendBuffer_ + slotOffset, context_->dataSize);
            }
        }
        const uint64_t lastSlotOffset = static_cast<uint64_t>(NORMAL_RUN_LOOP - 1U) * slotStride;
        if constexpr (api == PERF_API_WRITE) {
            (void)asccomm_.write_nbi<true, PIPE_S, PIPE_MTE3>(
                static_cast<AscendC::ChannelHandle>(context_->channelHandle), remoteRecvBuffer_ + lastSlotOffset,
                localSendBuffer_ + lastSlotOffset, context_->dataSize);
        } else {
            (void)asccomm_.read_nbi<true, PIPE_S, PIPE_MTE3>(
                static_cast<AscendC::ChannelHandle>(context_->channelHandle), localRecvBuffer_ + lastSlotOffset,
                remoteSendBuffer_ + lastSlotOffset, context_->dataSize);
        }
    }

    template <uint32_t api>
    __aicore__ inline int32_t SubmitBatch(asc::roce_batch_handle& batchHandle)
    {
        const uint64_t slotStride = GET_ROCE_SLOT_STRIDE(context_->dataSize);
        for (uint32_t i = 0U; i + 1U < context_->batchSize; ++i) {
            const uint64_t slotOffset = static_cast<uint64_t>(i) * slotStride;
            if constexpr (api == PERF_API_WRITE) {
                (void)asccomm_.write_nbi<ROCE_BATCH_NO_CQE_CFG>(
                    batchHandle, remoteRecvBuffer_ + slotOffset, localSendBuffer_ + slotOffset, context_->dataSize);
            } else {
                (void)asccomm_.read_nbi<ROCE_BATCH_NO_CQE_CFG>(
                    batchHandle, localRecvBuffer_ + slotOffset, remoteSendBuffer_ + slotOffset, context_->dataSize);
            }
        }

        // The final request in the batch generates the only CQE, so Drain can wait for all requests.
        const uint64_t lastSlotOffset = static_cast<uint64_t>(context_->batchSize - 1U) * slotStride;
        if constexpr (api == PERF_API_WRITE) {
            (void)asccomm_.write_nbi(
                batchHandle, remoteRecvBuffer_ + lastSlotOffset, localSendBuffer_ + lastSlotOffset, context_->dataSize);
        } else {
            (void)asccomm_.read_nbi(
                batchHandle, localRecvBuffer_ + lastSlotOffset, remoteSendBuffer_ + lastSlotOffset, context_->dataSize);
        }
        return asc::ASCCOMM_SUCCESS;
    }

    AscendC::TBuf<AscendC::TPosition::VECOUT> batchBuffer_;
    AscendC::LocalTensor<uint8_t> batchTensor_;
    AsccommType asccomm_;
    __gm__ KernelContext* context_{nullptr};
    GM_ADDR localSendBuffer_{nullptr};
    GM_ADDR localRecvBuffer_{nullptr};
    GM_ADDR remoteSendBuffer_{nullptr};
    GM_ADDR remoteRecvBuffer_{nullptr};
};

} // namespace HcommRoceBatchApiPerfExample

extern "C" __vector__ __global__ __aicore__ void asccomm_roce_api_perf_batch_write_kernel(GM_ADDR context)
{
    AscendC::TPipe pipe;
    HcommRoceBatchApiPerfExample::KernelRoceBatchApiPerf op;
    op.Init(context, &pipe);
    if (op.IsLatencyMetric()) {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_BATCH, HcommRoceBatchApiPerfExample::PERF_API_WRITE,
            HcommRoceBatchApiPerfExample::PERF_METRIC_LATENCY>();
    } else {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_BATCH, HcommRoceBatchApiPerfExample::PERF_API_WRITE,
            HcommRoceBatchApiPerfExample::PERF_METRIC_BANDWIDTH>();
    }
}

extern "C" __vector__ __global__ __aicore__ void asccomm_roce_api_perf_batch_read_kernel(GM_ADDR context)
{
    AscendC::TPipe pipe;
    HcommRoceBatchApiPerfExample::KernelRoceBatchApiPerf op;
    op.Init(context, &pipe);
    if (op.IsLatencyMetric()) {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_BATCH, HcommRoceBatchApiPerfExample::PERF_API_READ,
            HcommRoceBatchApiPerfExample::PERF_METRIC_LATENCY>();
    } else {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_BATCH, HcommRoceBatchApiPerfExample::PERF_API_READ,
            HcommRoceBatchApiPerfExample::PERF_METRIC_BANDWIDTH>();
    }
}

extern "C" __vector__ __global__ __aicore__ void asccomm_roce_api_perf_normal_write_kernel(GM_ADDR context)
{
    AscendC::TPipe pipe;
    HcommRoceBatchApiPerfExample::KernelRoceBatchApiPerf op;
    op.Init(context, &pipe);
    if (op.IsLatencyMetric()) {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_NORMAL, HcommRoceBatchApiPerfExample::PERF_API_WRITE,
            HcommRoceBatchApiPerfExample::PERF_METRIC_LATENCY>();
    } else {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_NORMAL, HcommRoceBatchApiPerfExample::PERF_API_WRITE,
            HcommRoceBatchApiPerfExample::PERF_METRIC_BANDWIDTH>();
    }
}

extern "C" __vector__ __global__ __aicore__ void asccomm_roce_api_perf_normal_read_kernel(GM_ADDR context)
{
    AscendC::TPipe pipe;
    HcommRoceBatchApiPerfExample::KernelRoceBatchApiPerf op;
    op.Init(context, &pipe);
    if (op.IsLatencyMetric()) {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_NORMAL, HcommRoceBatchApiPerfExample::PERF_API_READ,
            HcommRoceBatchApiPerfExample::PERF_METRIC_LATENCY>();
    } else {
        op.Process<
            HcommRoceBatchApiPerfExample::PERF_MODE_NORMAL, HcommRoceBatchApiPerfExample::PERF_API_READ,
            HcommRoceBatchApiPerfExample::PERF_METRIC_BANDWIDTH>();
    }
}

void LaunchHcommRoceApiPerfBatchWrite(void* stream, uint64_t context)
{
    asccomm_roce_api_perf_batch_write_kernel<<<1, 0, stream>>>(reinterpret_cast<GM_ADDR>(context));
}

void LaunchHcommRoceApiPerfBatchRead(void* stream, uint64_t context)
{
    asccomm_roce_api_perf_batch_read_kernel<<<1, 0, stream>>>(reinterpret_cast<GM_ADDR>(context));
}

void LaunchHcommRoceApiPerfNormalWrite(void* stream, uint64_t context)
{
    asccomm_roce_api_perf_normal_write_kernel<<<1, 0, stream>>>(reinterpret_cast<GM_ADDR>(context));
}

void LaunchHcommRoceApiPerfNormalRead(void* stream, uint64_t context)
{
    asccomm_roce_api_perf_normal_read_kernel<<<1, 0, stream>>>(reinterpret_cast<GM_ADDR>(context));
}
