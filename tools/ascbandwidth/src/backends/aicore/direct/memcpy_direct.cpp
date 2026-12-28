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
// UB_MEM mapping follows the asc-comm ubmem_perf example. Only mapped
// HCCL windows may be dereferenced by SIMT and MTE, never an URMA address.
#include "channel.h"
#include "transfer.h"
#include "kernels.h"
#include <hccl/hccl_channel.h>
#include <hccl/hccl_comm.h>
#include <hccl/hccl_rank_graph.h>
#include <hccl/hccl_res.h>
#include <algorithm>
#include <map>
#include <set>

namespace abw {
namespace {
using Address = unsigned char*;

Address allocate(Context& ctx, uint64_t size)
{
    void* ptr = nullptr;
    check(aclrtMalloc(&ptr, size, ACL_MEM_MALLOC_HUGE_FIRST), "direct allocation");
    ctx.registeredAllocations.push_back(ptr);
    return static_cast<Address>(ptr);
}

std::map<int, Address> mapPeers(Context& ctx, uint64_t required)
{
    void* local = nullptr;
    uint64_t capacity = 0;
    check(HcclGetHcclBuffer(ctx.comm, &local, &capacity), "HcclGetHcclBuffer");
    std::map<int, Address> addresses;
    if (!local)
        throw Unsupported("No local HCCL window");
    addresses[ctx.rank] = static_cast<Address>(local);
    CommMem memory{COMM_MEM_TYPE_DEVICE, allocate(ctx, 4096), 4096};
    HcclMemHandle handle = nullptr;
    auto name = "ascbandwidth_ubmem_" + std::to_string(ctx.rank);
    check(HcclCommMemReg(ctx.comm, name.c_str(), &memory, &handle), "UB_MEM registration");
    std::set<int> peers;
    for (const auto& e : ctx.plan.edges) {
        if (e.src == ctx.rank)
            peers.insert(e.dst);
        if (e.dst == ctx.rank)
            peers.insert(e.src);
    }
    std::vector<HcclChannelDesc> desc;
    for (int peer : peers) {
        auto d = channelRoute(ctx, peer, COMM_PROTOCOL_UB_MEM);
        d.memHandles = &handle;
        d.memHandleNum = 1;
        desc.push_back(d);
    }
    std::vector<ChannelHandle> channels(peers.size());
    ctx.barrier();
    check(HcclChannelAcquire(ctx.comm, COMM_ENGINE_AIV, desc.data(), desc.size(), channels.data()), "UB_MEM channels");
    size_t i = 0;
    for (int peer : peers) {
        void* remote = nullptr;
        uint64_t size = 0;
        check(HcclChannelGetHcclBuffer(ctx.comm, channels[i++], &remote, &size), "UB_MEM remote mapping");
        if (!remote)
            throw Unsupported("Empty peer mapping");
        capacity = std::min(capacity, size);
        addresses[peer] = static_cast<Address>(remote);
    }
    std::vector<uint64_t> caps(ctx.plan.devices.size());
    ctx.allGather(&capacity, caps.data(), sizeof(capacity));
    capacity = *std::min_element(caps.begin(), caps.end());
    if (capacity < required)
        throw Unsupported(
            "Required UB_MEM window " + std::to_string(required) + " B exceeds mapped capacity " +
            std::to_string(capacity) + " B");
    return addresses;
}

void makeChain(Address src, uint64_t bytes)
{
    constexpr size_t Page = 65536;
    uint64_t nodes = bytes / 8;
    std::vector<uint64_t> offsets(std::min<uint64_t>(Page, nodes));
    for (uint64_t begin = 0; begin < nodes; begin += Page) {
        auto len = std::min<uint64_t>(Page, nodes - begin);
        for (size_t i = 0; i < len; ++i)
            offsets[i] = (begin + i + ChainStride) % nodes + 1;
        check(
            aclrtMemcpy(src + 8 * begin, 8 * len, offsets.data(), 8 * len, ACL_MEMCPY_HOST_TO_DEVICE),
            "chain initialization");
    }
}

void checkWrite(Address dst, uint32_t seed, uint64_t bytes)
{
    constexpr size_t Page = 65536;
    uint64_t words = bytes / 4;
    std::vector<uint32_t> values(std::min<uint64_t>(Page, words));
    for (uint64_t begin = 0; begin < words; begin += Page) {
        auto len = std::min<uint64_t>(Page, words - begin);
        check(
            aclrtMemcpy(values.data(), 4 * len, dst + begin * 4, 4 * len, ACL_MEMCPY_DEVICE_TO_HOST),
            "write validation");
        for (size_t i = 0; i < len; ++i)
            if (values[i] != (seed ^ static_cast<uint32_t>(begin + i)))
                throw std::runtime_error("Write mismatch at word " + std::to_string(begin + i));
    }
}

struct Endpoint {
    size_t edge;
    Address src, dst;
};

class Direct final : public Transfer {
    Context& ctx_;
    Access access_ = Access::Copy;
    std::vector<Endpoint> local_;
    std::vector<DirectLane> lanes_;
    DirectLane* table_ = nullptr;
    uint32_t epoch_ = 0;
    uint64_t checkWords_ = 0;
    uint32_t seed(size_t edge) const { return 101 + epoch_ * 32 + static_cast<uint32_t>(edge); }
    void checkRead(Address dst)
    {
        const auto& p = ctx_.plan;
        const auto key = seed(0);
        std::vector<uint32_t> values(checkWords_);
        check(
            aclrtMemcpy(values.data(), checkWords_ * 4, dst, checkWords_ * 4, ACL_MEMCPY_DEVICE_TO_HOST),
            "read witnesses");
        if (p.route == Route::LoadStore) {
            for (uint64_t i = 0; i < p.bytes / 4; ++i)
                values[i % checkWords_] -= patternWord(key, i);
        } else {
            const auto slice = p.bytes / p.blocks;
            for (uint64_t b = 0; b < p.blocks; ++b) {
                uint32_t sum = 0;
                for (uint64_t j = 0; j < slice; j += p.tile)
                    sum = sum * 33U + patternWord(key, (b * slice + j) / 4);
                for (uint32_t i = 0; i < 8; ++i) {
                    uint32_t v = values[b * 8 + i];
                    if (v != sum + i)
                        throw std::runtime_error(
                            "MTE sample mismatch on block " + std::to_string(b) + " word " + std::to_string(i) +
                            ", got " + std::to_string(v) + ", expected " + std::to_string(sum + i));
                    values[b * 8 + i] = 0;
                }
            }
        }
        if (std::any_of(values.begin(), values.end(), [](uint32_t x) { return x != 0; }))
            throw std::runtime_error("Read witness mismatch");
    }

public:
    explicit Direct(Context& ctx) : ctx_(ctx)
    {
        const auto& p = ctx_.plan;
        bool local = p.devices.size() == 1;
        if (!p.bytes || p.bytes % 4)
            throw Unsupported("SIMT requires multiples of 4 B");
        if (p.route == Route::Mte && (p.bytes % (32 * p.blocks) || p.tile % 32 || p.tile > 65536))
            throw Unsupported("MTE needs 32 B aligned slices and tiles, maximum tile 64 KiB");
        if (p.op == "latency") {
            if (p.bytes <= 8 * ChainStride || p.bytes % 8 || p.blocks != 1)
                throw Unsupported("Chain requires >128 B, 8 B aligned and one block");
            access_ = Access::Chase;
        }
        if (local && p.op == "read")
            access_ = Access::ReadOnly;
        if (local && p.op == "write")
            access_ = Access::WriteOnly;
        if (local) {
            auto src = access_ == Access::WriteOnly ? nullptr : allocate(ctx, p.bytes);
            if (access_ == Access::ReadOnly) {
                checkWords_ = p.route == Route::Mte ? 8 * p.blocks : Threads * p.blocks;
            }
            auto dst = allocate(ctx, checkWords_ ? checkWords_ * 4 : p.bytes);
            local_.push_back({0, src, dst});
            lanes_.push_back({reinterpret_cast<uint64_t>(src), reinterpret_cast<uint64_t>(dst)});
        } else {
            const auto stride = (p.bytes + 511) / 512 * 512;
            auto addresses = mapPeers(ctx, stride * p.edges.size());
            for (size_t i = 0; i < p.edges.size(); ++i) {
                const auto& e = p.edges[i];
                if (ctx.rank != e.src && ctx.rank != e.dst)
                    continue;
                Address src = addresses.at(e.src) + i * stride;
                Address dst = addresses.at(e.dst) + i * stride;
                local_.push_back({i, e.src == ctx.rank ? src : nullptr, e.dst == ctx.rank ? dst : nullptr});
                if (ctx.rank == e.initiator)
                    lanes_.push_back({reinterpret_cast<uint64_t>(src), reinterpret_cast<uint64_t>(dst)});
            }
        }
        if (lanes_.empty())
            return;
        if (p.route == Route::LoadStore) {
            const size_t size = sizeof(DirectLane) * lanes_.size();
            table_ = reinterpret_cast<DirectLane*>(allocate(ctx, size));
            check(aclrtMemcpy(table_, size, lanes_.data(), size, ACL_MEMCPY_HOST_TO_DEVICE), "SIMT edge table");
        } else if (lanes_.size() != 1)
            throw Unsupported("MTE supports one flow per initiator");
    }
    void prepare(uint32_t epoch) override
    {
        epoch_ = epoch;
        for (const auto& e : local_) {
            const auto bytes = ctx_.plan.bytes;
            if (e.src) {
                if (access_ == Access::Chase)
                    makeChain(e.src, bytes);
                else
                    fillDevice(e.src, bytes, seed(e.edge));
            }
            if (e.dst)
                fillDevice(e.dst, checkWords_ ? checkWords_ * 4 : bytes, ~seed(e.edge));
        }
    }
    void launch(uint32_t rounds) override
    {
        if (lanes_.empty())
            return;
        const auto& p = ctx_.plan;
        if (p.route == Route::LoadStore)
            check(
                launchSimt(ctx_.stream, table_, lanes_.size(), p.blocks, p.bytes, access_, seed(0), rounds),
                "SIMT dispatch");
        else
            check(
                launchMte(ctx_.stream, lanes_.front(), p.blocks, p.bytes, p.tile, access_ == Access::ReadOnly, rounds),
                "MTE dispatch");
    }
    Details verify(uint32_t rounds) override
    {
        const auto& p = ctx_.plan;
        for (const auto& e : local_)
            if (e.dst && (!p.skipVerification || access_ == Access::Chase)) {
                if (access_ == Access::Chase) {
                    uint64_t offset = 0;
                    check(aclrtMemcpy(&offset, 8, e.dst, 8, ACL_MEMCPY_DEVICE_TO_HOST), "chain result");
                    if (offset != rounds * ChainStride % (p.bytes / 8) + 1)
                        throw std::runtime_error("Invalid final chain offset");
                } else if (access_ == Access::ReadOnly)
                    checkRead(e.dst);
                else if (access_ == Access::WriteOnly)
                    checkWrite(e.dst, seed(e.edge), p.bytes);
                else
                    checkDevice(e.dst, p.bytes, seed(e.edge));
            }
        Details d;
        d.operations = rounds * lanes_.size();
        if (access_ == Access::ReadOnly && !p.skipVerification)
            d.note = p.route == Route::Mte ? "GM to UB, sampled verification: one word per tile" :
                                             "Per-thread checksum over every source word";
        else if (access_ == Access::Chase)
            d.note = "UB_MEM 128-byte stride, dependent 64-bit offsets, event interval per hop";
        else
            d.note = p.devices.size() == 1 ? "Local memory" : "UB_MEM mapped HCCL window";
        return d;
    }
};
} // namespace
std::unique_ptr<Transfer> makeDirect(Context& ctx) { return std::make_unique<Direct>(ctx); }
} // namespace abw
