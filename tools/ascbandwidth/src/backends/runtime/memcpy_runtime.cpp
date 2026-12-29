/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "transfer.h"
#include <algorithm>
#include <cstring>
#include <sstream>

namespace abw {
// Offset-sensitive data catches swapped blocks, reversed directions and stale samples.
uint32_t patternWord(uint32_t seed, uint32_t index)
{
    uint32_t x = index * 0x9e3779b9U + seed * 0x85ebca6bU + 17;
    x = (x ^ (x >> 16)) * 0x7feb352dU;
    x = (x ^ (x >> 15)) * 0x846ca68bU;
    return x ^ (x >> 16);
}

namespace {
constexpr size_t Staging = 1u << 20;
void patternBytes(unsigned char* data, size_t size, uint64_t offset, uint32_t seed)
{
    for (size_t i = 0; i < size; i += 4) {
        uint32_t v = patternWord(seed, static_cast<uint32_t>((offset + i) / 4));
        std::memcpy(data + i, &v, std::min<size_t>(4, size - i));
    }
}

void validate(const unsigned char* data, const unsigned char* expected, size_t len, uint64_t offset)
{
    auto mismatch = std::mismatch(data, data + len, expected);
    if (mismatch.first != data + len)
        throw std::runtime_error("Payload mismatch at byte " + std::to_string(offset + (mismatch.first - data)));
}

struct Storage {
    bool host = false;
    unsigned char* data = nullptr;
    uint64_t bytes = 0;
    Context& ctx;
    explicit Storage(Context& context) : ctx(context) {}
    Storage(const Storage&) = delete;
    void allocate(bool onHost, uint64_t len)
    {
        bytes = len;
        host = onHost;
        void* addr = nullptr;
        if (host)
            check(aclrtMallocHost(&addr, bytes), "aclrtMallocHost");
        else
            check(aclrtMalloc(&addr, bytes, ACL_MEM_MALLOC_HUGE_FIRST), "aclrtMalloc");
        data = static_cast<unsigned char*>(addr);
    }
    ~Storage()
    {
        if (data) {
            ctx.recordCleanup(host ? aclrtFreeHost(data) : aclrtFree(data));
        }
    }
    void set(uint32_t seed)
    {
        if (host)
            patternBytes(data, bytes, 0, seed);
        else
            fillDevice(data, bytes, seed);
    }
    void test(uint32_t seed)
    {
        if (!host) {
            checkDevice(data, bytes, seed);
            return;
        }
        std::vector<unsigned char> expected(std::min<uint64_t>(Staging, bytes));
        for (uint64_t off = 0; off < bytes; off += Staging) {
            auto len = std::min<uint64_t>(Staging, bytes - off);
            patternBytes(expected.data(), len, off, seed);
            validate(data + off, expected.data(), len, off);
        }
    }
};

struct Lane {
    Storage src, dst;
    aclrtStream stream = nullptr;
    aclrtMemcpyKind kind = ACL_MEMCPY_DEVICE_TO_DEVICE;
    uint32_t seed = 0;
    bool own = false;
    Lane(Context& ctx, const Edge& e, aclrtStream existing) : src(ctx), dst(ctx)
    {
        src.allocate(e.src == Host, e.bytes);
        dst.allocate(e.dst == Host, e.bytes);
        if (src.host)
            kind = ACL_MEMCPY_HOST_TO_DEVICE;
        else if (dst.host)
            kind = ACL_MEMCPY_DEVICE_TO_HOST;
        stream = existing;
        if (!stream) {
            check(aclrtCreateStream(&stream), "background stream");
            own = true;
        }
    }
    ~Lane()
    {
        if (own)
            src.ctx.recordCleanup(aclrtDestroyStream(stream));
    }
    void copy() { check(aclrtMemcpyAsync(dst.data, dst.bytes, src.data, src.bytes, kind, stream), "aclrtMemcpyAsync"); }
};

class Runtime final : public Transfer {
    Context& ctx_;
    std::vector<std::unique_ptr<Lane>> streams_;

public:
    explicit Runtime(Context& ctx) : ctx_(ctx)
    {
        if (ctx.plan.op == "event")
            return;
        for (const auto& e : ctx.plan.edges)
            if (e.initiator == ctx.rank)
                streams_.emplace_back(std::make_unique<Lane>(ctx, e, streams_.empty() ? ctx.stream : nullptr));
        if (streams_.empty())
            throw std::logic_error("No Runtime flow");
    }
    void prepare(uint32_t epoch) override
    {
        unsigned lane = 0;
        for (auto& s : streams_) {
            s->seed = 1 + epoch * 64 + ctx_.rank * 2 + lane++;
            s->src.set(s->seed);
            s->dst.set(~s->seed);
        }
    }
    void launch(uint32_t rounds) override
    {
        // The measured stream carries the target, overlapping independent 2S traffic.
        // Background completion is checked after recording the target's end event.
        for (uint32_t i = 0; i < rounds; ++i)
            for (auto lane = streams_.rbegin(); lane != streams_.rend(); ++lane)
                (*lane)->copy();
    }
    void joinBackground() override
    {
        for (auto& s : streams_)
            if (s->own)
                check(aclrtSynchronizeStream(s->stream), "background completion");
    }
    Details verify(uint32_t rounds) override
    {
        if (!ctx_.plan.skipVerification) {
            for (auto& s : streams_)
                s->dst.test(s->seed);
        }
        Details d;
        if (ctx_.plan.volume(ctx_.rank))
            d.operations = rounds;
        if (ctx_.plan.edges.size() > 1)
            d.note = "Host-coordinated pressure; physical overlap not measured";
        return d;
    }
};
} // namespace

void fillDevice(void* device, uint64_t bytes, uint32_t seed)
{
    std::vector<unsigned char> buf(std::min<uint64_t>(Staging, bytes));
    for (uint64_t off = 0; off < bytes; off += Staging) {
        auto len = std::min<uint64_t>(Staging, bytes - off);
        patternBytes(buf.data(), len, off, seed);
        check(
            aclrtMemcpy(static_cast<unsigned char*>(device) + off, len, buf.data(), len, ACL_MEMCPY_HOST_TO_DEVICE),
            "initialize device data");
    }
}

void checkDevice(const void* device, uint64_t bytes, uint32_t seed)
{
    std::vector<unsigned char> actual(std::min<uint64_t>(Staging, bytes)), expected(actual.size());
    for (uint64_t off = 0; off < bytes; off += Staging) {
        auto len = std::min<uint64_t>(Staging, bytes - off);
        patternBytes(expected.data(), len, off, seed);
        check(
            aclrtMemcpy(
                actual.data(), len, static_cast<const unsigned char*>(device) + off, len, ACL_MEMCPY_DEVICE_TO_HOST),
            "read device result");
        validate(actual.data(), expected.data(), len, off);
    }
}

std::unique_ptr<Transfer> makeRuntime(Context& ctx) { return std::make_unique<Runtime>(ctx); }
} // namespace abw
