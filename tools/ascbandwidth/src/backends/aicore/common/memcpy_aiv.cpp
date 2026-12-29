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

// Host setup follows asc-comm's URMA normal, batch and Work Queue performance examples.
#include "channel.h"
#include "transfer.h"
#include "kernels_aiv.h"

#include <hccl/hccl_channel.h>
#include <hccl/hccl_comm.h>
#include <hccl/hccl_rank_graph.h>
#include <hccl/hccl_res.h>

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace abw {
namespace {
using aiv::Lane;
using aiv::Method;
using aiv::Operation;
constexpr char MemoryTag[] = "ascbandwidth_data";
constexpr uint64_t Alignment = 512;

// Each directed edge owns a distinct slot on both endpoints. All ranks walk the
// same edge order, so remote offsets work even when fan-in buffer sizes differ.
struct Slot {
    size_t edge;
    int peer;
    uint64_t localOffset;
    uint64_t remoteOffset;
};

uint64_t padded(uint64_t bytes) { return (bytes + Alignment - 1) / Alignment * Alignment; }

Method methodFor(const Plan& p)
{
    if (p.route == Route::ChannelSimt)
        return Method::Batch;
    if (p.route == Route::WqSimt)
        return p.mode == "deferred" ? Method::DeferredQueue : Method::WorkQueue;
    if (p.op != "read" && p.op != "write" && p.op != "ack") {
        throw Unsupported("UB_CTP requires read, write or ack");
    }
    if (p.depth == 0 || p.depth > aiv::MaxDepth || p.chunk == 0 || p.chunk > aiv::MaxChunk || p.channels == 0) {
        throw Unsupported("UB_CTP needs depth 1..1024, chunk 1..256 MiB and at least one channel");
    }
    if (p.op == "ack" && (p.route != Route::ChannelSimd || p.mode != "immediate" || p.depth != 1 || p.channels != 1 ||
                          p.devices.size() != 2 || p.edges.size() != 1 || p.edges.front().bytes > p.chunk)) {
        throw Unsupported("ACK requires one immediate NBI channel, depth 1 and one unfragmented request");
    }
    if (p.cqe != "auto" && p.cqe != "every" && p.cqe != "tail") {
        throw Unsupported("Unknown UB_CTP CQE policy");
    }
    if ((p.route == Route::WqSimd || p.op == "ack") && p.cqe == "tail") {
        throw Unsupported("Work Queue and ACK need a CQE per operation");
    }
    if (p.route == Route::ChannelSimd) {
        if (p.mode == "immediate")
            return p.cqe == "tail" ? Method::ImmediateTail : Method::Immediate;
        // The UB_CTP commit contract requires a CQE on the last delayed request only.
        if (p.cqe == "every")
            throw Unsupported("Delayed UB_CTP NBI requires an ordered tail CQE");
        if (p.mode == "deferred")
            return Method::Deferred;
        if (p.mode == "batch")
            return Method::Batch;
    }
    if (p.route == Route::WqSimd && p.channels == 1) {
        if (p.mode == "immediate")
            return Method::WorkQueue;
        if (p.mode == "deferred")
            return Method::DeferredQueue;
    }
    throw Unsupported("Invalid AIV engine, channel count or submission mode");
}

HcclChannelDesc selectPath(Context& ctx, int peer, HcclMemHandle* memory)
{
    auto d = channelRoute(ctx, peer, COMM_PROTOCOL_UB_CTP);
    d.notifyNum = 0;
    d.memHandles = memory;
    d.memHandleNum = 1;
    return d;
}

uint64_t peerAddress(HcclComm comm, ChannelHandle channel, int peer, uint64_t bytes)
{
    uint32_t count = 0;
    CommMem* mem = nullptr;
    char** tags = nullptr;
    check(HcclChannelGetRemoteMems(comm, channel, &count, &mem, &tags), "HcclChannelGetRemoteMems");
    return registeredAddress(peer, MemoryTag, bytes, count, mem, tags);
}

class Nbi final : public Transfer {
public:
    explicit Nbi(Context& ctx) : ctx_(ctx), p_(ctx.plan), method_(methodFor(p_)), ack_(p_.op == "ack")
    {
        if (!ctx_.comm)
            throw Unsupported("AIV UB_CTP needs a communicator");
        std::vector<uint64_t> sizes(p_.devices.size());
        layout(sizes);
        ctx_.registeredAllocations.reserve(ctx_.registeredAllocations.size() + 2);
        if (!slots_.empty()) {
            data_ = static_cast<uint8_t*>(allocate(sizes[ctx_.rank], ACL_MEM_MALLOC_HUGE_ONLY));
            const CommMem memory{COMM_MEM_TYPE_DEVICE, data_, sizes[ctx_.rank]};
            check(HcclCommMemReg(ctx_.comm, MemoryTag, &memory, &handle_), "HcclCommMemReg");
        }
        connect(sizes);
        if (!lanes_.empty())
            deviceLanes_ = allocate(lanes_.size() * sizeof(Lane), ACL_MEM_MALLOC_HUGE_FIRST);
    }

    void reconfigure() override
    {
        // Only a successful drain and operation-count check permit another plan.
        // Leave the SQ/CQ cursors with the channel, including SIMT doorbell padding.
        if (!verified_ || ack_ || (p_.op != "read" && p_.op != "write"))
            throw std::logic_error("Cannot reuse an unverified or ACK channel");
        verified_ = false;
        method_ = methodFor(p_);
        for (auto& lane : lanes_)
            lane.depth = p_.depth;
    }

    void prepare(uint32_t epoch) override
    {
        verified_ = false;
        epoch_ = epoch;
        for (const auto& s : slots_) {
            const auto& e = p_.edges[s.edge];
            const uint32_t seed = pattern(s);
            fillDevice(data_ + s.localOffset, e.bytes, e.src == ctx_.rank ? seed : ~seed);
            if (ack_) {
                check(aclrtMemset(data_ + s.localOffset + padded(e.bytes), Alignment, 0, Alignment), "clear ACK flag");
            }
        }
        // The host template never receives device results. Upload NotRun and
        // zero counters each time, even for the first launch of a reused plan.
        for (auto& lane : lanes_)
            lane.sequenceBase = sequenceBase();
        if (deviceLanes_) {
            const size_t bytes = lanes_.size() * sizeof(Lane);
            check(
                aclrtMemcpy(deviceLanes_, bytes, lanes_.data(), bytes, ACL_MEMCPY_HOST_TO_DEVICE), "upload AIV lanes");
        }
    }

    void launch(uint32_t rounds) override
    {
        // Also launch the ACK responder. Only the requesting edge contributes timed bytes.
        if (deviceLanes_ && rounds) {
            const auto count = static_cast<uint32_t>(lanes_.size());
            switch (p_.route) {
#ifdef ABW_ENABLE_CHANNEL_SIMT
                case Route::ChannelSimt:
                    aiv::launchSimtChannel(ctx_.stream, deviceLanes_, count, rounds);
                    break;
#endif
#ifdef ABW_ENABLE_WQ_SIMT
                case Route::WqSimt:
                    aiv::launchSimtWq(
                        ctx_.stream, deviceLanes_, count, rounds, method_,
                        p_.coop == "thread" ? 1 :
                        p_.coop == "warp"   ? 32 :
                                              128);
                    break;
#endif
                case Route::ChannelSimd:
                case Route::WqSimd:
                    aiv::launch(ctx_.stream, deviceLanes_, count, rounds, method_, ack_);
                    break;
                default:
                    throw Unsupported("AICore request path unavailable");
            }
            check(aclrtGetLastError(ACL_RT_THREAD_LEVEL), "launch UB_CTP AIV kernel");
        }
    }

    Details verify(uint32_t rounds) override
    {
        Details result;
        if (!rounds)
            return result;
        if (deviceLanes_)
            inspect(rounds, result);
        for (const auto& s : slots_) {
            const auto bytes = p_.edges[s.edge].bytes;
            if (!p_.skipVerification)
                checkDevice(data_ + s.localOffset, bytes, pattern(s));
            if (ack_) {
                uint64_t flag = 0;
                check(
                    aclrtMemcpy(
                        &flag, sizeof(flag), data_ + s.localOffset + padded(bytes), sizeof(flag),
                        ACL_MEMCPY_DEVICE_TO_HOST),
                    "read ACK flag");
                if (flag != sequenceBase() + rounds) {
                    throw std::runtime_error("UB_CTP final notify/ACK sequence mismatch");
                }
            }
        }
        verified_ = true;
        return result;
    }

private:
    Context& ctx_;
    const Plan& p_;
    Method method_;
    bool ack_;
    bool verified_ = false;
    uint32_t epoch_ = 0;
    HcclMemHandle handle_ = nullptr;
    uint8_t* data_ = nullptr;
    void* deviceLanes_ = nullptr;
    std::vector<Slot> slots_;
    std::vector<Lane> lanes_;

    void* allocate(size_t bytes, aclrtMemMallocPolicy policy)
    {
        void* ptr = nullptr;
        check(aclrtMalloc(&ptr, bytes, policy), "aclrtMalloc(AIV)");
        ctx_.registeredAllocations.push_back(ptr); // parent frees only after HcclCommDestroy
        return ptr;
    }

    // Zero is the uninitialized value even during the warm-up epoch.
    uint64_t sequenceBase() const { return (static_cast<uint64_t>(epoch_) + 1) << 32; }

    uint32_t pattern(const Slot& slot) const
    {
        return 0x529a8f43U + epoch_ + 0x9e3779b9U * static_cast<uint32_t>(slot.edge);
    }

    void layout(std::vector<uint64_t>& sizes)
    {
        const int n = static_cast<int>(sizes.size());
        for (size_t i = 0; i < p_.edges.size(); ++i) {
            const auto& e = p_.edges[i];
            if (e.src < 0 || e.src >= n || e.dst < 0 || e.dst >= n || e.src == e.dst ||
                e.initiator != (p_.op == "read" ? e.dst : e.src)) {
                throw Unsupported("UB_CTP needs distinct device endpoints with a matching initiator");
            }
            if (e.bytes < p_.channels)
                throw Unsupported("Each UB_CTP channel requires at least one byte");
            // Avoid wrapping the ASC queue's 32-bit completion counters across launches.
            const uint64_t maxBytes = 1 + (e.bytes - 1) / p_.channels;
            const uint64_t entries = ack_ ? 2 : (1 + (maxBytes - 1) / p_.chunk) * p_.requestsPerChunk();
            const uint64_t rounds = p_.warmup + static_cast<uint64_t>(p_.rounds) * p_.samples;
            if (rounds > UINT32_MAX / entries)
                throw Unsupported("Reduce rounds or increase chunk for UB_CTP");
            if (e.src == ctx_.rank)
                slots_.push_back({i, e.dst, sizes[e.src], sizes[e.dst]});
            if (e.dst == ctx_.rank)
                slots_.push_back({i, e.src, sizes[e.dst], sizes[e.src]});
            const uint64_t size = padded(e.bytes) + (ack_ ? Alignment : 0);
            sizes[e.src] += size;
            sizes[e.dst] += size;
        }
    }

    void connect(const std::vector<uint64_t>& sizes)
    {
        // Acquire every peer's channels together. Opposite directions can share
        // a channel, but two posting blocks must never share a queue.
        std::map<int, const Slot*> peers;
        for (const auto& s : slots_) {
            auto& local = peers[s.peer];
            if (!ack_ && ctx_.rank != p_.edges[s.edge].initiator)
                continue;
            if (local)
                throw Unsupported("Duplicate UB_CTP initiator/peer edge");
            local = &s;
        }
        std::vector<HcclChannelDesc> desc;
        for (const auto& peer : peers) {
            desc.insert(desc.end(), p_.channels, selectPath(ctx_, peer.first, &handle_));
        }
        // Prevent an asymmetric topology or allocation failure from stranding a peer in acquire.
        ctx_.barrier();
        if (desc.empty())
            return;
        std::vector<ChannelHandle> channels(desc.size());
        check(
            HcclChannelAcquire(
                ctx_.comm, COMM_ENGINE_AIV, desc.data(), static_cast<uint32_t>(desc.size()), channels.data()),
            "HcclChannelAcquire(AIV)");
        std::set<ChannelHandle> unique;
        size_t index = 0;
        for (const auto& peer : peers) {
            for (uint32_t j = 0; j < p_.channels; ++j) {
                const auto channel = channels[index++];
                if (!channel || !unique.insert(channel).second) {
                    throw Unsupported("UB_CTP did not provide independent channels");
                }
                if (!peer.second)
                    continue;
                const uint64_t remote = peerAddress(ctx_.comm, channel, peer.first, sizes[peer.first]);
                addLane(*peer.second, j, channel, remote);
            }
        }
    }

    void addLane(const Slot& s, uint32_t j, ChannelHandle channel, uint64_t remote)
    {
        const auto& e = p_.edges[s.edge];
        const uint64_t part = e.bytes / p_.channels;
        const uint64_t extra = e.bytes % p_.channels;
        const uint64_t begin = j * part + std::min<uint64_t>(j, extra);
        const uint64_t local = reinterpret_cast<uint64_t>(data_ + s.localOffset);
        const bool source = e.src == ctx_.rank;
        remote += s.remoteOffset;
        Lane lane{};
        lane.channel = channel;
        lane.src = (source ? local : remote) + begin;
        lane.dst = (source ? remote : local) + begin;
        lane.bytes = part + (j < extra);
        lane.chunk = static_cast<uint32_t>(p_.chunk);
        lane.depth = p_.depth;
        lane.operation = source ? Operation::Write : Operation::Read;
        lane.status = aiv::NotRun;
        lane.profileSubmit = p_.profileSubmit;
        if (ack_) {
            lane.operation = source ? Operation::Request : Operation::Reply;
            lane.localSignal = local + padded(e.bytes);
            lane.remoteSignal = remote + padded(e.bytes);
            lane.timeoutCycles = p_.timeout * aiv::CyclesPerSecond / 2;
        }
        lanes_.push_back(lane);
    }

    void inspect(uint32_t rounds, Details& result) const
    {
        std::vector<Lane> done(lanes_.size());
        const size_t bytes = done.size() * sizeof(Lane);
        check(aclrtMemcpy(done.data(), bytes, deviceLanes_, bytes, ACL_MEMCPY_DEVICE_TO_HOST), "download AIV lanes");
        uint64_t cycles = 0;
        uint64_t groups = 0;
        for (size_t i = 0; i < done.size(); ++i) {
            const auto& lane = done[i];
            if (lane.status == aiv::Capacity) {
                throw Unsupported(
                    "UB_CTP depth exceeds hardware capacity (SQ " + std::to_string(lane.sqDepth) + ", CQ " +
                    std::to_string(lane.cqDepth) + ")");
            }
            if (lane.status == aiv::AckTimeout)
                throw std::runtime_error("UB_CTP notify/ACK timeout");
            if (lane.status == aiv::AckSequence)
                throw std::runtime_error("UB_CTP notify/ACK out of order");
            check(lane.status, "UB_CTP AIV post/commit/drain");
            const uint64_t count = (1 + (lanes_[i].bytes - 1) / p_.chunk) * rounds * p_.requestsPerChunk();
            if (lane.completed != count)
                throw std::runtime_error("UB_CTP operation count mismatch");
            if (lanes_[i].operation == Operation::Reply)
                continue;
            result.operations += count;
            groups += 1 + (count - 1) / p_.depth;
            cycles += lane.submitCycles;
            if (ack_) {
                if (!lane.ackCycles)
                    throw std::runtime_error("Empty UB_CTP round-trip interval");
                result.latencyNs = static_cast<double>(lane.ackCycles) / rounds;
            }
        }
        if (p_.path().model == ProgrammingModel::SIMT) {
            result.submitTicks = cycles;
            result.note = "SIMT " + p_.coop + ", " + std::to_string(groups) +
                          " drains; raw vector ticks through publication, excluding drain";
            return;
        }
        // Ascend 950 GetSystemCycle: 1 GHz. Submission excludes deferred publication and drain.
        if (result.operations)
            result.submitNs = static_cast<double>(cycles) / result.operations;
        std::ostringstream note;
        note << "UB_CTP, " << done.size() << " AIV channel(s)";
        if (ack_) {
            note << ", notify + sequence ACK, requester RTT excludes READY (1 GHz counter)";
        } else {
            const bool tail =
                method_ == Method::ImmediateTail || method_ == Method::Deferred || method_ == Method::Batch;
            note << ", " << groups << " drains, " << (tail ? "ordered tail CQE" : "CQE per operation");
            note << ", CQEs requested/ops=" << (tail ? groups : result.operations) << "/" << result.operations;
            if (cycles)
                note << ", post only (1 GHz counter)";
        }
        result.note = note.str();
    }
};
} // namespace

std::unique_ptr<Transfer> makeNbi(Context& ctx) { return std::make_unique<Nbi>(ctx); }
} // namespace abw
