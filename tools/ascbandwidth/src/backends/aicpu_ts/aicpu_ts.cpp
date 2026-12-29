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
// Adapted from cann/asc-comm examples/aicpu_ts/aicpu_ts_direct/{sdma,udma}_perftest.
// Use the runner's communicator, per-sample payload verification and local binary loader.
#include "channel.h"
#include "aicpu_ts.h"
#include "kernel_args.h"
#include "loader.h"
#include <hccl/hccl_rank_graph.h>
#include <elf.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace abw {
namespace {
using namespace ts;
namespace fs = std::filesystem;

void validate(const Context& ctx)
{
    const Plan& p = ctx.plan;
    const bool single = p.devices.size() == 1 && p.op == "copy";
    if (!ctx.comm || !ctx.stream || (!single && (p.devices.size() != 2 || p.devices[0] == p.devices[1])) ||
        ctx.rank < 0 || static_cast<size_t>(ctx.rank) >= p.devices.size() || p.channels != 1 || p.blocks != 1 ||
        (p.mode != "batch" && p.mode != "immediate") || (p.mode == "immediate" && p.depth != 1) || !p.depth ||
        p.depth > MaxDepth) {
        throw Unsupported("AICPU_TS requires a communicator, two ranks for UDMA, and immediate (1) or batch (1..1000)");
    }
    if (!p.bytes || !p.chunk || p.chunk > p.bytes || !p.timeout || !p.rounds ||
        p.bytes > UINT64_MAX / std::max(p.rounds, p.warmup)) {
        throw Unsupported("AICPU_TS requires a valid payload, chunk, timeout and round count");
    }
    if (p.edges.empty() || p.edges.size() > 2 || (p.op != "read" && p.op != "write" && p.op != "copy")) {
        throw Unsupported("AICPU_TS supports only SDMA copy and UDMA read/write");
    }
    bool seen[2]{};
    for (const auto& e : p.edges) {
        if (e.src < 0 || static_cast<size_t>(e.src) >= p.devices.size() ||
            e.dst != (p.op == "copy" ? e.src : 1 - e.src) || e.initiator != (p.op == "read" ? e.dst : e.src) ||
            seen[e.initiator] || e.bytes != p.bytes) {
            throw Unsupported("AICPU_TS expects one correctly oriented edge per active rank");
        }
        seen[e.initiator] = true;
    }
}

ChannelHandle channelFor(const Context& ctx, bool peerSync)
{
    auto desc = channelRoute(ctx, 1 - ctx.rank, COMM_PROTOCOL_UB_CTP);
    // Notify slots belong to the channel, even if the first plan is immediate.
    desc.notifyNum = peerSync ? BatchDone + 1 : 1;
    ChannelHandle result{};
    check(HcclChannelAcquire(ctx.comm, COMM_ENGINE_AICPU_TS, &desc, 1, &result), "TS HcclChannelAcquire");
    return result;
}

class Kernel {
    Context& ctx_;

public:
    explicit Kernel(Context& ctx) : ctx_(ctx) {}
    ~Kernel()
    {
        if (binary_)
            ctx_.recordCleanup(aclrtBinaryUnLoad(binary_));
        if (dependency_)
            ctx_.recordCleanup(aclrtBinaryUnLoad(dependency_));
    }

