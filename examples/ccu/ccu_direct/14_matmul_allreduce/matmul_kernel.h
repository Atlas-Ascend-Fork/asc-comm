/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef MATMUL_ALLREDUCE_MATMUL_KERNEL_H
#define MATMUL_ALLREDUCE_MATMUL_KERNEL_H

#include "kernel_operator.h"
#include "utils/std/cmath.h"

namespace ops_mm_ar {

constexpr uint32_t CCU_MAX_TILES = 64;
constexpr uint32_t FREE_SLOT_BYTES = 128;

// Host 填充的映射/同步信息
struct CcuMappedAddrs {
    uint64_t eventVa[CCU_MAX_TILES]; // 正向就绪事件槽（按 buffer+核分组）
    uint64_t freeGmAddr;             // 反向同步计数 GM 地址（CCU 写释放计数，AIC 轮询）
    uint64_t kLocal;                 // AIC matmul 运行期 K 分片长度（= KK / rankSize）
};

constexpr uint32_t CUBE_BLOCK = 16;
constexpr uint32_t L0_PINGPONG_BYTES = 32 * 1024;
constexpr uint32_t L1_PINGPONG_BYTES = 256 * 1024;
constexpr bool IS_B_TRANSPOSE = true;

// Ascend C matmul（Scenario 1）：本 rank 计算 [M,kLocal] x [kLocal,N] 部分和，fp32 Fixpipe 到 tempGm
template <
    uint32_t M, uint32_t N, uint32_t baseM, uint32_t baseK, uint32_t baseN, uint32_t singleCoreM, uint32_t singleCoreN,
    uint32_t stepKa, uint32_t stepKb>
class KernelMmatmulAllReduce {
public:
    __aicore__ inline KernelMmatmulAllReduce() {}

    __aicore__ inline void Init(__gm__ void* a, __gm__ void* b, __gm__ void* tempGm, CcuMappedAddrs mapped)
    {
        aGMOri.SetGlobalBuffer((__gm__ half*)a);
        bGMOri.SetGlobalBuffer((__gm__ half*)b);
        cGMOri.SetGlobalBuffer((__gm__ float*)tempGm); // fp32 输出到 tempGm
        mappedAddrs = mapped;
        kLocal = static_cast<uint32_t>(mapped.kLocal);
    }

