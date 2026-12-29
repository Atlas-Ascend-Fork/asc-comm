/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// Only the device calls are simulated. Workers, barriers, watchdog and result collection run as in the CLI.
#include "execution/runner.h"
#include "transfer.h"
#include <atomic>
#include <cerrno>
#include <sys/mman.h>
#include <iostream>
#include <utility>
#include <sys/wait.h>
#include <unistd.h>

namespace {
// Process-local state. Reinitializing a live session or reusing a communicator must fail.
int device = -1;
bool initialized = false, connected = false, failReset = false;
uint32_t generation = 0;
int probe, stream, event;
std::atomic<unsigned>* opened = nullptr;
unsigned rendezvous = 0;
int badDevice = -1, stalledDevice = -1;
} // namespace

aclError aclInit(const char*)
{
    if (initialized)
        return 1;
    initialized = true;
    return 0;
}
aclError aclFinalize() { return device != -1 || connected; }
aclError aclrtGetDeviceCount(uint32_t*) { return 1; }
aclError aclrtSetDevice(int32_t id)
{
    if (!initialized || device != -1)
        return 1;
    if (opened) {
        opened->fetch_or(1u << id);
        // A serial startup cannot pass this rendezvous. The runner watchdog
        // bounds the wait if a worker never enters aclrtSetDevice.
        while ((opened->load() & rendezvous) != rendezvous)
            usleep(1000);
        if (id == badDevice)
            return 1;
        if (id == stalledDevice)
            for (;;)
                pause();
    }
    device = id;
    return 0;
}
aclError aclrtResetDevice(int32_t id)
{
    if (id != device || connected || failReset)
        return 1;
    device = -1;
    return 0;
}
aclError aclrtGetDeviceInfo(uint32_t, aclrtDevAttr, int64_t*) { return 1; }
aclError aclrtGetLastError(aclrtLastErrLevel) { return 0; }
const char* aclrtGetSocName() { return "mock"; }
aclError aclrtMalloc(void** p, size_t, aclrtMemMallocPolicy)
{
    *p = &probe;
    return 0;
}
aclError aclrtFree(void*) { return connected; }
aclError aclrtCreateStream(aclrtStream* s)
{
    *s = &stream;
    return 0;
}
aclError aclrtDestroyStream(aclrtStream) { return 0; }
aclError aclrtSynchronizeStream(aclrtStream) { return 0; }
aclError aclrtCreateEventExWithFlag(aclrtEvent* e, uint32_t)
{
    *e = &event;
    return 0;
}
aclError aclrtDestroyEvent(aclrtEvent) { return 0; }
aclError aclrtRecordEvent(aclrtEvent, aclrtStream) { return 0; }
aclError aclrtEventElapsedTime(float* ms, aclrtEvent, aclrtEvent)
{
    *ms = 1;
    return 0;
}
HcclResult HcclGetRootInfo(HcclRootInfo*) { return HCCL_SUCCESS; }
HcclResult HcclCommInitRootInfo(uint32_t, const HcclRootInfo*, uint32_t, HcclComm* comm)
{
    if (connected)
        return HCCL_E_PARA;
    connected = true;
    ++generation;
    *comm = &generation;
    return HCCL_SUCCESS;
}
HcclResult HcclCommDestroy(HcclComm comm)
{
    if (!connected || comm != &generation)
        return HCCL_E_PARA;
    connected = false;
    return HCCL_SUCCESS;
}

