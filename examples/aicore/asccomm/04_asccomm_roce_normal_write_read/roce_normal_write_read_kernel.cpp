/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/*!
 * \file roce_normal_write_read_kernel.cpp
 * \brief Device side of the Hcomm RoCE normal write/read example.
 */

#include <cstdint>

#include "roce_normal_rw_def.h"
#include "kernel_operator.h"
#include "asccomm/asccomm.h"

namespace HcommRoceExample {

class KernelHcommRoceWriteRead {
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

        if (asccomm_.lock(channel_) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_LOCK_FAILED;
            return;
        }

        GM_ADDR writeSrc = localBuffer_;
        GM_ADDR writeDst = remoteBuffer_ + context_->dataSize;
        if (asccomm_.write_nbi<false>(channel_, writeDst, writeSrc, context_->dataSize) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_WRITE_FAILED;
            return;
        }

        GM_ADDR readDst = localBuffer_ + 2U * context_->dataSize;
        GM_ADDR readSrc = remoteBuffer_;
        if (asccomm_.read_nbi<false>(channel_, readDst, readSrc, context_->dataSize) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_READ_FAILED;
            return;
        }

        if (asccomm_.commit<PIPE_S>(channel_) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_COMMIT_FAILED;
            return;
        }

        if (asccomm_.unlock(channel_) != asc::ASCCOMM_SUCCESS) {
            context_->testResult = TEST_HCOMM_UNLOCK_FAILED;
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

__aicore__ inline void RunHcommRoceKernel(GM_ADDR context)
{
    AscendC::TPipe pipe;
    KernelHcommRoceWriteRead op;
    op.Init(context, &pipe);
    op.Process();
}

} // namespace HcommRoceExample

extern "C" __vector__ __global__ __aicore__ void kernel_asccomm_roce_write_read_nbi(GM_ADDR context)
{
    HcommRoceExample::RunHcommRoceKernel(context);
}

extern "C" void LaunchHcommRoceWriteRead(
    uint64_t channel, uint64_t localBuffer, uint64_t remoteBuffer, __gm__ uint8_t* context, void* stream)
{
    (void)channel;
    (void)localBuffer;
    (void)remoteBuffer;
    kernel_asccomm_roce_write_read_nbi<<<1, 0, stream>>>(context);
}