    __aicore__ inline void Process()
    {
        InitComputeParams();
        uint32_t a1PingpongSize = baseM * baseK * stepKa;
        uint32_t b1PingpongSize = baseK * baseN * stepKb;
        uint32_t a2PingpongSize = baseM * baseK;
        uint32_t b2PingpongSize = baseK * baseN;

        AscendC::LocalTensor<half> a1LocalPing(AscendC::TPosition::A1, 0, a1PingpongSize);
        AscendC::LocalTensor<half> a1LocalPong(AscendC::TPosition::A1, a1PingpongSize * sizeof(half), a1PingpongSize);
        AscendC::LocalTensor<half> a2LocalPing(AscendC::TPosition::A2, 0, a2PingpongSize);
        AscendC::LocalTensor<half> a2LocalPong(AscendC::TPosition::A2, L0_PINGPONG_BYTES, a2PingpongSize);
        AscendC::LocalTensor<half> b1LocalPing(AscendC::TPosition::B1, L1_PINGPONG_BYTES, b1PingpongSize);
        AscendC::LocalTensor<half> b1LocalPong(
            AscendC::TPosition::B1, L1_PINGPONG_BYTES + b1PingpongSize * sizeof(half), b1PingpongSize);
        AscendC::LocalTensor<half> b2LocalPing(AscendC::TPosition::B2, 0, b2PingpongSize);
        AscendC::LocalTensor<half> b2LocalPong(AscendC::TPosition::B2, L0_PINGPONG_BYTES, b2PingpongSize);
        AscendC::LocalTensor<float> cLocal(AscendC::TPosition::CO1, 0, baseM * baseN);

        ProcessLoop(
            a1LocalPing, a1LocalPong, a2LocalPing, a2LocalPong, b1LocalPing, b1LocalPong, b2LocalPing, b2LocalPong,
            cLocal);

        // 全部 tile 完成，outGm 由 CCU 写入
        AscendC::PipeBarrier<PIPE_ALL>();
    }

private:
    __aicore__ inline void ProcessLoop(
        AscendC::LocalTensor<half>& a1LocalPing, AscendC::LocalTensor<half>& a1LocalPong,
        AscendC::LocalTensor<half>& a2LocalPing, AscendC::LocalTensor<half>& a2LocalPong,
        AscendC::LocalTensor<half>& b1LocalPing, AscendC::LocalTensor<half>& b1LocalPong,
        AscendC::LocalTensor<half>& b2LocalPing, AscendC::LocalTensor<half>& b2LocalPong,
        AscendC::LocalTensor<float>& cLocal)
    {
        uint32_t a1NextKChunkIdx = 0;
        uint32_t b1NextKChunkIdx = 0;
        uint8_t a1CopyInIdx = 0;
        uint8_t b1CopyInIdx = 0;

        AscendC::SetFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID0);
        AscendC::SetFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID1);
        AscendC::SetFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID2);
        AscendC::SetFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID3);
        AscendC::SetFlag<AscendC::HardEvent::M_MTE1>(EVENT_ID0);
        AscendC::SetFlag<AscendC::HardEvent::M_MTE1>(EVENT_ID1);

        for (uint32_t mBlockIdx = 0; mBlockIdx < mLoopCount; mBlockIdx++) {
            for (uint32_t nBlockIdx = 0; nBlockIdx < nLoopCount; nBlockIdx++) {
                a1NextKChunkIdx = 0;
                b1NextKChunkIdx = 0;
                a1CopyInIdx = 0;
                b1CopyInIdx = 0;

                AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID0);
                DataCopyInA(a1LocalPing, a1NextKChunkIdx, mBlockIdx);
                AscendC::SetFlag<AscendC::HardEvent::MTE2_MTE1>(EVENT_ID0);
                a1NextKChunkIdx += stepKa;
                a1CopyInIdx ^= 1;

                AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID2);
                DataCopyInB(b1LocalPing, b1NextKChunkIdx, nBlockIdx);
                AscendC::SetFlag<AscendC::HardEvent::MTE2_MTE1>(EVENT_ID2);
                b1NextKChunkIdx += stepKb;
                b1CopyInIdx ^= 1;

                for (uint32_t kBlockIdx = 0; kBlockIdx < kLoopCount; kBlockIdx++) {
                    uint32_t a1ReadIdx = (kBlockIdx / stepKa) % 2;
                    uint32_t b1ReadIdx = (kBlockIdx / stepKb) % 2;
                    uint32_t kOffsetInChunkA = kBlockIdx % stepKa;
                    uint32_t kOffsetInChunkB = kBlockIdx % stepKb;

                    AscendC::LocalTensor<half> a1ReadBuf = (a1ReadIdx == 0) ? a1LocalPing : a1LocalPong;
                    AscendC::LocalTensor<half> b1ReadBuf = (b1ReadIdx == 0) ? b1LocalPing : b1LocalPong;
                    int32_t a1ReadEvent = (a1ReadIdx == 0) ? EVENT_ID0 : EVENT_ID1;
                    int32_t b1ReadEvent = (b1ReadIdx == 0) ? EVENT_ID2 : EVENT_ID3;

                    AscendC::LocalTensor<half> a2Local = (mte1DBFlag == 0) ? a2LocalPing : a2LocalPong;
                    AscendC::LocalTensor<half> b2Local = (mte1DBFlag == 0) ? b2LocalPing : b2LocalPong;

                    AscendC::WaitFlag<AscendC::HardEvent::M_MTE1>(mte1DBFlag);
                    if (kOffsetInChunkA == 0) {
                        AscendC::WaitFlag<AscendC::HardEvent::MTE2_MTE1>(a1ReadEvent);
                    }
                    if (kOffsetInChunkB == 0) {
                        AscendC::WaitFlag<AscendC::HardEvent::MTE2_MTE1>(b1ReadEvent);
                    }

                    DataLoadA(a1ReadBuf, a2Local, mBlockIdx, kOffsetInChunkA);
                    DataLoadB(b1ReadBuf, b2Local, nBlockIdx, kOffsetInChunkB);

                    if ((kOffsetInChunkA + 1) == stepKa) {
                        AscendC::SetFlag<AscendC::HardEvent::MTE1_MTE2>(a1ReadEvent);
                    }
                    if ((kOffsetInChunkB + 1) == stepKb) {
                        AscendC::SetFlag<AscendC::HardEvent::MTE1_MTE2>(b1ReadEvent);
                    }

                    Compute(cLocal, a2Local, b2Local, kBlockIdx, mBlockIdx, nBlockIdx);

                    if (((kBlockIdx == 0) || ((kOffsetInChunkB + 1) == stepKb)) && b1NextKChunkIdx < kLoopCount) {
                        AscendC::LocalTensor<half> b1WriteBuf = (b1CopyInIdx == 0) ? b1LocalPing : b1LocalPong;
                        int32_t b1WriteEvent = (b1CopyInIdx == 0) ? EVENT_ID2 : EVENT_ID3;
                        AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(b1WriteEvent);
                        DataCopyInB(b1WriteBuf, b1NextKChunkIdx, nBlockIdx);
                        AscendC::SetFlag<AscendC::HardEvent::MTE2_MTE1>(b1WriteEvent);
                        b1NextKChunkIdx += stepKb;
                        b1CopyInIdx ^= 1;
                    }
                    if (((kBlockIdx == 0) || ((kOffsetInChunkA + 1) == stepKa)) && a1NextKChunkIdx < kLoopCount) {
                        AscendC::LocalTensor<half> a1WriteBuf = (a1CopyInIdx == 0) ? a1LocalPing : a1LocalPong;
                        int32_t a1WriteEvent = (a1CopyInIdx == 0) ? EVENT_ID0 : EVENT_ID1;
                        AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(a1WriteEvent);
                        DataCopyInA(a1WriteBuf, a1NextKChunkIdx, mBlockIdx);
                        AscendC::SetFlag<AscendC::HardEvent::MTE2_MTE1>(a1WriteEvent);
                        a1NextKChunkIdx += stepKa;
                        a1CopyInIdx ^= 1;
                    }
                }
                if (nBlockIdx == 0) {
                    // ping-pong 复用：tile >= 2 时先等 CCU 释放对应 buffer（freeCount[b] >= t/2）
                    WaitBufferFree(mBlockIdx);
                }
                CopyOut(cLocal, mBlockIdx, nBlockIdx);
            }
            SignalTile(mBlockIdx);
        }

        AscendC::WaitFlag<AscendC::HardEvent::M_MTE1>(EVENT_ID0);
        AscendC::WaitFlag<AscendC::HardEvent::M_MTE1>(EVENT_ID1);
        AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID0);
        AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID1);
        AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID2);
        AscendC::WaitFlag<AscendC::HardEvent::MTE1_MTE2>(EVENT_ID3);
    }

    __aicore__ inline void InitComputeParams()
    {
        constexpr uint32_t mIter = AscendC::Std::ceil_div(M, singleCoreM);
        mIterIdx = AscendC::GetBlockIdx() % mIter;
        nIterIdx = AscendC::GetBlockIdx() / mIter;

        uint64_t gmOffsetA = mIterIdx * singleCoreM * kLocal;
        uint64_t gmOffsetB = IS_B_TRANSPOSE ? nIterIdx * kLocal * singleCoreN : nIterIdx * singleCoreN;
        uint64_t gmOffsetC = mIterIdx * singleCoreM * N + nIterIdx * singleCoreN;
        aGM = aGMOri[gmOffsetA];
        bGM = bGMOri[gmOffsetB];
        cGM = cGMOri[gmOffsetC];

        actualSingleCoreM = M - mIterIdx * singleCoreM;
        actualSingleCoreM = actualSingleCoreM < singleCoreM ? actualSingleCoreM : singleCoreM;
        actualSingleCoreN = N - nIterIdx * singleCoreN;
        actualSingleCoreN = actualSingleCoreN < singleCoreN ? actualSingleCoreN : singleCoreN;

        kLoopCount = AscendC::Std::ceil_div(kLocal, baseK);
        mLoopCount = AscendC::Std::ceil_div(actualSingleCoreM, baseM);
        nLoopCount = AscendC::Std::ceil_div(actualSingleCoreN, baseN);

        baseNCount = actualSingleCoreN / baseN;
        tailN = actualSingleCoreN % baseN;
        tailNAlign = AscendC::Std::ceil_div(tailN, CUBE_BLOCK) * CUBE_BLOCK;
        baseMCount = actualSingleCoreM / baseM;
        tailM = actualSingleCoreM % baseM;
        tailMAlign = AscendC::Std::ceil_div(tailM, CUBE_BLOCK) * CUBE_BLOCK;
    }

    __aicore__ inline void DataCopyInA(AscendC::LocalTensor<half> a1Local, uint32_t kChunkIdx, uint32_t mBlockIdx)
    {
        uint32_t curM = (mBlockIdx != baseMCount) ? baseM : tailM;
        AscendC::Nd2NzParams nd2nzParams;
        nd2nzParams.ndNum = 1;
        nd2nzParams.nValue = curM;
        nd2nzParams.dValue = baseK * stepKa;
        nd2nzParams.srcNdMatrixStride = 0;
        nd2nzParams.srcDValue = kLocal;
        nd2nzParams.dstNzC0Stride = baseM;
        nd2nzParams.dstNzNStride = 1;
        nd2nzParams.dstNzMatrixStride = 0;
        AscendC::DataCopy(a1Local, aGM[kChunkIdx * baseK + mBlockIdx * kLocal * baseM], nd2nzParams);
    }

    __aicore__ inline void DataCopyInB(AscendC::LocalTensor<half> b1Local, uint32_t kChunkIdx, uint32_t nBlockIdx)
    {
        uint32_t curN = (nBlockIdx != baseNCount) ? baseN : tailN;
        AscendC::Nd2NzParams nd2nzParams;
        nd2nzParams.ndNum = 1;
        nd2nzParams.nValue = curN;
        nd2nzParams.dValue = baseK * stepKb;
        nd2nzParams.srcNdMatrixStride = 0;
        nd2nzParams.srcDValue = kLocal;
        nd2nzParams.dstNzC0Stride = baseN;
        nd2nzParams.dstNzNStride = 1;
        nd2nzParams.dstNzMatrixStride = 0;
        AscendC::DataCopy(b1Local, bGM[kChunkIdx * baseK + nBlockIdx * baseN * kLocal], nd2nzParams);
    }

    // 仅支持 __NPU_ARCH__ == 3510（Ascend 950PR&DT / A5）
    __aicore__ inline void DataLoadA(
        AscendC::LocalTensor<half> a1Local, AscendC::LocalTensor<half> a2Local, uint32_t mBlockIdx,
        uint32_t kOffsetInChunkA)
    {
        uint32_t srcAddr = kOffsetInChunkA * baseK * baseM;
        uint32_t curMAlign = (mBlockIdx != baseMCount) ? baseM : tailMAlign;
        AscendC::LoadData2DParamsV2 loadDataParams;
        loadDataParams.mStartPosition = 0;
        loadDataParams.kStartPosition = 0;
        loadDataParams.mStep = AscendC::Std::ceil_div(curMAlign, CUBE_BLOCK);
        loadDataParams.kStep = AscendC::Std::ceil_div(baseK, CUBE_BLOCK);
        loadDataParams.srcStride = AscendC::Std::ceil_div(baseM, CUBE_BLOCK);
        loadDataParams.dstStride = AscendC::Std::ceil_div(curMAlign, CUBE_BLOCK);
        loadDataParams.sid = 0;
        loadDataParams.ifTranspose = false;
        AscendC::LoadData(a2Local, a1Local[srcAddr], loadDataParams);
    }

    // 仅支持 __NPU_ARCH__ == 3510（Ascend 950PR&DT / A5）
    __aicore__ inline void DataLoadB(
        AscendC::LocalTensor<half> b1Local, AscendC::LocalTensor<half> b2Local, uint32_t nBlockIdx,
        uint32_t kOffsetInChunkB)
    {
        uint32_t srcAddr = kOffsetInChunkB * baseK * (IS_B_TRANSPOSE ? baseN : CUBE_BLOCK);
        uint32_t curNAlign = (nBlockIdx != baseNCount) ? baseN : tailNAlign;
        AscendC::LoadData2DParamsV2 loadDataParams;
        loadDataParams.mStartPosition = 0;
        loadDataParams.kStartPosition = 0;
        loadDataParams.mStep = AscendC::Std::ceil_div(curNAlign, CUBE_BLOCK);
        loadDataParams.kStep = AscendC::Std::ceil_div(baseK * sizeof(half), 32);
        loadDataParams.srcStride = AscendC::Std::ceil_div(baseN, CUBE_BLOCK);
        loadDataParams.dstStride = AscendC::Std::ceil_div(curNAlign, CUBE_BLOCK);
        loadDataParams.ifTranspose = false;
        AscendC::LoadData(b2Local, b1Local[srcAddr], loadDataParams);
    }

    __aicore__ inline void Compute(
        AscendC::LocalTensor<float> cLocal, AscendC::LocalTensor<half> a2Local, AscendC::LocalTensor<half> b2Local,
        uint32_t kBlockIdx, uint32_t mBlockIdx, uint32_t nBlockIdx)
    {
        AscendC::SetFlag<AscendC::HardEvent::MTE1_M>(mte1DBFlag);
        AscendC::WaitFlag<AscendC::HardEvent::MTE1_M>(mte1DBFlag);
        uint32_t curM = (mBlockIdx != baseMCount) ? baseM : tailM;
        uint32_t curN = (nBlockIdx != baseNCount) ? baseN : tailN;
        AscendC::MmadParams mmadParams;
        mmadParams.m = curM;
        mmadParams.n = curN;
        mmadParams.k = baseK;
        mmadParams.cmatrixInitVal = (kBlockIdx == 0);
        mmadParams.unitFlag = (kBlockIdx != kLoopCount - 1) ? 2 : 3;
        AscendC::Mmad(cLocal, a2Local, b2Local, mmadParams);
        AscendC::SetFlag<AscendC::HardEvent::M_MTE1>(mte1DBFlag);
        mte1DBFlag ^= 1;
    }

    // tile t>=2 写 buffer b 前等待 CCU 释放：freeCount[b] >= t/2
    __aicore__ inline void WaitBufferFree(uint32_t mBlockIdx)
    {
        if (mBlockIdx < 2U) {
            return;
        }
        const uint32_t bufIdx = mBlockIdx & 1U;
        const uint64_t expected = static_cast<uint64_t>(mBlockIdx / 2U);
        __gm__ uint64_t* freeAddr = reinterpret_cast<__gm__ uint64_t*>(
            mappedAddrs.freeGmAddr + static_cast<uint64_t>(bufIdx) * FREE_SLOT_BYTES);
        while (AscendC::ReadGmBypassDCache(freeAddr) < expected) {
            AscendC::Nop<10>();
        }
    }

    // CO1 -> tempGm（fp32，[M,NN] 行主序）；偶数 mBlockIdx 写 ping，奇数写 pong
    __aicore__ inline void CopyOut(AscendC::LocalTensor<float> cLocal, uint32_t mBlockIdx, uint32_t nBlockIdx)
    {
        uint32_t curMAlign = (mBlockIdx != baseMCount) ? baseM : tailMAlign;
        uint32_t curM = (mBlockIdx != baseMCount) ? baseM : tailM;
        uint32_t curN = (nBlockIdx != baseNCount) ? baseN : tailN;
        uint32_t bufIdx = mBlockIdx & 1U;
        AscendC::FixpipeParamsV220 fixpipeParams;
        fixpipeParams.nSize = curN;
        fixpipeParams.mSize = curM;
        fixpipeParams.srcStride = curMAlign;
        fixpipeParams.dstStride = N;                   // 全行步长 NN（[M,NN] 行主序）
        fixpipeParams.quantPre = QuantMode_t::NoQuant; // fp32 直通
        fixpipeParams.ndNum = 1;
        fixpipeParams.srcNdStride = 0;
        fixpipeParams.dstNdStride = 0;
        fixpipeParams.unitFlag = 3;
        AscendC::Fixpipe(cGM[bufIdx * baseM * N + nBlockIdx * baseN], cLocal, fixpipeParams);
    }

    // 在当前 buffer 分组的 event 上置本核 bit（event mask 16 bit，超过 16 核按组拆分）
    __aicore__ inline void SignalTile(uint32_t mBlockIdx)
    {
        constexpr uint32_t eventGroupNum = ((N / singleCoreN) + 15U) / 16U;
        AscendC::SetFlag<AscendC::HardEvent::FIX_S>(EVENT_ID0);
        AscendC::WaitFlag<AscendC::HardEvent::FIX_S>(EVENT_ID0); // PIPE_S 等 PIPE_FIX 写完 tempGm
        uint32_t bufIdx = mBlockIdx & 1U;
        uint32_t group = nIterIdx / 16U;
        uint32_t bitIdx = nIterIdx % 16U;
        uint64_t bit = static_cast<uint64_t>(1) << bitIdx;
        uint32_t evtIdx = bufIdx * eventGroupNum + group;
        AscendC::WriteGmBypassDCache<uint64_t>(reinterpret_cast<__gm__ uint64_t*>(mappedAddrs.eventVa[evtIdx]), bit);
        AscendC::DataSyncBarrier<AscendC::MemDsbT::ALL>();
    }