    void load()
    {
        standard_ = useStandardLoader(std::getenv("ABW_TS_LOADER"));
        const auto dir = fs::canonical("/proc/self/exe").parent_path() / "aicpu_ts";
        const auto json = (standard_ ? dir / "standard" : dir) / "libascbandwidth_ts.json";
        if (!fs::is_regular_file(json) || (!standard_ && !fs::is_regular_file(dir / "libascbandwidth_ts.so"))) {
            throw Unsupported("Missing AICPU_TS kernel files for " + json.string());
        }
        // Mode 0 only registers an already provisioned kernel. No automatic
        // changes to CANN packages, scheduler privileges or signature policy.
        if (!standard_)
            loadPrimitives();
        aclrtBinaryLoadOption option{};
        option.type = ACL_RT_BINARY_LOAD_OPT_CPU_KERNEL_MODE;
        option.value.cpuKernelMode = standard_ ? 0 : 1;
        aclrtBinaryLoadOptions options{};
        options.numOpt = 1;
        options.options = &option;
        check(
            aclrtBinaryLoadFromFile(json.c_str(), &options, &binary_),
            standard_ ? "TS standard registration (check abw_ts_package deployment)" : "TS custom registration");
        check(
            aclrtBinaryGetFunction(binary_, "AscbandwidthTs", &function_),
            standard_ ? "TS standard kernel (check abw_ts_package deployment)" : "TS custom kernel");
    }

    bool standard() const { return standard_; }

    void launch(aclrtStream stream, Args& args)
    {
        aclrtLaunchKernelAttr timeout{};
        timeout.id = ACL_RT_LAUNCH_KERNEL_ATTR_TIMEOUT;
        timeout.value.timeout = args.timeout;
        aclrtLaunchKernelCfg config{};
        config.numAttrs = 1;
        config.attrs = &timeout;
        check(
            aclrtLaunchKernelWithHostArgs(function_, 1, stream, &config, &args, sizeof(args), nullptr, 0),
            "TS aclrtLaunchKernelWithHostArgs");
    }

private:
    void loadPrimitives()
    {
        // The custom scheduler has a different library path from the built-in
        // AICPU scheduler. Load CANN's device library into this context first.
        const char* home = std::getenv("ASCEND_HOME_PATH");
        if (!home || !*home)
            throw Unsupported("TS requires ASCEND_HOME_PATH from the CANN environment");
        const auto path = fs::path(home) / "lib64/device/lib64/libasccomm_aicpu.so";
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const std::streamoff size = file.tellg();
        if (size < static_cast<std::streamoff>(sizeof(Elf64_Ehdr)) || size > UINT32_MAX)
            throw Unsupported("Cannot read the CANN AICPU library " + path.string());
        image_.resize(static_cast<size_t>(size));
        if (!file.seekg(0).read(image_.data(), size))
            throw std::runtime_error("Failed to read " + path.string());
        Elf64_Ehdr elf{};
        std::memcpy(&elf, image_.data(), sizeof(elf));
        if (std::memcmp(elf.e_ident, ELFMAG, SELFMAG) || elf.e_ident[EI_CLASS] != ELFCLASS64 ||
            elf.e_machine != EM_AARCH64 || elf.e_type != ET_DYN)
            throw Unsupported("Expected an AArch64 CANN device library at " + path.string());

        aclrtBinaryLoadOption option{};
        option.type = ACL_RT_BINARY_LOAD_OPT_CPU_KERNEL_MODE;
        option.value.cpuKernelMode = 2;
        aclrtBinaryLoadOptions options{};
        options.numOpt = 1;
        options.options = &option;
        check(
            aclrtBinaryLoadFromData(image_.data(), image_.size(), &options, &dependency_),
            "TS load CANN libasccomm_aicpu.so");
        // CANN 9.3 copies a CPU binary to the current device during function
        // enumeration. A zero capacity would skip this step. Never register
        // or launch a primitive as an AICPU kernel.
        aclrtFuncHandle unused{};
        check(aclrtBinaryEnumerateFunctions(dependency_, &unused, 1), "TS preload CANN libasccomm_aicpu.so");
    }

