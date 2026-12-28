/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// Topology selection follows asc-comm's channel utility with one canonical
// directed query for both endpoints. Only use the public rank graph and descriptor.
#pragma once
#include "transfer.h"
#include <hccl/hccl_channel.h>
#include <hccl/hccl_comm.h>
#include <hccl/hccl_rank_graph.h>
#include <hccl/hccl_res.h>
#include <algorithm>
#include <cstring>
#include <sstream>

namespace abw {
inline HcclChannelDesc channelRoute(const Context& ctx, int peer, CommProtocol protocol)
{
    uint32_t* layers = nullptr;
    uint32_t count = 0;
    check(HcclRankGraphGetLayers(ctx.comm, &layers, &count), "HcclRankGraphGetLayers");
    const auto src = std::min(ctx.rank, peer), dst = std::max(ctx.rank, peer);
    for (uint32_t l = 0; layers && l < count; ++l) {
        CommLink* links = nullptr;
        uint32_t n = 0;
        check(HcclRankGraphGetLinks(ctx.comm, layers[l], src, dst, &links, &n), "HcclRankGraphGetLinks");
        for (uint32_t i = 0; links && i < n; ++i) {
            if (links[i].linkAttr.linkProtocol != protocol)
                continue;
            HcclChannelDesc d{};
            check(HcclChannelDescInit(&d, 1), "HcclChannelDescInit");
            d.remoteRank = peer;
            d.channelProtocol = protocol;
            d.localEndpoint = ctx.rank == src ? links[i].srcEndpointDesc : links[i].dstEndpointDesc;
            d.remoteEndpoint = ctx.rank == src ? links[i].dstEndpointDesc : links[i].srcEndpointDesc;
            return d;
        }
    }
    throw Unsupported(
        std::string("No ") + (protocol == COMM_PROTOCOL_UB_MEM ? "UB_MEM" : "UB_CTP") + " route to rank " +
        std::to_string(peer));
}

inline uint64_t registeredAddress(
    int peer, const char* expectedTag, uint64_t bytes, uint32_t count, const CommMem* mem, const char* const* tags)
{
    if (!expectedTag || !*expectedTag || !bytes)
        throw std::invalid_argument("Invalid memory registration request");
    // HCOMM may also exchange its own HcclBuffer. Neither the order nor the
    // number of regions identifies our memory. Only use a unique, tagged entry.
    uint32_t matches = 0;
    uint32_t tagged = 0;
    uint32_t selected = 0;
    for (uint32_t i = 0; tags && i < count; ++i) {
        if (tags[i] && tags[i][0]) {
            ++tagged;
            if (std::strcmp(tags[i], expectedTag) == 0) {
                selected = i;
                ++matches;
            }
        }
    }
    if (mem && matches == 1) {
        const auto& region = mem[selected];
        const uint64_t base = reinterpret_cast<uint64_t>(region.addr);
        if (region.type == COMM_MEM_TYPE_DEVICE && base && region.size >= bytes && base <= UINT64_MAX - bytes) {
            return base;
        }
    }
    std::ostringstream error;
    error << "UB_CTP rank " << peer << " registered memory mismatch: regions=" << count << ", tagged=" << tagged
          << ", matches=" << matches << ", required=" << bytes << ", table=" << (mem != nullptr);
    if (mem && matches == 1) {
        const auto& region = mem[selected];
        error << ", type=" << static_cast<int>(region.type) << ", size=" << region.size
              << ", address_present=" << (region.addr != nullptr);
    }
    throw std::runtime_error(error.str());
}
} // namespace abw
