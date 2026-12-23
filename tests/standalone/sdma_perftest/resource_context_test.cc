/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include <cassert>
#include <cstdio>
#include <type_traits>
#include "host_memory.h"

namespace {
CommMem memories[2] = {
    {COMM_MEM_TYPE_HOST, reinterpret_cast<void*>(0x100000), 4096},
    {COMM_MEM_TYPE_HOST, reinterpret_cast<void*>(0x200000), 8192}};
char goodTag[] = SDMA_PERFTEST_HOST_MEM_TAG;
char badTag[] = "unrelated";
char* tags[2] = {goodTag, goodTag};
HcclResult queryResult = HCCL_SUCCESS;
bool nullArrays = false;
} // namespace

extern "C" HcclResult HcclChannelGetRemoteMems(
    HcclComm, ChannelHandle channel, uint32_t* count, CommMem** mems, char*** names)
{
    assert(channel == 101 || channel == 102);
    const size_t index = channel - 101;
    *count = 1;
    *mems = nullArrays ? nullptr : &memories[index];
    *names = nullArrays ? nullptr : &tags[index];
    return queryResult;
}

int main()
{
    static_assert(std::is_trivially_copyable<ChannelInfo>::value, "BinaryStream writes POD channel records");
    AlgResourceCtx ctx;
    ChannelInfo empty;
    assert(ctx.cclMem.addr == nullptr && ctx.cclMem.size == 0);
    assert(empty.remoteHostMem.addr == nullptr && empty.remoteHostMem.size == 0);
    OpParam param{};
    param.maxExponent = 12;
    assert(sdma_perftest::PrepareHostPeerChannels(nullptr, param, ctx) == HCCL_E_PARA);
    // Rank 0 in a three-rank communicator: the two peers must retain distinct addresses after H2D serialization.
    ctx.channels.resize(2);
    for (uint32_t i = 0; i < 2; ++i) {
        ctx.channels[i].handle = 101 + i;
        ctx.channels[i].remoteRank = i + 1;
    }
    ctx.threads = {123, 456};
    ctx.notifyNumPerThread = {1};
    assert(sdma_perftest::PrepareHostPeerChannels(nullptr, param, ctx) == HCCL_SUCCESS);
    auto bytes = ctx.Serialize();
    AlgResourceCtx device;
    device.DeSerialize(bytes);
    assert(device.channels.size() == 2 && device.threads == ctx.threads);
    for (uint32_t i = 0; i < 2; ++i) {
        assert(device.channels[i].handle == 101 + i);
        assert(device.channels[i].remoteRank == i + 1);
        assert(device.channels[i].remoteHostMem.addr == memories[i].addr);
        assert(device.channels[i].remoteHostMem.size == memories[i].size);
    }
    tags[0] = badTag;
    assert(sdma_perftest::PrepareHostPeerChannels(nullptr, param, ctx) == HCCL_E_PARA);
    assert(ctx.channels[0].remoteHostMem.addr == nullptr);
    tags[0] = goodTag;
    memories[0].size = 4095;
    assert(sdma_perftest::PrepareHostPeerChannels(nullptr, param, ctx) == HCCL_E_PARA);
    memories[0].size = 4096;
    memories[0].addr = nullptr;
    assert(sdma_perftest::PrepareHostPeerChannels(nullptr, param, ctx) == HCCL_E_PARA);
    nullArrays = true;
    assert(sdma_perftest::PrepareHostPeerChannels(nullptr, param, ctx) == HCCL_E_PARA);
    queryResult = HCCL_E_INTERNAL;
    assert(sdma_perftest::PrepareHostPeerChannels(nullptr, param, ctx) == HCCL_E_INTERNAL);
    puts("resource context and remote-memory validation passed");
}