    bool standard_{};
    std::vector<char> image_;
    aclrtBinHandle dependency_{};
    aclrtBinHandle binary_{};
    aclrtFuncHandle function_{};
};

uint32_t sourceSeed(int rank, uint32_t epoch) { return epoch * 4 + static_cast<uint32_t>(rank) + 1; }

void checkReport(const Report& report, bool standard)
{
    if (!report.status)
        return;
    const char* stage = "asc-comm primitive";
    switch (report.status) {
        case -1:
            stage = "thread ABI";
            break;
        case -2:
            stage = "UDMA drain resources";
            break;
        case -3:
            stage = "drvGetLocalDevIDByHostDevID";
            break;
        case -4:
            stage = "RTSQ tail";
            break;
        case -5:
            stage = "RTSQ head";
            break;
        case -6:
            stage = "RTSQ timeout";
            break;
        case -7:
            stage = "kernel arguments";
            break;
        case -8:
            stage = "RTSQ base query";
            break;
        case -9:
            stage = "RTSQ mapping mismatch";
            break;
        case -10:
            stage = "RTSQ depth";
            break;
        case -11:
            stage = "RTSQ depth or indices inconsistent with HCOMM";
            break;
    }
    if (report.status == -12)
        throw Unsupported(
            "TS batch exceeds available queue resources or missing JFS context, RTSQ depth=" +
            std::to_string(report.probe.depth) + " JFS depth=" + std::to_string(report.jfsDepth) +
            ". Reduce --depth or --chunk");
    std::ostringstream message;
    message << "TS " << (standard ? "standard" : "custom") << " " << stage << " failed, rc=" << report.status
            << " HAL=" << report.driverStatus << " submitted=" << report.operations
            << " completed_groups=" << report.completions << " warmup_ops=" << report.warmOperations
            << " syncs=" << report.syncs;
    const auto& q = report.probe;
    if (q.headRc || q.tailRc || q.depthRc || q.baseRc || report.status == -9 || report.status == -11) {
        message << " phy=" << q.physical << " local=" << q.local << " stream=" << q.stream << " sq=" << q.queue
                << " head/tail/depth/base_rc=" << q.headRc << "/" << q.tailRc << "/" << q.depthRc << "/" << q.baseRc
                << " head/tail/depth=" << q.head << "/" << q.tail << "/" << q.depth
                << " HCOMM_depth=" << q.publishedDepth;
    }
    if (!standard && !report.operations && q.headRc && q.tailRc && q.depthRc && q.baseRc) {
        message << ". Check scheduler SQ visibility. After provisioning the matching abw_ts_package, "
                   "use ABW_TS_LOADER=standard (docs/zh/aicpu_ts.md)";
    }
    if (!standard && report.unsupported && !report.operations) {
        throw Unsupported(message.str() + ". Requires compatible custom scheduler or preloaded standard TS kernel");
    }
    throw std::runtime_error(message.str());
}

class TsTransfer final : public Transfer {
public:
    explicit TsTransfer(Context& ctx) : ctx_(ctx), kernel_(ctx)
    {
        validate(ctx);
        const Plan& p = ctx.plan;
        args_.version = KernelVersion;
        const char* trace = std::getenv("ABW_TS_TRACE");
        args_.trace = trace && std::strcmp(trace, "1") == 0;
        args_.bytes = p.bytes;
        args_.chunk = p.chunk;
        args_.timeout = p.timeout;
        args_.op = p.op == "read" ? Operation::Read : p.op == "write" ? Operation::Write : Operation::Copy;
        for (const auto& e : p.edges) {
            if (e.initiator == ctx.rank)
                active_ = true;
            if (e.dst == ctx.rank)
                sender_ = e.src;
        }
        if (active_) {
            check(HcclThreadAcquire(ctx.comm, COMM_ENGINE_AICPU_TS, 1, 1, &args_.thread), "TS HcclThreadAcquire");
        }
        initBuffers();
        configure();
        if (active_) {
            kernel_.load();
            report_ = allocate(sizeof(Report));
            args_.report = reinterpret_cast<uint64_t>(report_);
        }
    }

    void reconfigure() override
    {
        // The scheduler keeps the rank map, edges, operation and buffer layout fixed.
        validate(ctx_);
        configure();
    }