private:
    AscendC::GlobalTensor<half> aGM;
    AscendC::GlobalTensor<half> bGM;
    AscendC::GlobalTensor<float> cGM;
    AscendC::GlobalTensor<half> aGMOri;
    AscendC::GlobalTensor<half> bGMOri;
    AscendC::GlobalTensor<float> cGMOri;
    CcuMappedAddrs mappedAddrs;
    uint32_t kLocal = 0;
    uint32_t mIterIdx = 0;
    uint32_t nIterIdx = 0;
    uint32_t actualSingleCoreM = 0;
    uint32_t actualSingleCoreN = 0;
    uint32_t mLoopCount = 0;
    uint32_t nLoopCount = 0;
    uint32_t kLoopCount = 0;
    uint32_t baseMCount = 0;
    uint32_t baseNCount = 0;
    uint32_t tailM = 0;
    uint32_t tailN = 0;
    uint32_t tailMAlign = 0;
    uint32_t tailNAlign = 0;
    uint8_t mte1DBFlag = 0;
};

// AIC 侧 matmul 内核入口（cube）
template <
    uint32_t M, uint32_t N, uint32_t baseM, uint32_t baseK, uint32_t baseN, uint32_t singleCoreM, uint32_t singleCoreN,
    uint32_t stepKa, uint32_t stepKb>
__global__ __cube__ void matmul_allreduce_matmul_kernel(
    __gm__ void* a, __gm__ void* b, __gm__ void* tempGm, CcuMappedAddrs mappedAddrs)
{
    AscendC::InitSocState();
    KernelMmatmulAllReduce<M, N, baseM, baseK, baseN, singleCoreM, singleCoreN, stepKa, stepKb> op;
    op.Init(a, b, tempGm, mappedAddrs);
    op.Process();
    AscendC::PipeBarrier<PIPE_ALL>();
}

} // namespace ops_mm_ar

#endif // MATMUL_ALLREDUCE_MATMUL_KERNEL_H
