/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_PERFTEST_HOST_RESOURCES_H
#define ASCCOMM_PERFTEST_HOST_RESOURCES_H

#include <cstring>
#include <string>
#include <acl/acl_rt.h>
#include <hccl/hccl_rank_graph.h>
#include <hccl/hccl_res_expt.h>
#include <hcomm/hcomm_res.h>
#include "common.h"
#include "log.h"

namespace asccomm_perftest {
static HcclResult FillChannelDesc(
    HcclComm comm, uint32_t srcRank, uint32_t dstRank, HcclChannelDesc& desc, HcclMemHandle* memHandles = nullptr,
    uint32_t memHandleNum = 0)
{
    uint32_t netLayer = 0;
    uint32_t listSize = 0;
    CommLink* linkList = nullptr;
    CHK_RET(HcclRankGraphGetLinks(comm, netLayer, srcRank, dstRank, &linkList, &listSize));

    CHK_RET(HcclChannelDescInit(&desc, 1));
    CommProtocol protocol = CommProtocol::COMM_PROTOCOL_UBC_CTP;
    bool protocolExists = false;
    for (uint32_t idx = 0; idx < listSize; idx++) {
        CommLink link = linkList[idx];
        if (link.linkAttr.linkProtocol == protocol) {
            desc.remoteRank = dstRank;
            desc.notifyNum = CHANNEL_NOTIFY_NUM;
            desc.channelProtocol = link.linkAttr.linkProtocol;
            desc.localEndpoint.protocol = link.srcEndpointDesc.protocol;
            desc.localEndpoint.commAddr = link.srcEndpointDesc.commAddr;
            desc.localEndpoint.loc = link.srcEndpointDesc.loc;
            desc.remoteEndpoint.protocol = link.dstEndpointDesc.protocol;
            desc.remoteEndpoint.commAddr = link.dstEndpointDesc.commAddr;
            desc.remoteEndpoint.loc = link.dstEndpointDesc.loc;
            desc.memHandles = memHandles;
            desc.memHandleNum = memHandleNum;
            protocolExists = true;
            break;
        }
    }
    if (!protocolExists) {
        HCCL_ERROR("[FillChannelDesc] Protocol %d not found between rank %u and rank %u", protocol, srcRank, dstRank);
        return HCCL_E_NOT_FOUND;
    }
    return HCCL_SUCCESS;
}

static HcclResult HcclMemcpyCtxHostToDevice(
    HcclComm comm, const OpParam& param, AlgResourceCtx& resCtxHost, void** resCtxSequence, uint64_t* ctxSize)
{
    // 序列化
    std::vector<char> seq = resCtxHost.Serialize();
    uint64_t size = seq.size();

    void* ctx = nullptr;

    // 创建Context, aicpu和host dpu申请device内存
    CHK_RET(HcclEngineCtxCreate(comm, param.tag, COMM_ENGINE_AICPU_TS, size, &ctx));
    // 从Host内存拷贝到Device Context内存上
    CHK_RET(HcclEngineCtxCopy(comm, COMM_ENGINE_AICPU_TS, param.tag, seq.data(), size, 0));
    // 将内存强转为AlgResourceCtx结构体
    *resCtxSequence = ctx;
    *ctxSize = size;
    HCCL_INFO("Memcpy hostCtx to device success.");
    return HCCL_SUCCESS;
}

static HcclResult HcclGetThreadAICPU(
    HcclComm comm, const OpParam& param, std::vector<ThreadHandle>& threadHandles, ThreadHandle* originalMainThread)
{
    CHK_PTR_NULL(originalMainThread);
    // Mesh算法所需资源(与HcclAllocAlgResourceAICPU的线程规划一致)
    uint32_t threadNum = param.rankSize > 1 ? param.rankSize - 1 : 1;
    uint32_t slaveThreadNum = threadNum - 1;
    uint32_t notifyNumOnMainThread = slaveThreadNum;
    uint32_t maxNotifyNum = notifyNumOnMainThread;
    threadHandles.resize(threadNum);
    // maxNotifyNum需要再增加一个用于host-device同步
    CHK_RET(HcclThreadAcquire(comm, COMM_ENGINE_AICPU_TS, threadNum, maxNotifyNum + 1, threadHandles.data()));
    // AICPU acquire returns the ThreadEntity address handle directly.
    *originalMainThread = threadHandles[0];
    return HCCL_SUCCESS;
}

static HcclResult HcclGetChannelAICPU(HcclComm comm, const OpParam& param, AlgResourceCtx& resCtxHost,
    std::vector<ChannelHandle>& channelHandles, HcclMemHandle* memHandles = nullptr, uint32_t memHandleNum = 0,
    const char* remoteHostMemTag = nullptr)
{
    if constexpr (!NEEDS_PEER_CHANNELS) {
        return HCCL_SUCCESS;
    }
    uint32_t channelNum = param.rankSize - 1;
    std::vector<HcclChannelDesc> descs(channelNum);
    std::vector<uint32_t> remoteRanks(channelNum);

    uint32_t idx = 0;
    for (uint32_t remoteRank = 0; remoteRank < param.rankSize; remoteRank++) {
        if (remoteRank == param.myRank) {
            continue;
        }
        CHK_RET(FillChannelDesc(comm, param.myRank, remoteRank, descs[idx], memHandles, memHandleNum));
        remoteRanks[idx] = remoteRank;
        idx++;
    }

    channelHandles.resize(channelNum);
    CHK_RET(HcclChannelAcquire(comm, COMM_ENGINE_AICPU_TS, descs.data(), channelNum, channelHandles.data()));

    for (uint32_t i = 0; i < channelNum; i++) {
        ChannelInfo channel;
        channel.remoteRank = remoteRanks[i];
        channel.notifyNum = CHANNEL_NOTIFY_NUM;
        void* cclBuf;
        uint64_t cclBufSize;
        CHK_RET(HcclChannelGetHcclBuffer(comm, channelHandles[i], &cclBuf, &cclBufSize));
        channel.remoteCclMem = CommBuffer{cclBuf, cclBufSize};
        if (remoteHostMemTag != nullptr) {
            // 按tag查找对端通过HcclCommMemReg注册的host内存。
            uint32_t remoteMemNum = 0;
            CommMem* remoteMems = nullptr;
            char** remoteMemTags = nullptr;
            if (HcclChannelGetRemoteMems(comm, channelHandles[i], &remoteMemNum, &remoteMems, &remoteMemTags) ==
                HCCL_SUCCESS) {
                for (uint32_t memIdx = 0; memIdx < remoteMemNum; ++memIdx) {
                    if (remoteMemTags != nullptr && remoteMemTags[memIdx] != nullptr &&
                        std::strcmp(remoteMemTags[memIdx], remoteHostMemTag) == 0) {
                        resCtxHost.remoteHostMem =
                            CommBuffer{remoteMems[memIdx].addr, remoteMems[memIdx].size};
                        break;
                    }
                }
            }
        }
        resCtxHost.channels.push_back(channel);
    }
    for (size_t i = 0; i < channelHandles.size(); ++i) {
        resCtxHost.channels[i].handle = channelHandles[i];
    }
    return HCCL_SUCCESS;
}

// 注册通信域内存。host模式下，调用方已通过aclrtHostRegister拿到device VA，
// 这里以device VA注册到通信域，使kernel可以像访问device内存一样访问host内存。
static HcclResult RegisterHostMemory(
    HcclComm comm, const char* memTag, CommBuffer& cclMem, HcclMemHandle& memHandle)
{
    CommMem mem{};
    mem.type = COMM_MEM_TYPE_HOST;
    mem.addr = cclMem.addr;
    mem.size = cclMem.size;
    CHK_RET(HcclCommMemReg(comm, memTag, &mem, &memHandle));
    return HCCL_SUCCESS;
}

static HcclResult HcclAllocAlgResourceAICPU(
    HcclComm comm, const OpParam& param, AlgResourceCtx& resCtxHost, const CommBuffer* hostCclMem = nullptr,
    HcclMemHandle hostMemHandle = nullptr, const char* remoteHostMemTag = nullptr, bool skipPeerChannels = false)
{
    CommBuffer cclMem{};
    if (hostCclMem == nullptr) {
        // 从通信域获取CCL buffer
        void* cclBufferAddr;
        uint64_t cclBufferSize;
        CHK_RET(HcclGetHcclBuffer(comm, &cclBufferAddr, &cclBufferSize));
        cclMem = CommBuffer{cclBufferAddr, cclBufferSize};
    } else {
        cclMem = *hostCclMem;
    }
    resCtxHost.cclMem = cclMem;
    uint32_t threadNum = param.rankSize > 1 ? param.rankSize - 1 : 1;
    resCtxHost.slaveThreadNum = threadNum - 1;
    resCtxHost.notifyNumOnMainThread = resCtxHost.slaveThreadNum;
    resCtxHost.notifyNumPerThread = std::vector<uint32_t>(resCtxHost.slaveThreadNum, 1);

    // 申请thread/channel句柄
    std::vector<ThreadHandle> threadHandles;
    std::vector<ChannelHandle> channelHandles;
    ThreadHandle originalMainThread = 0;
    CHK_RET(HcclGetThreadAICPU(comm, param, threadHandles, &originalMainThread));
    if (!skipPeerChannels) {
        HcclMemHandle* memHandles = hostMemHandle != nullptr ? &hostMemHandle : nullptr;
        CHK_RET(HcclGetChannelAICPU(
            comm, param, resCtxHost, channelHandles, memHandles, memHandles != nullptr ? 1U : 0U, remoteHostMemTag));
    }

    // helper返回的线程/通道句柄已经是POD地址句柄；仅保留原始主线程句柄供控制面导出。
    resCtxHost.threads = threadHandles;
    resCtxHost.mainThreadHandle = originalMainThread;
    return HCCL_SUCCESS;
}

// aicpu主线程handle及其notify数量，缓存于COMM_ENGINE_CPU_TS(通信域host内存)context，供复用
struct AicpuMainThreadCache {
    ThreadHandle thread;
    uint32_t notifyNum;
};

static HcclResult InitAicpuResource(
    HcclComm comm, OpParam& param, const CommBuffer* hostCclMem = nullptr, HcclMemHandle hostMemHandle = nullptr,
    const char* remoteHostMemTag = nullptr, bool skipPeerChannels = false)
{
    CommEngine engine = CommEngine::COMM_ENGINE_AICPU_TS;

    void* ctx = nullptr;
    uint64_t size = 0;
    if (HcclEngineCtxGet(comm, param.tag, engine, &ctx, &size) == HCCL_SUCCESS) {
        // device资源已经存在，复用
        HCCL_INFO("[%s] Engine context already exists", param.tag);
        param.resCtxDevice = ctx;
        param.ctxSize = size;
        // aicpu主thread为comm级资源(非stream绑定)可复用；从通信域host内存context取回其句柄，重新导出到cpu引擎
        void* hostCtx = nullptr;
        uint64_t hostCtxSize = sizeof(AicpuMainThreadCache);
        CHK_RET(HcclEngineCtxGet(comm, param.tag, COMM_ENGINE_CPU_TS, &hostCtx, &hostCtxSize));
        auto* mainThreadCache = static_cast<AicpuMainThreadCache*>(hostCtx);
        CHK_RET(HcclThreadExportToCommEngine(
            comm, 1, &mainThreadCache->thread, COMM_ENGINE_CPU_TS, &param.aicpuThreadOnCpu));
        param.aicpuRecordCpuIdx = mainThreadCache->notifyNum;
    } else {
        // 不存在，新创建Context
        HCCL_INFO("[%s] Creating engine context", param.tag);
        AlgResourceCtx resCtxHost;

        // 申请资源Thread和Channel (comm级资源，可随context复用)
        CHK_RET(HcclAllocAlgResourceAICPU(
            comm, param, resCtxHost, hostCclMem, hostMemHandle, remoteHostMemTag, skipPeerChannels));

        // 使用threads[0]作为主AICPU thread，同时负责算法执行和host/device同步
        // 将aicpu主thread导出到cpu引擎，供host侧通知device使用
        CHK_RET(HcclThreadExportToCommEngine(
            comm, 1, &resCtxHost.mainThreadHandle, COMM_ENGINE_CPU_TS, &param.aicpuThreadOnCpu));
        param.aicpuRecordCpuIdx = resCtxHost.notifyNumOnMainThread;

        // 序列化并拷贝到device context
        CHK_RET(HcclMemcpyCtxHostToDevice(comm, param, resCtxHost, &param.resCtxDevice, &param.ctxSize));
        // 将aicpu主线程句柄缓存到通信域host内存context(COMM_ENGINE_CPU_TS)，供后续复用
        void* hostCtx = nullptr;
        uint64_t hostCtxSize = sizeof(AicpuMainThreadCache);
        CHK_RET(HcclEngineCtxCreate(comm, param.tag, COMM_ENGINE_CPU_TS, hostCtxSize, &hostCtx));
        auto* mainThreadCache = static_cast<AicpuMainThreadCache*>(hostCtx);
        mainThreadCache->thread = resCtxHost.mainThreadHandle;
        mainThreadCache->notifyNum = resCtxHost.notifyNumOnMainThread;
    }
    return HCCL_SUCCESS;
}
} // namespace asccomm_perftest

#endif // ASCCOMM_PERFTEST_HOST_RESOURCES_H
