/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// CCU resource setup follows cann/asc-comm examples/ccu/ccu_direct/10_ccu_transfer.
#include "channel.h"
#include "transfer.h"
#include <chrono>
#include "kernels_ccu.h"

#include <hccl/hccl_ccu_res.h>
#include <hccl/hccl_channel.h>
#include <hccl/hccl_rank_graph.h>
#include <hcomm/ccu/ccu_res.h>
#include <ccu/ccu_host_launch.h>

#include <algorithm>
#include <array>
#include <limits>

namespace abw {
namespace {
constexpr uint64_t MaxOperationBytes = 256ULL << 20; // exclusive, direct memory path

struct Regions {
    CcuRegion source;
    CcuRegion destination;
};

void validate(const Context& ctx)
{
    const auto& p = ctx.plan;
    if (p.devices.size() != 2 || p.devices.front() == p.devices.back() || ctx.rank < 0 || ctx.rank > 1 ||
        p.edges.empty() || p.edges.size() > 2 || (p.op != "read" && p.op != "write") || p.channels != 1) {
        throw Unsupported("CCU requires two distinct ranks and one UB_CTP read or write channel");
    }
    if (!ctx.comm || !ctx.stream || !ctx.allGather) {
        throw std::runtime_error("CCU requires communicator, stream and private rank exchange");
    }
    std::array<bool, 2> seen{};
    for (const auto& edge : p.edges) {
        if (edge.src < 0 || edge.src > 1 || edge.dst != 1 - edge.src ||
            edge.initiator != (p.op == "read" ? edge.dst : edge.src) || seen[edge.initiator]) {
            throw Unsupported("CCU expects at most one correctly oriented transfer per initiator");
        }
        seen[edge.initiator] = true;
        if (!edge.bytes || !p.chunk || std::min(edge.bytes, p.chunk) >= MaxOperationBytes ||
            (edge.bytes - 1) / p.chunk > UINT32_MAX ||
            edge.bytes > std::numeric_limits<uint64_t>::max() / std::max({p.rounds, p.warmup, 1U})) {
            throw Unsupported("CCU requires a valid payload and nonzero chunks strictly below 256 MiB");
        }
    }
}

void setupChannel(Context& ctx, CcuDispatch& dispatch)
{
    auto desc = channelRoute(ctx, 1 - ctx.rank, COMM_PROTOCOL_UB_CTP);
    EndpointAttrDieId die = 0;
    check(
        HcclRankGraphGetEndpointInfo(ctx.comm, ctx.rank, &desc.localEndpoint, ENDPOINT_ATTR_DIE_ID, sizeof(die), &die),
        "CCU endpoint die");
    if (die >= 2) {
        throw Unsupported("CCU supports die 0 or 1");
    }
    dispatch.dieMask = 1ULL << die;
    check(HcclChannelAcquire(ctx.comm, COMM_ENGINE_CCU, &desc, 1, &dispatch.channel), "CCU HcclChannelAcquire");
    uint32_t count = 0;
    check(HcclCommQueryCcuIns(ctx.comm, &dispatch.instance, &count), "HcclCommQueryCcuIns");
    if (!dispatch.channel || count != 1 || !dispatch.instance) {
        throw Unsupported("CCU channel or instance unavailable, check CCU_SCHED");
    }
    // Channel and direction are embedded into the translated binary. The library
    // additionally keys the cache by instance and die. Never include tokens.
    const auto key = "ascbandwidth-v1:" + ctx.plan.op + ":" + std::to_string(dispatch.channel);
    dispatch.cacheTag = asccomm_ccu_get_launch_hash_tag(key.c_str());
    if (!dispatch.cacheTag) {
        throw Unsupported("CCU could not enable binary reuse");
    }
}

CcuRegion allocate(Context& ctx, uint64_t bytes)
{
    if (!bytes) {
        return {};
    }
    void* memory = nullptr;
    check(aclrtMalloc(&memory, bytes, ACL_MEM_MALLOC_HUGE_ONLY), "CCU aclrtMalloc");
    ctx.registeredAllocations.push_back(memory);
    CcuRegion region{reinterpret_cast<uint64_t>(memory), 0};
    check(static_cast<int>(HcommCcuGetMemToken(region.address, bytes, &region.token)), "HcommCcuGetMemToken");
    return region;
}

class CcuTransfer final : public Transfer {
public:
    explicit CcuTransfer(Context& ctx) : context_(ctx)
    {
        validate(ctx);
        dispatch_.read = ctx.plan.op == "read";
        dispatch_.chunk = ctx.plan.chunk;
        for (const auto& edge : ctx.plan.edges) {
            if (edge.src == ctx.rank) {
                sourceBytes_ = edge.bytes;
            }
            if (edge.dst == ctx.rank) {
                destinationBytes_ = edge.bytes;
            }
            if (edge.initiator == ctx.rank) {
                dispatch_.bytes = edge.bytes;
            }
        }
        setupChannel(ctx, dispatch_);
        ctx.registeredAllocations.reserve(ctx.registeredAllocations.size() + 3);
        regions_.source = allocate(ctx, sourceBytes_);
        regions_.destination = allocate(ctx, destinationBytes_);
        if (dispatch_.bytes) {
            dispatch_.completedAddress = allocate(ctx, sizeof(uint64_t)).address;
        }
        std::array<Regions, 2> ranks{};
        ctx.allGather(&regions_, ranks.data(), sizeof(Regions));
        if (dispatch_.bytes) {
            const auto& peer = ranks[1 - ctx.rank];
            dispatch_.local = dispatch_.read ? regions_.destination : regions_.source;
            dispatch_.remote = dispatch_.read ? peer.source : peer.destination;
            if (!dispatch_.local.address || !dispatch_.remote.address) {
                throw std::runtime_error("CCU peer buffer exchange failed");
            }
        }
    }

