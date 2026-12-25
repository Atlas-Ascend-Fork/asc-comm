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
 * \file ubmem_perf_kernel.cpp
 * \brief Device side of the UB_MEM DataCopy performance example.
 */

#include "acl/acl.h"
#include "kernel_operator.h"

#include <c_api/sync/sync.h>
#include <c_api/vector_datamove/vector_datamove.h>

#include "ubmem_perf_def.h"

namespace ubmem_perf_example {

constexpr uint32_t TILE_BYTES = 32U * 1024U;
constexpr uint32_t TILE_COUNT = 2U;

class kernel_ubmem_perf {
public:
    __aicore__ inline void init(GM_ADDR context, __ubuf__ uint8_t* workspace)
    {
        ctx = reinterpret_cast<__gm__ kernel_context*>(context);
        cycles = reinterpret_cast<__gm__ uint64_t*>(reinterpret_cast<__gm__ uint8_t*>(ctx) + sizeof(kernel_context));
        block = static_cast<uint32_t>(AscendC::GetBlockIdx());
        bytes = ctx->bytes;
        stride = (bytes > BLOCK_STRIDE_BYTES) ? bytes : BLOCK_STRIDE_BYTES;
        base = static_cast<uint64_t>(block) * stride; // 本 block 独占的区间：[block * stride, block * stride + bytes)
        rounds = ctx->rounds;
        warmups = ctx->warmups;
        sync_each = ctx->sync_each;
        src = reinterpret_cast<__gm__ uint8_t*>(ctx->src);
        dst = reinterpret_cast<__gm__ uint8_t*>(ctx->dst);
        tiles = (bytes + TILE_BYTES - 1U) / TILE_BYTES;
        buf[0] = workspace;
        buf[1] = workspace + TILE_BYTES;
    }

    __aicore__ inline void process()
    {
        for (uint32_t i = 0U; i < warmups; ++i) {
            copy_once();
        }
        asc_sync_pipe(PIPE_ALL);
        // 预热后用 SyncAll 让所有 block 从同一时刻开始计时
        AscendC::SyncAll<true>();
        const uint64_t start_cycle = AscendC::GetSystemCycle();
        for (uint32_t i = 0U; i < rounds; ++i) {
            copy_once();
            if (sync_each != 0U) {
                asc_sync_pipe(PIPE_ALL);
            }
        }
        asc_sync_pipe(PIPE_ALL);
        // cycles 在本核内相减，不依赖各核计数器对齐
        cycles[block] = AscendC::GetSystemCycle() - start_cycle;
    }

private:
    // 两个 UB buffer 交替使用：当前 tile 在 cur，下一个 tile 预装到 next。
    // 预装 next 前先等 next 上一次写回完成，避免覆盖尚未写出的数据。
    __aicore__ inline void copy_once()
    {
        load(0U, buf[0]);
        for (uint64_t cur_tile = 0U; cur_tile < tiles; ++cur_tile) {
            __ubuf__ uint8_t* cur = buf[cur_tile & 1U];
            const uint64_t next = cur_tile + 1U;
            AscendC::SetFlag<AscendC::HardEvent::MTE2_S>(EVENT_ID0);
            if (next < tiles) {
                AscendC::SetFlag<AscendC::HardEvent::MTE3_S>(EVENT_ID0);
                AscendC::WaitFlag<AscendC::HardEvent::MTE3_S>(EVENT_ID0);
                load(next, buf[next & 1U]);
            }
            AscendC::WaitFlag<AscendC::HardEvent::MTE2_S>(EVENT_ID0);
            store(cur_tile, cur);
        }
        AscendC::SetFlag<AscendC::HardEvent::MTE3_S>(EVENT_ID0);
        AscendC::WaitFlag<AscendC::HardEvent::MTE3_S>(EVENT_ID0);
    }

    __aicore__ inline uint32_t tile_bytes(uint64_t tile) const
    {
        const uint64_t offset = tile * TILE_BYTES;
        return (offset + TILE_BYTES <= bytes) ? TILE_BYTES : static_cast<uint32_t>(bytes - offset);
    }

    __aicore__ inline void load(uint64_t tile, __ubuf__ uint8_t* buffer)
    {
        asc_copy_gm2ub_align(buffer, src + base + tile * TILE_BYTES, tile_bytes(tile));
    }

    __aicore__ inline void store(uint64_t tile, __ubuf__ uint8_t* buffer)
    {
        asc_copy_ub2gm_align(dst + base + tile * TILE_BYTES, buffer, tile_bytes(tile));
    }

    __gm__ kernel_context* ctx{nullptr};
    __gm__ uint64_t* cycles{nullptr};
    __gm__ uint8_t* src{nullptr};
    __gm__ uint8_t* dst{nullptr};
    __ubuf__ uint8_t* buf[TILE_COUNT]{nullptr, nullptr};
    uint64_t tiles{0};
    uint64_t bytes{0};
    uint64_t stride{0};
    uint64_t base{0};
    uint32_t block{0};
    uint32_t rounds{0};
    uint32_t warmups{0};
    uint32_t sync_each{0};
};

} // namespace ubmem_perf_example

// UB_MEM 数据搬运 kernel：每个 block 按 GM->UB->GM 搬运一份 DataSize，预热后计时。
// 只用 Vector 核；SyncAll 要求 kernel 声明为 __mix__(0, 1)。
__global__ __mix__(0, 1) void ubmem_perf_kernel(GM_ADDR context)
{
    AscendC::InitSocState();

    __ubuf__ uint8_t workspace[ubmem_perf_example::TILE_COUNT][ubmem_perf_example::TILE_BYTES];
    ubmem_perf_example::kernel_ubmem_perf op;
    op.init(context, workspace[0]);
    op.process();
}

extern "C" aclError launch_ubmem_perf(uint64_t context, uint32_t block_dim, aclrtStream stream)
{
    if (context == 0ULL || stream == nullptr || block_dim == 0U) {
        return ACL_ERROR_INVALID_PARAM;
    }

    ubmem_perf_kernel<<<block_dim, 0, stream>>>(reinterpret_cast<GM_ADDR>(context));
    return ACL_SUCCESS;
}
