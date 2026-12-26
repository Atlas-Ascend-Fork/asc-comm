/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file roce_atomic_inline_kernel.cpp
 * \brief Device side of the Hcomm RoCE atomic/inline example.
 */

#include <cstdint>

#include "roce_atomic_inline_def.h"
#include "kernel_operator.h"
#include "asccomm/asccomm.h"

namespace HcommRoceAtomicExample {

class KernelHcommRoceAtomicInline {
#ifdef ASCCOMM_ROCE_BACKEND_MLX5
    using AsccommType = asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>;
#else
    using AsccommType = asc::asccomm<asc::COMM_PROTOCOL_ROCE>;
#endif

public:
    __aicore__ inline void Init(GM_ADDR context, AscendC::TPipe* pipe)
    {
        context_ = reinterpret_cast<__gm__ CommContext*>(context);
        channel_ = context_->channelHandle;
        localBuffer_ = reinterpret_cast<GM_ADDR>(context_->localBufferAddr);
        remoteBuffer_ = reinterpret_cast<GM_ADDR>(context_->remoteBufferAddr);

        pipe->InitBuffer(hcommBuf_, HCOMM_WORKSPACE_SIZE);
        hcommTensor_ = hcommBuf_.Get<uint8_t>();
        if (asccomm_.init(reinterpret_cast<__ubuf__ uint8_t*>(hcommTensor_.GetPhyAddr()), HCOMM_WORKSPACE_SIZE) ==
            asc::ASCCOMM_SUCCESS) {
            initOk_ = true;
        }
    }

    __aicore__ inline void Process()
    {
        context_->testResult = TEST_SUCCESS;
        if (!initOk_) {
            context_->testResult = TEST_HCOMM_INIT_FAILED;
            return;
        }

        GM_ADDR localFaaFetch = localBuffer_ + FAA_FETCH_OFFSET;
        if (asccomm_.atomic_faa_nbi<uint64_t, false>(
                channel_, remoteBuffer_ + FAA_VALUE_OFFSET, localFaaFetch, FAA_UINT64_ADD_VALUE) !=
            asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_ATOMIC_FAA_FAILED;
            return;
        }
        if (asccomm_.atomic_faa_nbi<int64_t, false>(
                channel_, remoteBuffer_ + FAA_VALUE_OFFSET + 8U, localFaaFetch + 8U, FAA_INT64_ADD_VALUE) !=
            asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_ATOMIC_FAA_FAILED;
            return;
        }

        GM_ADDR localCasFetch = localBuffer_ + CAS_FETCH_OFFSET;
        if (asccomm_.atomic_cas_nbi<uint64_t, false>(
                channel_, remoteBuffer_ + CAS_VALUE_OFFSET, localCasFetch, CAS_UINT64_COMPARE_VALUE,
                CAS_UINT64_SWAP_VALUE) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_ATOMIC_CAS_FAILED;
            return;
        }
        if (asccomm_.atomic_cas_nbi<int64_t, false>(
                channel_, remoteBuffer_ + CAS_VALUE_OFFSET + 8U, localCasFetch + 8U, CAS_INT64_COMPARE_VALUE,
                CAS_INT64_SWAP_VALUE) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_ATOMIC_CAS_FAILED;
            return;
        }

        if (asccomm_.write_value_nbi<int8_t, false>(channel_, remoteBuffer_ + INLINE_INT8_OFFSET, int8_t(-1)) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<uint8_t, false>(channel_, remoteBuffer_ + INLINE_UINT8_OFFSET, uint8_t(0x81U)) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<int16_t, false>(channel_, remoteBuffer_ + INLINE_INT16_OFFSET, int16_t(-300)) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<uint16_t, false>(
                channel_, remoteBuffer_ + INLINE_UINT16_OFFSET, uint16_t(0xBEEFU)) != asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<half, false>(channel_, remoteBuffer_ + INLINE_HALF_OFFSET, half(-1.5f)) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<bfloat16_t, false>(
                channel_, remoteBuffer_ + INLINE_BFLOAT16_OFFSET, bfloat16_t(-2.0f)) != asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<int32_t, false>(channel_, remoteBuffer_ + INLINE_INT32_OFFSET, int32_t(-400)) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<uint32_t, false>(
                channel_, remoteBuffer_ + INLINE_UINT32_OFFSET, uint32_t(0x89ABCDEFU)) != asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<float, false>(channel_, remoteBuffer_ + INLINE_FLOAT_OFFSET, -1.5f) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<int64_t, false>(channel_, remoteBuffer_ + INLINE_INT64_OFFSET, int64_t(-500)) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<uint64_t, false>(
                channel_, remoteBuffer_ + INLINE_UINT64_OFFSET, uint64_t(0x1122334455667788ULL)) !=
                asc::ASCCOMM_SUCCESS ||
            asccomm_.write_value_nbi<double, false>(channel_, remoteBuffer_ + INLINE_DOUBLE_OFFSET, -1.25) !=
                asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_WRITE_VALUE_FAILED;
            return;
        }

        if (asccomm_.commit<PIPE_S>(channel_) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_COMMIT_FAILED;
            return;
        }

        if (asccomm_.drain<PIPE_MTE3>(channel_) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_DRAIN_FAILED;
        }
    }

private:
    AscendC::TBuf<AscendC::TPosition::VECOUT> hcommBuf_;
    AscendC::LocalTensor<uint8_t> hcommTensor_;
    AsccommType asccomm_;
    __gm__ CommContext* context_{nullptr};
    AscendC::ChannelHandle channel_{0};
    GM_ADDR localBuffer_{nullptr};
    GM_ADDR remoteBuffer_{nullptr};
    bool initOk_{false};
};

__aicore__ inline void RunHcommRoceAtomicInlineKernel(GM_ADDR context)
{
    AscendC::TPipe pipe;
    KernelHcommRoceAtomicInline op;
    op.Init(context, &pipe);
    op.Process();
}

} // namespace HcommRoceAtomicExample

extern "C" __vector__ __global__ __aicore__ void kernel_asccomm_roce_atomic_inline(GM_ADDR context)
{
    HcommRoceAtomicExample::RunHcommRoceAtomicInlineKernel(context);
}

extern "C" void LaunchHcommRoceAtomicInline(
    uint64_t channel, uint64_t localBuffer, uint64_t remoteBuffer, __gm__ uint8_t* context, void* stream)
{
    (void)channel;
    (void)localBuffer;
    (void)remoteBuffer;
    kernel_asccomm_roce_atomic_inline<<<1, 0, stream>>>(context);
}
