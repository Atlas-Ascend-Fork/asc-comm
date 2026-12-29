/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef OPS_SDMA_PERFTEST_COMMON_H
#define OPS_SDMA_PERFTEST_COMMON_H

#include <vector>

#include <hccl/hccl_types.h>
#include <hccl/hccl_res.h>
#include <asccomm/asccomm_primitives.h>
#include "common_resource.h"

// sdma_perftest只在host peer读模式下申请通道；device和host local模式由skipPeerChannels跳过，
// 不会因链路缺少UBC_CTP而失败。该常量保留给共享的HcclGetChannelAICPU模板实例化使用。
constexpr bool NEEDS_PEER_CHANNELS = true;
constexpr uint32_t CHANNEL_NOTIFY_NUM = 3;
constexpr uint32_t CUSTOM_TIMEOUT = 1836;

typedef struct {
    void* addr = nullptr;
    uint64_t size = 0;
} CommBuffer;

struct ChannelInfo {
    uint32_t remoteRank = INVALID_VALUE_RANKID;
    uint32_t notifyNum = 0;
    // 算子层统一保存POD地址形式的ChannelHandle；数据面直接转换使用。
    ChannelHandle handle = 0;
    CommBuffer remoteCclMem;
    // Serialized together with this channel: never use another peer's address.
    CommBuffer remoteHostMem;
};

struct AlgResourceCtx {
    CommBuffer cclMem;
    uint32_t notifyNumOnMainThread = 0;
    uint32_t slaveThreadNum = 0;
    std::vector<uint32_t> notifyNumPerThread;
    // 资源句柄在算子层统一表示为POD entity地址。
    ThreadHandle mainThreadHandle = 0;
    std::vector<ThreadHandle> threads;
    std::vector<ChannelInfo> channels;

    std::vector<char> Serialize()
    {
        BinaryStream binaryStream;

        binaryStream << cclMem;
        binaryStream << notifyNumOnMainThread;
        binaryStream << slaveThreadNum;
        binaryStream << notifyNumPerThread;
        binaryStream << threads;
        binaryStream << channels;
        std::vector<char> result;
        binaryStream.Dump(result);
        return result;
    }

    void DeSerialize(std::vector<char>& data)
    {
        BinaryStream binaryStream(data);

        binaryStream >> cclMem;
        binaryStream >> notifyNumOnMainThread;
        binaryStream >> slaveThreadNum;
        binaryStream >> notifyNumPerThread;
        binaryStream >> threads;
        binaryStream >> channels;
    }
};

struct OpParam {
    char tag[TAG_LENGTH];
    char commName[COMM_INDENTIFIER_MAX_LENGTH];
    void* inputPtr = nullptr;
    void* outputPtr = nullptr;
    uint64_t count = 0;
    DeviceType devType;
    uint32_t myRank = INVALID_VALUE_RANKID;
    uint32_t rankSize = 0;
    HcclDataType dataType = HCCL_DATA_TYPE_RESERVED;
    HcclCMDType opType = HcclCMDType::HCCL_CMD_INVALID;
    ThreadHandle cpuThread;
    ThreadHandle aicpuThreadOnCpu;
    // AICPU导出句柄，直接指向ThreadEntity设备内存。
    ThreadHandle cpuThreadOnAicpu = 0;
    uint32_t aicpuRecordCpuIdx = 0;
    void* resCtxDevice = nullptr;
    uint64_t ctxSize = 0;
    uint32_t testType = 2;
    // host模式下映射缓冲区的可读字节数，用于拒绝越界读取；device模式忽略。
    uint64_t hostReadableSize = 0;
    // 取值同asccomm_custom_sdma_perftest.h中的SDMA_PERFTEST_MEM_DEVICE/SDMA_PERFTEST_MEM_HOST。
    uint32_t memoryType = 0;
    // 取值同asccomm_custom_sdma_perftest.h中的SDMA_PERFTEST_TARGET_LOCAL/SDMA_PERFTEST_TARGET_PEER。
    uint32_t target = 1;
    // host peer模式实际读取的对端rank，默认沿ring取下一个rank；device侧按remoteRank匹配通道。
    uint32_t peerRank = INVALID_VALUE_RANKID;
    uint32_t minExponent = 3;
    uint32_t maxExponent = 17;
    uint32_t warmup = 100;
    uint32_t loopCount = 1000;
    uint32_t drain = 0;
    uint64_t resultCount = 0;
};

struct PerfResult {
    uint32_t result;
    uint32_t api;
    uint32_t exponent;
    uint32_t elapsedNsHigh;
    uint32_t elapsedNsLow;
};

#endif // OPS_SDMA_PERFTEST_COMMON_H