namespace abw {
class MockTransfer final : public Transfer {
public:
    Context& ctx;
    explicit MockTransfer(Context& c) : ctx(c) {}
    ~MockTransfer() override
    {
        if (ctx.plan.mode == "cleanup")
            ctx.recordCleanup(1);
    }
    uint32_t lastEpoch = 0;
    void reconfigure() override
    {
        if (ctx.plan.mode == "error" && !ctx.rank)
            throw std::runtime_error("injected reconfiguration failure");
        if (!connected || ctx.registeredAllocations.size() != 1 || ctx.plan.depth != 4)
            throw std::runtime_error("stale resource or configuration");
    }
    void prepare(uint32_t epoch) override
    {
        if (lastEpoch && epoch <= lastEpoch)
            throw std::runtime_error("epoch reused");
        lastEpoch = epoch;
    }
    void launch(uint32_t) override {}
    Details verify(uint32_t) override
    {
        Details d;
        d.note = std::to_string(getpid());
        d.operations = generation;
        d.submitTicks = lastEpoch;
        return d;
    }
};

std::unique_ptr<Transfer> makeRuntime(Context&) { throw std::runtime_error("unexpected runtime transfer"); }
std::unique_ptr<Transfer> makeDirect(Context& ctx)
{
    if (device != ctx.plan.devices.at(ctx.rank) || !ctx.comm || !connected)
        throw std::runtime_error("stale device or communicator");
    ctx.registeredAllocations.push_back(&probe);
    if (ctx.rank == 0) {
        const auto& mode = ctx.plan.mode;
        if (mode == "error")
            throw std::runtime_error("injected failure");
        if (mode == "exit")
            _exit(42);
        if (mode == "hang")
            for (;;)
                pause();
        failReset = mode == "reset";
    }
    return std::make_unique<MockTransfer>(ctx);
}
std::unique_ptr<Transfer> makeNbi(Context& ctx) { return makeDirect(ctx); }
} // namespace abw