    void prepare(uint32_t epoch) override
    {
        args_.epoch = epoch;
        if (source_)
            fillDevice(source_, args_.bytes, sourceSeed(ctx_.rank, epoch));
        if (destination_)
            fillDevice(destination_, args_.bytes, epoch * 4 + 3);
        if (args_.warmup && warmDestination_)
            fillDevice(warmDestination_, args_.bytes, epoch * 4 + 3);
        if (!active_)
            return;
        check(aclrtMemset(report_, sizeof(Report), 0, sizeof(Report)), "TS reset report");
    }

    void launch(uint32_t rounds) override
    {
        if (!active_)
            return;
        args_.rounds = rounds;
        kernel_.launch(ctx_.stream, args_);
    }

    Details verify(uint32_t rounds) override
    {
        Details details{};
        details.note = "AICPU_TS_PRIVATE_ABI";
        if (active_) {
            Report report{};
            check(
                aclrtMemcpy(&report, sizeof(report), report_, sizeof(report), ACL_MEMCPY_DEVICE_TO_HOST),
                "TS read report");
            if (report.version != KernelVersion || report.epoch != args_.epoch)
                throw std::runtime_error("Missing or stale AICPU_TS device report");
            checkReport(report, kernel_.standard());
            if (args_.rounds != rounds || !completed(args_, report)) {
                throw std::runtime_error("Missing or inconsistent AICPU_TS completion evidence");
            }
            details.operations = report.operations;
            details.kernelNs = static_cast<double>(report.transferTicks) * 1e9 / report.frequency;
            details.note += kernel_.standard() ? " standard" : " custom";
            details.submitNs = static_cast<double>(report.submitTicks) * 1e9 / report.frequency / report.operations;
            details.note += args_.op == Operation::Copy ? " SDMA RTSQ" : " UDMA UB_CTP drain+RTSQ";
            details.note += " warmup_ops=" + std::to_string(report.warmOperations) +
                            " warmup_groups=" + std::to_string(report.warmCompletions) +
                            " groups=" + std::to_string(report.completions) + " syncs=" + std::to_string(report.syncs) +
                            " rtsq_depth=" + std::to_string(report.probe.depth) +
                            " jfs_depth=" + std::to_string(report.jfsDepth);
        }
        if (!ctx_.plan.skipVerification && args_.warmup && warmDestination_)
            checkDevice(warmDestination_, args_.bytes, sourceSeed(sender_, args_.epoch));
        if (!ctx_.plan.skipVerification && source_)
            checkDevice(source_, args_.bytes, sourceSeed(ctx_.rank, args_.epoch));
        if (!ctx_.plan.skipVerification && destination_)
            checkDevice(destination_, args_.bytes, sourceSeed(sender_, args_.epoch));
        return details;
    }

private:
    void* allocate(uint64_t bytes)
    {
        ctx_.registeredAllocations.reserve(ctx_.registeredAllocations.size() + 1);
        void* ptr = nullptr;
        check(aclrtMalloc(&ptr, bytes, ACL_MEM_MALLOC_HUGE_FIRST), "TS aclrtMalloc");
        ctx_.registeredAllocations.push_back(ptr);
        return ptr;
    }

    void configure()
    {
        const auto& p = ctx_.plan;
        args_.batch = p.mode == "batch";
        args_.depth = p.depth;
        args_.warmup = p.warmupInKernel() ? p.warmup : 0;
        args_.peerSync = args_.warmup && p.edges.size() == 2 && p.op != "copy";
        args_.warmDestination = 0;
        if (!args_.warmup)
            return;
        if (args_.op == Operation::Copy) {
            // An immediate plan may have allocated space only for the measured copy.
            if (active_ && !warmDestination_)
                warmDestination_ = static_cast<uint8_t*>(allocate(std::max(minCapacity, args_.bytes)));
            args_.warmDestination = reinterpret_cast<uint64_t>(warmDestination_);
            return;
        }
        if (args_.peerSync && !peerSyncReserved_)
            throw Unsupported("TS channel lacks warmup notifications");
        if (!cclWarmSpace_)
            throw Unsupported("TS warmup exceeds CCL buffer capacity");
        // Both local and remote warm slots immediately follow the timed destination.
        if (destination_)
            warmDestination_ = destination_ + args_.bytes;
        if (active_)
            args_.warmDestination = args_.destination + args_.bytes;
    }

