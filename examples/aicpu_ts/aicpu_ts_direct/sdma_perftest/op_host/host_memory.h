/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef SDMA_PERFTEST_HOST_MEMORY_H
#define SDMA_PERFTEST_HOST_MEMORY_H
#include <cstring>
#include "asccomm_custom_sdma_perftest.h"
#include "common.h"

namespace sdma_perftest {
inline HcclResult PrepareHostPeerChannels(HcclComm comm, const OpParam& param, AlgResourceCtx& ctx)
{
    if (ctx.channels.empty()) {
        return HCCL_E_PARA;
    }
    for (auto& channel : ctx.channels) {
        uint32_t num = 0;
        CommMem* mems = nullptr;
        char** tags = nullptr;
        CHK_RET(HcclChannelGetRemoteMems(comm, channel.handle, &num, &mems, &tags));
        channel.remoteHostMem = {};
        for (uint32_t i = 0; mems != nullptr && tags != nullptr && i < num; ++i) {
            if (tags[i] != nullptr && std::strcmp(tags[i], SDMA_PERFTEST_HOST_MEM_TAG) == 0) {
                channel.remoteHostMem = {mems[i].addr, mems[i].size};
                break;
            }
        }
        if (channel.remoteHostMem.addr == nullptr || channel.remoteHostMem.size < (1ULL << param.maxExponent)) {
            HCCL_ERROR("[SDMA_PERFTEST] rank %u has no sufficiently large registered host buffer", channel.remoteRank);
            return HCCL_E_PARA;
        }
    }
    return HCCL_SUCCESS;
}
} // namespace sdma_perftest

#endif // SDMA_PERFTEST_HOST_MEMORY_H