namespace {
using namespace abw;
Plan pair(std::vector<int> ids, std::string mode = "immediate")
{
    Plan p;
    p.key = "pair";
    p.route = Route::LoadStore;
    p.op = "write";
    p.devices = std::move(ids);
    p.edges = {{0, 0, 1, 64}, {1, 1, 0, 64}};
    p.mode = std::move(mode);
    p.samples = 1;
    p.timeout = p.mode == "hang" ? 1 : 5;
    p.disableAffinity = true;
    return p;
}

void require(bool ok, const std::string& message)
{
    if (!ok)
        throw std::runtime_error(message);
}

void testGroups()
{
    auto a = pair({6, 2});
    a.route = Route::ChannelSimd;
    a.bytes = a.chunk = 64;
    auto b = a;
    b.devices = {2, 6};
    auto c = a;
    c.depth = 4;
    c.mode = "deferred";
    auto bad = c;
    bad.mode = "error";
    const std::vector<Plan> plans{a, b, c, bad, a};
    Runner runner(plans);
    auto first = runner.execute(0);
    bool rejected = false;
    try {
        runner.execute(4);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    require(rejected, "skipped group boundary");
    auto next = runner.execute(1);
    require(first.status == "PASS" && next.status == "PASS" && runner.offset(1) == 2, "group scheduling");
    for (const auto& sample : next.samples)
        require(sample.detail.operations == 1 && sample.detail.submitTicks == 3, "stale communicator or epoch");
    auto failure = runner.execute(2);
    require(failure.status == "FAILED" && failure.samples.empty(), "reconfiguration error lost");
    auto recovered = runner.execute(3);
    require(
        recovered.status == "PASS" && recovered.samples.at(0).detail.note != first.samples.at(0).detail.note &&
            recovered.samples.at(0).detail.submitTicks == 1,
        "stale session after failed plan");
    auto reverse = runner.execute(4);
    require(reverse.status == "PASS" && reverse.samples.at(0).detail.operations == 2, "reversed communicator reused");
    Runner isolated(plans, false);
    for (size_t i = 0; i < 3; ++i)
        require(isolated.execute(i).samples.at(0).detail.operations == i + 1, "isolated mode shared resources");
}

void testStartup()
{
    auto mem = mmap(nullptr, sizeof(*opened), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    require(mem != MAP_FAILED, "shared startup probe");
    opened = new (mem) std::atomic<unsigned>{0};
    auto excluded = pair({4, 5});
    excluded.waiver = "skip";
    const std::vector<Plan> plans{pair({0, 1}), pair({1, 2}), pair({2, 3}), excluded};
    for (bool parallel : {true, false}) {
        opened->store(0);
        rendezvous = parallel ? 15 : 0;
        Runner runner(plans, true, true, parallel);
        for (size_t i = 0; i < 3; ++i) {
            require(runner.execute(i).status == "PASS", "device startup");
            require(opened->load() == (parallel ? 15u : (4u << i) - 1), "unexpected startup scope");
        }
        require(runner.execute(3).status == "WAIVED", "waiver lost");
    }
    rendezvous = 0;
    badDevice = 2;
    Runner failed(plans);
    require(failed.execute(0).status == "PASS", "future device error affected earlier pair");
    const auto error = failed.execute(1);
    require(
        error.status == "FAILED" && error.message.find("aclrtSetDevice") != std::string::npos,
        "device error not reported at first use");
    badDevice = -1;
    require(failed.execute(2).status == "PASS", "failed startup not discarded");
    auto timed = plans;
    for (auto& p : timed)
        p.timeout = 1;
    stalledDevice = 3;
    Runner timeout(timed);
    auto result = timeout.execute(0);
    require(
        result.status == "TIMEOUT" && result.message.find("pending devices: 3") != std::string::npos,
        "startup watchdog");
    require(timeout.execute(1).status == "PASS", "retry touched stalled future device");
    stalledDevice = -1;
    require(timeout.execute(2).status == "PASS", "startup recovery");
    munmap(mem, sizeof(*opened));
    opened = nullptr;
}

void testMatrix()
{
    std::vector<Plan> plans;
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j)
            if (i != j)
                plans.push_back(pair({i, j}));
    Runner runner(plans);
    std::map<int, std::string> pids;
    std::map<int, uint64_t> generations;
    for (size_t i = 0; i < plans.size(); ++i) {
        auto r = runner.execute(i);
        require(r.status == "PASS" && r.samples.size() == 2, "incomplete pair");
        for (const auto& sample : r.samples) {
            int id = plans[i].devices.at(sample.rank);
            require(pids.emplace(id, sample.detail.note).first->second == sample.detail.note, "worker changed");
            require(sample.detail.operations == ++generations[id], "unexpected communicator generation");
        }
    }
    require(pids.size() == 8, "missing device");
}

void testWorkers()
{
    auto barrier = pair({2, 6});
    barrier.route = Route::Runtime;
    barrier.op = "barrier";
    barrier.edges.clear();
    auto other = pair({6, 2});
    other.key = "other";
    const std::vector<Plan> plans{pair({6, 2}), pair({2, 3}),
                                  pair({2, 6}), other,
                                  pair({6, 2}), barrier,
                                  pair({6, 2}), pair({6, 2}, "error"),
                                  pair({6, 2}), pair({6, 2}, "exit"),
                                  pair({6, 2}), pair({6, 2}, "cleanup"),
                                  pair({6, 2}), pair({6, 2}, "hang"),
                                  pair({6, 2}), pair({6, 2}, "reset")};
    Runner runner(plans);
    size_t next = 0;
    auto run = [&](const std::string& expected = "PASS") {
        auto r = runner.execute(next++);
        require(r.status == expected, "plan " + std::to_string(next) + ": " + r.status + " " + r.message);
        if (expected != "PASS")
            require(r.samples.empty() && r.metrics.empty(), "samples leaked after failure");
        return r;
    };
    auto a = run(), b = run(), c = run();
    require(
        a.samples.at(0).detail.note == c.samples.at(1).detail.note &&
            a.samples.at(1).detail.note == b.samples.at(0).detail.note &&
            b.samples.at(0).detail.note == c.samples.at(0).detail.note,
        "device workers not reused");
    require(c.samples.at(0).detail.operations == 3 && c.samples.at(1).detail.operations == 2, "comm lifetime");
    require(run().samples.at(0).detail.operations == 1, "worker survived a testcase change");
    require(run().samples.at(0).detail.operations == 1, "worker survived reentering the first testcase");
    require(run().metrics.count("barrier_us_per_round"), "barrier baseline");
    require(run().samples.at(0).detail.operations == 1, "worker survived the barrier");
    for (auto expected : {"FAILED", "FAILED", "FAILED", "TIMEOUT"}) {
        run(expected);
        auto recovered = run();
        for (const auto& s : recovered.samples)
            require(s.detail.operations == 1, "worker survived a failed plan");
    }
    run("FAILED"); // reset error during final worker shutdown
}
} // namespace

int main()
{
    try {
        testGroups();
        testStartup();
        testMatrix();
        testWorkers();
        require(waitpid(-1, nullptr, WNOHANG) < 0 && errno == ECHILD, "child not reaped");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