    void prepare(uint32_t epoch) override
    {
        seed_ = 0xCC00B200U + epoch * 2U + context_.rank;
        if (dispatch_.bytes) {
            check(
                aclrtMemset(reinterpret_cast<void*>(dispatch_.completedAddress), sizeof(uint64_t), 0, sizeof(uint64_t)),
                "CCU clear completion count");
        }
        if (sourceBytes_) {
            fillDevice(reinterpret_cast<void*>(regions_.source.address), sourceBytes_, seed_);
        }
        if (destinationBytes_) {
            fillDevice(reinterpret_cast<void*>(regions_.destination.address), destinationBytes_, ~seed_);
        }
    }

    void launch(uint32_t rounds) override
    {
        if (dispatch_.bytes && rounds) {
            const auto start = std::chrono::steady_clock::now();
            check(enqueueCcu(dispatch_, context_.stream, rounds), "CCU direct launch");
            enqueueNs_ = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
        }
    }

    Details verify(uint32_t rounds) override
    {
        if (!context_.plan.skipVerification && sourceBytes_) {
            checkDevice(reinterpret_cast<void*>(regions_.source.address), sourceBytes_, seed_);
        }
        if (!context_.plan.skipVerification && destinationBytes_) {
            checkDevice(reinterpret_cast<void*>(regions_.destination.address), destinationBytes_, seed_ ^ 1U);
        }
        Details d;
        if (dispatch_.bytes) {
            const uint64_t expected = (1 + (dispatch_.bytes - 1) / dispatch_.chunk) * rounds;
            check(
                aclrtMemcpy(
                    &d.operations, sizeof(d.operations), reinterpret_cast<void*>(dispatch_.completedAddress),
                    sizeof(d.operations), ACL_MEMCPY_DEVICE_TO_HOST),
                "CCU read completion count");
            if (d.operations != expected) {
                throw std::runtime_error(
                    "CCU completed " + std::to_string(d.operations) + " operations, expected " +
                    std::to_string(expected));
            }
        }
        d.enqueueNs = enqueueNs_;
        d.note = "CCU UB_CTP direct, event_wait and count per chunk, one local status store per mission, die=" +
                 std::to_string(dispatch_.dieMask == 1 ? 0 : 1);
        if (!context_.plan.warmup) {
            d.note += ", first sample includes kernel registration";
        }
        return d;
    }

private:
    Context& context_;
    CcuDispatch dispatch_;
    Regions regions_;
    uint64_t sourceBytes_ = 0;
    uint64_t destinationBytes_ = 0;
    uint32_t seed_ = 0;
    double enqueueNs_ = 0;
};
} // namespace

std::unique_ptr<Transfer> makeCcu(Context& ctx) { return std::make_unique<CcuTransfer>(ctx); }
} // namespace abw
