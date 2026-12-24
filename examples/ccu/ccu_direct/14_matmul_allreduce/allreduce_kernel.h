/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_ALLREDUCE_KERNEL_H
#define CCU_ALLREDUCE_KERNEL_H

#include <map>
#include <memory>
#include <string>
#include <vector>

#include <hccl/hccl_res.h>
#include <ccu/ccu_api/ccu_types.h>
#include <ccu/ccu_api/ccu_primitives.h>

namespace ccu = ::asc::ccu;

// CCU AllReduce：逐 tile 等 AIC 就绪 -> GroupCopy(本端 tempGm->outGm) -> INIT_SYNC
// -> write_reduce(本端 tempGm->各对端 outGm)
namespace ops_mm_ar {

constexpr uint32_t CCU_MAX_RANK_SIZE = 16;
constexpr uint32_t FREE_SLOT_STRIDE = 128;

constexpr uint64_t ccu_ms_interleave = 8;
constexpr uint64_t ccu_ms_size = 4096;
constexpr uint32_t CCU_LOCAL_COPY_MS_PER_LOOP = 8;
constexpr uint32_t CCU_MS_LOCAL_COPY_LOOP_COUNT = 16;

struct CcuAllReduceKernelArg {
    ChannelHandle channels[CCU_MAX_RANK_SIZE]{};
    uint32_t channelCount{0};
    uint32_t rankSize{0};
    uint32_t rankId{0};
    uint64_t tempGmAddr{0}; // 本端 input（matmul 部分和，fp32）
    uint64_t tempGmToken{0};
    uint64_t outGmAddr{0}; // 本端 output（allreduce 结果，fp32）
    uint64_t outGmToken{0};
    ccu_event_handle eventHandle{0}; // [0..PP_NUM*eventGroupNum-1]=正向就绪（按 buffer+分组复用）
    uint32_t eventNum{0};
    uint32_t tileCount{0};
    uint32_t blockBytes{0};
    uint32_t eventGroupMask[2]{0, 0}; // 每组 event 内核心完成掩码（满组 0xFFFF，最后一组按实际核数）
    uint32_t eventGroupNum{1};        // 正向就绪事件分组数（NITER 超过 16 时 >1）
    uint64_t freeGmAddr{0};           // 反向同步计数 GM 地址（ping/pong 各 128B 槽）
};

struct loop_group_config {
    uint32_t ms_interleave;
    uint32_t loop_count;
    uint64_t mem_slice;
};

struct LoopGroupResource {
    uint32_t eventCount{0};
    uint32_t bufCount{0};
    ccu::array<ccu::event> completed_event{0};
    ccu::array<ccu::ccu_buffer> ccuBuf{0};
};

struct GroupOpSizeVars {
    ccu::variable addr_offset;
    ccu::variable loop_param_;
    ccu::variable parallel_param;
    ccu::variable residual;
};

struct CcuLoopEntity {
    std::unique_ptr<ccu::func> body[2];
    std::unique_ptr<ccu::loop> loops[2];
    ccu::variable loop_param_[2];
};

struct AllReduceContext {
    const CcuAllReduceKernelArg* arg;

    ccu::variable input;               // 本端 tempGm 基址
    std::vector<ccu::variable> output; // 各 rank outGm 基址
    ccu::variable inputToken;
    std::vector<ccu::variable> outputToken;
    ccu::variable blockLen; // 单 tile 字节数（write_reduce 长度）
    ccu::event event;

    GroupOpSizeVars goSize; // 单 tile 的本地拷贝切分参数
    loop_group_config moConfig;
    LoopGroupResource moRes;
    // 本地拷贝参数（供 loop 体捕获）
    ccu::local_addr loopSrc[2];
    ccu::local_addr loopDst[2];
    ccu::variable loopLen[2];
    bool resourceAllocated = false;
    std::map<std::string, CcuLoopEntity> loopMap;

    void CreateLoopEntity(const std::string& loopStr) { loopMap.emplace(loopStr, CcuLoopEntity()); }