    static constexpr uint64_t minCapacity = 2ULL * 1024 * 1024;
    void initBuffers()
    {
        // HcclGetHcclBuffer returns an empty range for a single-rank communicator.
        // SDMA only needs local device memory and a TS thread, never a peer channel.
        if (args_.op == Operation::Copy) {
            if (!active_)
                return;
            // Small HUGE_FIRST allocations can use normal pages on Ascend 950. Increase only the
            // allocation capacity, keeping transfer, verification and bandwidth based on args_.bytes.
            const uint64_t capacity = std::max(args_.bytes, minCapacity);
            source_ = static_cast<uint8_t*>(allocate(capacity));
            const bool warm = ctx_.plan.warmupInKernel();
            if (warm && args_.bytes > UINT64_MAX / 2)
                throw Unsupported("TS warmup buffer size overflow");
            const uint64_t dstCapacity = warm ? std::max(capacity, 2 * args_.bytes) : capacity;
            destination_ = static_cast<uint8_t*>(allocate(dstCapacity));
            if (args_.bytes <= dstCapacity / 2)
                warmDestination_ = destination_ + args_.bytes;
            args_.source = reinterpret_cast<uint64_t>(source_);
            args_.destination = reinterpret_cast<uint64_t>(destination_);
            return;
        }
        void* local = nullptr;
        uint64_t localSize = 0;
        check(HcclGetHcclBuffer(ctx_.comm, &local, &localSize), "TS HcclGetHcclBuffer");
        // One-way: each rank owns either a source or a destination. Two-way:
        // source and destination must not overlap on either rank, including reads.
        const auto flows = ctx_.plan.edges.size();
        if (!local || args_.bytes > localSize / flows)
            throw Unsupported("TS payloads exceed local CCL buffer capacity");
        const uint64_t offset = flows == 2 ? args_.bytes : 0;
        if (flows == 2 || sender_ < 0)
            source_ = static_cast<uint8_t*>(local);
        if (sender_ >= 0)
            destination_ = static_cast<uint8_t*>(local) + offset;
        // Both ranks acquire, including a passive receiver or source.
        peerSyncReserved_ = flows == 2 && (ctx_.reserveTsWarmup || ctx_.plan.warmupInKernel());
        args_.channel = channelFor(ctx_, peerSyncReserved_);
        void* remote = nullptr;
        uint64_t remoteSize = 0;
        check(HcclChannelGetHcclBuffer(ctx_.comm, args_.channel, &remote, &remoteSize), "TS HcclChannelGetHcclBuffer");
        if (!remote || args_.bytes > remoteSize / flows)
            throw Unsupported("TS payloads exceed peer CCL buffer capacity");
        const auto peer = reinterpret_cast<uint64_t>(remote);
        const bool read = args_.op == Operation::Read;
        args_.source = read ? peer : reinterpret_cast<uint64_t>(source_);
        args_.destination = read ? reinterpret_cast<uint64_t>(destination_) : peer + offset;
        cclWarmSpace_ = args_.bytes <= std::min(localSize, remoteSize) / (flows + 1);
    }

    Context& ctx_;
    Args args_{};
    Kernel kernel_;
    bool active_{};
    bool cclWarmSpace_{};
    bool peerSyncReserved_{};
    int sender_{-1};
    uint8_t* source_{};
    uint8_t* destination_{};
    uint8_t* warmDestination_{};
    void* report_{};
};
} // namespace

std::unique_ptr<Transfer> makeTs(Context& ctx) { return std::make_unique<TsTransfer>(ctx); }
} // namespace abw