    bool IsLoopEntityRegistered(const std::string& loopStr) const { return loopMap.count(loopStr) != 0; }
};

static constexpr uint64_t SetBitsKernel(uint16_t end) { return ((uint64_t(1) << (end + 1)) - uint64_t(1)); }

static uint64_t GetLoopParam(uint64_t loopCtxId, uint64_t gsaOffset, uint64_t loopIterNum)
{
    constexpr uint16_t ctxIdBitNum = 8, ctxIdShiftBit = 45;
    constexpr uint16_t gsaBitNum = 32, gsaShiftBit = 13;
    constexpr uint16_t loopNumBitNum = 13, loopNumShiftBit = 0;
    return ((loopCtxId & SetBitsKernel(ctxIdBitNum)) << ctxIdShiftBit) |
           ((gsaOffset & SetBitsKernel(gsaBitNum)) << gsaShiftBit) |
           ((loopIterNum & SetBitsKernel(loopNumBitNum)) << loopNumShiftBit);
}

static uint64_t GetParallelParam(uint64_t repeatNum, uint64_t repeatLoopIndex, uint64_t totalLoopNum)
{
    constexpr uint16_t repeatBitNum = 7, repeatNumShiftBit = 55;
    constexpr uint16_t repeatLoopBitNum = 7, repeatLoopShiftBit = 48;
    constexpr uint16_t totalLoopBitNum = 7, totalLoopShiftBit = 41;
    return ((repeatNum & SetBitsKernel(repeatBitNum)) << repeatNumShiftBit) |
           ((repeatLoopIndex & SetBitsKernel(repeatLoopBitNum)) << repeatLoopShiftBit) |
           ((totalLoopNum & SetBitsKernel(totalLoopBitNum)) << totalLoopShiftBit);
}

static uint64_t GetOffsetParam(uint64_t gsaOffset, uint64_t msOffset, uint64_t ckeOffset)
{
    constexpr uint16_t gsaBitNum = 32, gsaShiftBit = 21;
    constexpr uint16_t msBitNum = 11, msShiftBit = 10;
    constexpr uint16_t ckeBitNum = 10, ckeShiftBit = 0;
    return ((gsaOffset & SetBitsKernel(gsaBitNum)) << gsaShiftBit) |
           ((msOffset & SetBitsKernel(msBitNum)) << msShiftBit) |
           ((ckeOffset & SetBitsKernel(ckeBitNum)) << ckeShiftBit);
}

static uint64_t GetMaxLoopIterNum()
{
    constexpr uint16_t loopNumBitNum = 12;
    return SetBitsKernel(loopNumBitNum);
}

// 将总字节数拆为 LoopGroup 参数，返回 {偏移, 循环轮数, 尾部并行参数, 尾部字节数}
static std::vector<uint64_t> CalGoSize(uint64_t size, const loop_group_config& config)
{
    const uint64_t loopSize = config.loop_count * config.mem_slice;
    const uint64_t maxSize = loopSize * (GetMaxLoopIterNum() + 1);

    uint64_t m = size / loopSize;
    uint64_t n = (size - m * loopSize) / config.mem_slice;
    uint64_t p = size - m * loopSize - n * config.mem_slice;

    if (size == maxSize) {
        m = GetMaxLoopIterNum();
        n = config.loop_count - 1;
        p = config.mem_slice;
    }

    const uint64_t offset = config.mem_slice * config.loop_count * m;
    const uint64_t loopIterNum = m;
    uint64_t loopExtendNum = 0;
    uint64_t tailSize = 0;
    constexpr uint64_t LoopNumTwo = 2;

    if (n == 0 && p == 0) {
        loopExtendNum = 0;
        tailSize = 0;
    } else if (n != 0 && p == 0) {
        loopExtendNum = GetParallelParam(n - 1, 0, 1);
        tailSize = config.mem_slice;
    } else if (n == 0 && p != 0) {
        loopExtendNum = GetParallelParam(0, 0, 1);
        tailSize = p;
    } else {
        loopExtendNum = GetParallelParam(n - 1, 1, LoopNumTwo);
        tailSize = p;
    }

    return {offset, loopIterNum, loopExtendNum, tailSize};
}

constexpr int OUTPUT_XN_ID = 1;
constexpr int TOKEN_XN_ID = 2;
constexpr int CKE_IDX_0 = 0;
constexpr int INIT_SYNC_ID = 3;
constexpr int POST_SYNC_ID = 4;

// 初始化本地拷贝资源并注册 "localcopy" Loop 体
static void InitGroupCopyResources(AllReduceContext& ctx)
{
    if (!ctx.resourceAllocated) {
        ctx.moConfig.ms_interleave = ccu_ms_interleave;
        ctx.moConfig.loop_count = CCU_MS_LOCAL_COPY_LOOP_COUNT;
        ctx.moConfig.mem_slice = CCU_LOCAL_COPY_MS_PER_LOOP * ccu_ms_size;
        ctx.moRes.eventCount = ctx.moConfig.loop_count;
        ctx.moRes.completed_event = ccu::array<ccu::event>(ctx.moRes.eventCount);
        ctx.moRes.bufCount = ctx.moConfig.loop_count * ctx.moConfig.ms_interleave;
        ctx.moRes.ccuBuf = ccu::array<ccu::ccu_buffer>(ctx.moRes.bufCount);
        ctx.resourceAllocated = true;
    }

    const std::string loopType = "localcopy";
    if (!ctx.IsLoopEntityRegistered(loopType)) {
        ctx.CreateLoopEntity(loopType);
        auto& entity = ctx.loopMap[loopType];
        for (uint32_t index = 0; index < 2; index++) {
            const uint32_t bufBase = index * ctx.moConfig.ms_interleave;
            ccu::event loopEvt = ctx.moRes.completed_event[index];
            entity.body[index].reset(new ccu::func([&ctx, index, bufBase, loopEvt]() {
                ccu::local_copy(ctx.moRes.ccuBuf[bufBase], ctx.loopSrc[index], ctx.loopLen[index], loopEvt, 1);
                ccu::event_wait(loopEvt, 1);
                ccu::local_copy(ctx.loopDst[index], ctx.moRes.ccuBuf[bufBase], ctx.loopLen[index], loopEvt, 1);
                ccu::event_wait(loopEvt, 1);
            }));
            entity.loops[index].reset(new ccu::loop(entity.loop_param_[index], *entity.body[index]));
        }
    }
}

// 执行本地拷贝（GM -> MS -> GM，经 loop_group 多路克隆）
static ccu_result GroupCopy(AllReduceContext& ctx, ccu::local_addr dst_, ccu::local_addr src_, GroupOpSizeVars goSize)
{
    InitGroupCopyResources(ctx);
    auto& loops = ctx.loopMap["localcopy"];

    CCU_IF(goSize.addr_offset != 0)
    {
        ccu::variable loop_param_;
        loop_param_ = GetLoopParam(0, ctx.moConfig.mem_slice * ctx.moConfig.loop_count, 0);
        loop_param_ += goSize.loop_param_;
        ccu::variable sliceSize;
        sliceSize = ctx.moConfig.mem_slice;
        ctx.loopSrc[0].addr = src_.addr;
        ctx.loopSrc[0].token = src_.token;
        ctx.loopDst[0].addr = dst_.addr;
        ctx.loopDst[0].token = dst_.token;
        ctx.loopLen[0] = sliceSize;
        loops.loop_param_[0] = loop_param_;
        ccu::variable paraCfg;
        paraCfg = GetParallelParam(ctx.moConfig.loop_count - 1, 0, 1);
        ccu::variable offsetCfg;
        offsetCfg = GetOffsetParam(ctx.moConfig.mem_slice, ctx.moConfig.ms_interleave, 1);
        std::vector<ccu::loop> grpLoops{*loops.loops[0]};
        ccu::loop_group group(paraCfg, offsetCfg, 1, grpLoops);
    }

    CCU_IF(goSize.parallel_param != 0)
    {
        src_.addr += goSize.addr_offset;
        dst_.addr += goSize.addr_offset;
        ctx.loopSrc[0].addr = src_.addr;
        ctx.loopSrc[0].token = src_.token;
        ctx.loopDst[0].addr = dst_.addr;
        ctx.loopDst[0].token = dst_.token;
        ctx.loopLen[0] = goSize.residual;
        src_.addr += goSize.residual;
        dst_.addr += goSize.residual;
        ccu::variable sliceSize;
        sliceSize = ctx.moConfig.mem_slice;
        ctx.loopSrc[1].addr = src_.addr;
        ctx.loopSrc[1].token = src_.token;
        ctx.loopDst[1].addr = dst_.addr;
        ctx.loopDst[1].token = dst_.token;
        ctx.loopLen[1] = sliceSize;
        ccu::variable loopCfg0;
        loopCfg0 = GetLoopParam(0, 0, 1);
        ccu::variable loopCfg1;
        loopCfg1 = GetLoopParam(0, 0, 1);
        ccu::variable offsetCfg;
        offsetCfg = GetOffsetParam(ctx.moConfig.mem_slice, ctx.moConfig.ms_interleave, 1);
        loops.loop_param_[0] = loopCfg0;
        loops.loop_param_[1] = loopCfg1;
        std::vector<ccu::loop> grpLoops{*loops.loops[0], *loops.loops[1]};
        ccu::loop_group group(goSize.parallel_param, offsetCfg, 2, grpLoops);
    }
    return ccu_result::CCU_SUCCESS;
}

// CCU AllReduce 内核
__ccu_host__ void CcuAllReduceKernel(ccu_kernel_arg arg)
{
    auto* ka = static_cast<CcuAllReduceKernelArg*>(arg);
    if (ka == nullptr || ka->channelCount == 0 || ka->rankSize < 2U || ka->rankSize > CCU_MAX_RANK_SIZE ||
        ka->tileCount == 0U) {
        return;
    }

    AllReduceContext ctx;
    ctx.arg = ka;

    // 各对端 outGm 地址/token
    ctx.output.resize(ka->rankSize);
    ctx.outputToken.resize(ka->rankSize);
    uint32_t channelIdx = 0;
    for (uint32_t peerId = 0; peerId < ka->rankSize; peerId++) {
        if (peerId != ka->rankId) {
            ctx.output[peerId] = ccu::get_res_by_channel<ccu::variable>(ka->channels[channelIdx], OUTPUT_XN_ID);
            ctx.outputToken[peerId] = ccu::get_res_by_channel<ccu::variable>(ka->channels[channelIdx], TOKEN_XN_ID);
            channelIdx++;
        }
    }

    ctx.input = ka->tempGmAddr;
    ctx.inputToken = ka->tempGmToken;
    ctx.output[ka->rankId] = ka->outGmAddr;
    ctx.outputToken[ka->rankId] = ka->outGmToken;
    ctx.blockLen = ka->blockBytes;

    // 单 tile 本地拷贝切分参数
    ctx.moConfig.ms_interleave = ccu_ms_interleave;
    ctx.moConfig.loop_count = CCU_MS_LOCAL_COPY_LOOP_COUNT;
    ctx.moConfig.mem_slice = ccu_ms_size * CCU_LOCAL_COPY_MS_PER_LOOP;
    const auto goSize = CalGoSize(ka->blockBytes, ctx.moConfig);
    ctx.goSize.addr_offset = goSize[0];
    ctx.goSize.loop_param_ = goSize[1];
    ctx.goSize.parallel_param = goSize[2];
    ctx.goSize.residual = goSize[3];

    ccu::array<ccu::event> evts(ka->eventHandle, ka->eventNum);

    // 前同步：交换各 rank outGm 地址/token
    for (uint32_t i = 0; i < ka->channelCount; i++) {
        ccu::write_variable_with_notify(
            ka->channels[i], ctx.output[ka->rankId], OUTPUT_XN_ID, CKE_IDX_0, 1U << OUTPUT_XN_ID);
        ccu::write_variable_with_notify(
            ka->channels[i], ctx.outputToken[ka->rankId], TOKEN_XN_ID, CKE_IDX_0, 1U << TOKEN_XN_ID);
    }
    const uint32_t allBits = (1U << OUTPUT_XN_ID) | (1U << TOKEN_XN_ID);
    for (uint32_t i = 0; i < ka->channelCount; i++) {
        ccu::notify_wait(ka->channels[i], CKE_IDX_0, allBits);
    }

    const uint16_t selfMask = static_cast<uint16_t>(1U << ka->rankId);

    // 循环复用的对象外提（CCU 对象默认构造会申请资源）
    ccu::variable offSrc;
    ccu::variable offDst;
    ccu::variable freeVal;
    ccu::local_addr localSrc;
    localSrc.token = ctx.inputToken;
    ccu::local_addr localDst;
    localDst.token = ctx.outputToken[ka->rankId];
    std::vector<ccu::remote_addr> peerOut(ka->rankSize);
    for (uint32_t p = 0; p < ka->rankSize; ++p) {
        peerOut[p].token = ctx.outputToken[p];
    }

    // 逐 tile 处理
    for (uint32_t t = 0; t < ka->tileCount; ++t) {
        const uint32_t bufIdx = t & 1U;
        for (uint32_t g = 0; g < ka->eventGroupNum; ++g) {
            ccu::event_wait(evts[bufIdx * ka->eventGroupNum + g], static_cast<uint16_t>(ka->eventGroupMask[g]));
        }

        offSrc = static_cast<uint64_t>((t & 1U) * ka->blockBytes);
        offDst = static_cast<uint64_t>(t) * ka->blockBytes;
        localSrc.addr = ctx.input;
        localSrc.addr += offSrc;
        localDst.addr = ctx.output[ka->rankId];
        localDst.addr += offDst;

        // 本端 tempGm[tile] -> outGm[tile]
        GroupCopy(ctx, localDst, localSrc, ctx.goSize);
        ccu::event_record(ctx.event, selfMask);
        ccu::event_wait(ctx.event, selfMask);

        // 各 rank outGm[tile] 已初始化
        for (uint32_t i = 0; i < ka->channelCount; i++) {
            ccu::notify_record(ka->channels[i], CKE_IDX_0, 1U << INIT_SYNC_ID);
        }
        for (uint32_t i = 0; i < ka->channelCount; i++) {
            ccu::notify_wait(ka->channels[i], CKE_IDX_0, 1U << INIT_SYNC_ID);
        }

        // 本端 tempGm[tile] 归约到各对端 outGm[tile]
        uint32_t ch = 0;
        uint16_t remoteMask = 0;
        for (uint32_t peerId = 0; peerId < ka->rankSize; peerId++) {
            const uint16_t mask = static_cast<uint16_t>(1U << peerId);
            if (peerId != ka->rankId) {
                peerOut[peerId].addr = ctx.output[peerId];
                peerOut[peerId].addr += offDst;
                ccu::write_reduce(
                    ka->channels[ch], peerOut[peerId], localSrc, ctx.blockLen, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM,
                    ctx.event, mask);
                remoteMask |= mask;
                ch++;
            }
        }
        ccu::event_wait(ctx.event, remoteMask);

        // 释放当前 buffer：freeCount[t & 1] = t / 2 + 1
        freeVal = static_cast<uint64_t>((t / 2U) + 1U);
        ccu::store(ka->freeGmAddr + static_cast<uint64_t>((t & 1U) * FREE_SLOT_STRIDE), freeVal);
    }

    // 后同步：告知所有对端本 rank 完成，并等所有对端完成
    for (uint32_t i = 0; i < ka->channelCount; i++) {
        ccu::notify_record(ka->channels[i], CKE_IDX_0, 1U << POST_SYNC_ID);
    }
    for (uint32_t i = 0; i < ka->channelCount; i++) {
        ccu::notify_wait(ka->channels[i], CKE_IDX_0, 1U << POST_SYNC_ID);
    }
}

} // namespace ops_mm_ar

#endif // CCU_ALLREDUCE_KERNEL_H
