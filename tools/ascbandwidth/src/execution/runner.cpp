/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "result.h"
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <thread>
#ifdef ABW_ENABLE_CANN
#include "transfer.h"
#include <hccl/hccl_res.h>
#include <atomic>
#include <csignal>
#include <sched.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <unistd.h>
#ifdef ABW_ENABLE_AICPU_TS
#include "aicpu_ts/aicpu_ts.h"
#endif
#endif

namespace abw {
#ifdef ABW_ENABLE_CANN
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t MaxRanks = 16;
constexpr size_t Exchange = 1024;
struct Measurement {
    double elapsed, host, submit, latency, enqueue, kernel;
    uint64_t operations, submitTicks;
    bool verified;
    char note[384];
};

enum class Phase : unsigned { Start, Init, Comm, Resources, Prepare, Gate, Enqueue, Sync, Join, Verify, Cleanup, Done };
const char* phaseName(Phase phase)
{
    constexpr const char* names[] = {"start",  "ACL init",    "HCCL init", "resources", "prepare", "barrier",
                                     "launch", "stream sync", "join",      "verify",    "cleanup", "done"};
    return names[static_cast<unsigned>(phase)];
}
static_assert(std::atomic<Phase>::is_always_lock_free);
struct Shared {
    std::atomic<unsigned> arrived{0}, generation{0};
    std::atomic<int> failure{-1};
    std::atomic<Phase> phase[MaxRanks]{};
    char errors[MaxRanks][512]{};
    char models[MaxRanks][80]{};
    int codes[MaxRanks]{};
    HcclRootInfo root{};
    unsigned char exchange[MaxRanks][Exchange]{};
};
static_assert(std::atomic<unsigned>::is_always_lock_free && std::atomic<int>::is_always_lock_free);

void barrier(Shared* s, unsigned count)
{
    auto gen = s->generation.load();
    if (s->arrived.fetch_add(1) + 1 == count) {
        s->arrived.store(0);
        s->generation.fetch_add(1);
    } else {
        while (s->generation.load() == gen) {
            if (s->failure.load() != -1)
                throw std::runtime_error("peer failed");
            std::this_thread::yield();
        }
    }
}

void bindLocalCpus(int device, bool verbose)
{
    int64_t node = -1;
    cpu_set_t allowed, local;
    CPU_ZERO(&local);
    const auto status = aclrtGetDeviceInfo(device, ACL_DEV_ATTR_HOST_NUMA_ID, &node);
    // The optional NUMA query may leave a thread-local error. Consume only its
    // own failure here, before any allocation, stream or kernel operation.
    if (status != ACL_SUCCESS) {
        const auto pending = aclrtGetLastError(ACL_RT_THREAD_LEVEL);
        if (pending != ACL_SUCCESS && pending != status)
            check(pending, "device initialization");
        if (verbose)
            std::cerr << "NUMA query unavailable (" << status << "), CPU affinity unchanged\n";
        return;
    }
    if (node >= 0 && sched_getaffinity(0, sizeof(allowed), &allowed) == 0) {
        auto root = "/sys/devices/system/node/node" + std::to_string(node) + "/cpu";
        for (int i = 0; i < CPU_SETSIZE; ++i)
            if (CPU_ISSET(i, &allowed) && access((root + std::to_string(i)).c_str(), F_OK) == 0)
                CPU_SET(i, &local);
        if (CPU_COUNT(&local) && sched_setaffinity(0, sizeof(local), &local) == 0) {
            if (verbose)
                std::cerr << "Device " << device << " CPU affinity: NUMA " << node << '\n';
            return;
        }
    }
    if (verbose)
        std::cerr << "Device " << device << " CPU affinity unchanged\n";
}

struct Session {
    Context& ctx;
    bool initialized = false, set = false;
    aclrtEvent start = nullptr, end = nullptr;
    explicit Session(Context& context) : ctx(context) {}
    void open(Shared& s)
    {
        if (ctx.plan.route == Route::Ccu) {
            if (setenv("HCCL_OP_EXPANSION_MODE", "CCU_SCHED", 1) != 0)
                throw std::runtime_error("setenv CCU_SCHED");
        }
        s.phase[ctx.rank].store(Phase::Init);
        check(aclInit(nullptr), "aclInit");
        initialized = true;
        check(aclrtSetDevice(ctx.plan.devices.at(ctx.rank)), "aclrtSetDevice");
        set = true;
        {
            if (!ctx.plan.disableAffinity)
                bindLocalCpus(ctx.plan.devices.at(ctx.rank), ctx.plan.verbose);
            void* probe = nullptr;
            check(aclrtMalloc(&probe, 1024, ACL_MEM_MALLOC_NORMAL_ONLY), "device allocation check");
            check(aclrtFree(probe), "device free check");
        }
        if (const char* model = aclrtGetSocName())
            std::snprintf(s.models[ctx.rank], sizeof(s.models[ctx.rank]), "%s", model);
        check(aclrtCreateStream(&ctx.stream), "aclrtCreateStream");
        if (ctx.plan.path().requiresComm(ctx.plan.devices.size())) {
            s.phase[ctx.rank].store(Phase::Comm);
            if (ctx.rank == 0)
                check(HcclGetRootInfo(&s.root), "HcclGetRootInfo");
            ctx.barrier();
            check(HcclCommInitRootInfo(ctx.plan.devices.size(), &s.root, ctx.rank, &ctx.comm), "HcclCommInitRootInfo");
        }
        check(aclrtCreateEventExWithFlag(&start, ACL_EVENT_TIME_LINE), "create start event");
        check(aclrtCreateEventExWithFlag(&end, ACL_EVENT_TIME_LINE), "create end event");
    }

    int close() noexcept
    {
        int err = 0;
        auto record = [&](int rc) {
            if (!err)
                err = rc;
        };
        if (start)
            record(aclrtDestroyEvent(start));
        if (end)
            record(aclrtDestroyEvent(end));
        start = end = nullptr;
        if (ctx.comm)
            record(HcclCommDestroy(ctx.comm));
        ctx.comm = nullptr;
        for (auto ptr : ctx.registeredAllocations)
            record(aclrtFree(ptr));
        ctx.registeredAllocations.clear();
        if (ctx.stream)
            record(aclrtDestroyStream(ctx.stream));
        ctx.stream = nullptr;
        if (set)
            record(aclrtResetDevice(ctx.plan.devices[ctx.rank]));
        set = false;
        if (initialized)
            record(aclFinalize());
        initialized = false;
        return err;
    }
    ~Session() { close(); }
};

std::unique_ptr<Transfer> select(Context& ctx)
{
    const auto& engine = ctx.plan.path().engine;
    if (engine == Engine::Runtime)
        return makeRuntime(ctx);
#ifdef ABW_ENABLE_DIRECT
    if (ctx.plan.path().api == Api::Direct)
        return makeDirect(ctx);
#endif
#ifdef ABW_ENABLE_NBI
    if (ctx.plan.path().api == Api::Channel || ctx.plan.path().api == Api::WorkQueue)
        return makeNbi(ctx);
#endif
#ifdef ABW_ENABLE_CCU
    if (engine == Engine::Ccu)
        return makeCcu(ctx);
#endif
#ifdef ABW_ENABLE_AICPU_TS
    if (engine == Engine::AicpuTs)
        return makeTs(ctx);
#endif
    throw Unsupported("Backend not compiled: " + name(engine));
}

void publishFailure(Shared* s, int rank, const char* error, int code)
{
    std::snprintf(s->errors[rank], sizeof(s->errors[rank]), "%s", error);
    s->codes[rank] = code;
    int empty = -1;
    s->failure.compare_exchange_strong(empty, rank);
}

void worker(const Plan& p, int rank, Shared* s, Measurement* m)
{
    const auto count = p.devices.size();
    auto gate = [&]() { barrier(s, count); };
    auto gather = [&](const void* src, void* dst, size_t bytes) {
        if (!src || !dst || !bytes || bytes > Exchange)
            throw std::invalid_argument("Invalid control exchange");
        std::memcpy(s->exchange[rank], src, bytes);
        gate();
        for (size_t r = 0; r < count; ++r)
            std::memcpy(static_cast<unsigned char*>(dst) + r * bytes, s->exchange[r], bytes);
        gate();
    };
    if (p.op == "barrier") {
        // The control baseline runs in the same forked ranks without starting ACL or HCCL.
        for (uint32_t i = p.warmup ? 0 : 1; i <= p.samples; ++i) {
            const uint32_t rounds = i ? p.rounds : p.warmup;
            gate();
            const auto start = Clock::now();
            for (uint32_t j = 0; j < rounds; ++j)
                gate();
            const auto end = Clock::now();
            if (!rank && i) {
                auto& sample = m[i - 1];
                sample.host = std::chrono::duration<double, std::nano>(end - start).count();
                sample.operations = rounds;
                sample.verified = true;
            }
            gate();
        }
        return;
    }
    Context ctx{p, rank, nullptr, nullptr, gate, gather, {}};
    Session session(ctx);
    // Publish a failure before destroying a communicator. Otherwise a failed
    // participant could block in cleanup while its peers wait at a barrier.
    std::unique_ptr<Transfer> transfer;
    try {
        session.open(*s);
        s->phase[rank].store(Phase::Resources);
        transfer = select(ctx);
        auto sync = [&]() { check(aclrtSynchronizeStream(ctx.stream), "stream completion"); };
        const bool separateWarmup = p.warmup && !p.warmupInKernel();
        for (uint32_t i = separateWarmup ? 0 : 1; i <= p.samples; ++i) {
            s->phase[rank].store(Phase::Prepare);
            transfer->prepare(i);
            sync();
            s->phase[rank].store(Phase::Gate);
            gate(); // all ready
            const auto t0 = Clock::now();
            gate(); // release
            const auto rounds = i ? p.rounds : p.warmup;
            s->phase[rank].store(Phase::Enqueue, std::memory_order_relaxed);
            check(aclrtRecordEvent(session.start, ctx.stream), "record start");
            transfer->launch(rounds);
            check(aclrtRecordEvent(session.end, ctx.stream), "record end");
            s->phase[rank].store(Phase::Sync, std::memory_order_relaxed);
            sync();
            s->phase[rank].store(Phase::Join, std::memory_order_relaxed);
            transfer->joinBackground();
            gate(); // all timed work completed
            const auto t1 = Clock::now();
            float ms = 0;
            check(aclrtEventElapsedTime(&ms, session.start, session.end), "aclrtEventElapsedTime");
            s->phase[rank].store(Phase::Verify);
            const auto d = transfer->verify(rounds);
            if (!d.verified && !i)
                throw std::runtime_error("Warmup not verified: " + d.note);
            if (i) {
                auto& sample = m[rank * p.samples + i - 1];
                sample.elapsed = static_cast<double>(ms) * 1e6;
                sample.host = std::chrono::duration<double, std::nano>(t1 - t0).count();
                sample.submit = d.submitNs;
                sample.latency = d.latencyNs;
                sample.enqueue = d.enqueueNs;
                sample.kernel = d.kernelNs;
                sample.operations = d.operations;
                sample.submitTicks = d.submitTicks;
                sample.verified = d.verified;
                std::snprintf(sample.note, sizeof(sample.note), "%s", d.note.c_str());
            }
            gate(); // no rank can reuse buffers before peer verification
        }
        s->phase[rank].store(Phase::Cleanup);
        transfer.reset();
        check(session.close(), "session cleanup");
    } catch (const Unsupported& e) {
        publishFailure(s, rank, e.what(), 3);
        throw;
    } catch (const std::exception& e) {
        publishFailure(s, rank, e.what(), 1);
        throw;
    } catch (...) {
        publishFailure(s, rank, "unhandled device exception", 1);
        throw;
    }
}

void runChild(const Plan& p, int rank, Shared* s, Measurement* m)
{
    int code = 0;
    try {
        worker(p, rank, s, m);
        s->phase[rank].store(Phase::Done);
    } catch (...) {
        code = s->codes[rank] ? s->codes[rank] : 1;
    }
    std::fflush(nullptr);
    _exit(code);
}

struct Mapping {
    size_t size;
    void* ptr;
    explicit Mapping(size_t bytes)
        : size(bytes), ptr(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_SHARED, -1, 0))
    {
        if (ptr == MAP_FAILED)
            throw std::runtime_error("Cannot allocate worker coordination memory");
    }
    ~Mapping() { munmap(ptr, size); }
};

void runRanks(Result& r)
{
    const auto& p = r.plan;
    const size_t count = p.devices.size();
    if (!count || count > MaxRanks || !p.samples || p.samples > 10000)
        throw std::invalid_argument("Invalid worker dimensions");
    const auto total = count * p.samples;
    Mapping control(sizeof(Shared)), sampleMem(total * sizeof(Measurement));
    auto s = new (control.ptr) Shared{};
    for (size_t r = 0; r < count; ++r)
        s->phase[r].store(Phase::Start);
    auto m = static_cast<Measurement*>(sampleMem.ptr);
    for (size_t i = 0; i < total; ++i)
        new (m + i) Measurement{};
    const auto deadline = Clock::now() + std::chrono::seconds(p.timeout);
    std::vector<pid_t> workers;
    workers.reserve(count);
    auto parent = getpid();
    std::fflush(nullptr);
    for (size_t i = 0; i < count; ++i) {
        auto pid = fork();
        if (!pid) {
            if (prctl(PR_SET_PDEATHSIG, SIGTERM) != 0 || getppid() != parent)
                _exit(1);
            // CANN diagnostics must not corrupt machine-readable output.
            if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
                _exit(1);
            runChild(p, static_cast<int>(i), s, m);
        }
        if (pid < 0) {
            r.status = "FAILED";
            r.message = "fork failed";
            break;
        }
        workers.push_back(pid);
    }
    size_t alive = workers.size();
    auto cleanupLimit = deadline;
    while (alive && r.status.empty()) {
        const int failing = s->failure.load();
        if (failing >= 0) {
            cleanupLimit = std::min(cleanupLimit, Clock::now() + std::chrono::seconds(3));
            if (Clock::now() >= cleanupLimit) {
                r.message = "rank " + std::to_string(failing) + ": " + s->errors[failing];
                r.status = s->codes[failing] == 3 ? "UNSUPPORTED" : "FAILED";
                break;
            }
        }
        for (size_t i = 0; i < workers.size(); ++i) {
            if (!workers[i])
                continue;
            int status = 0;
            auto done = waitpid(workers[i], &status, WNOHANG);
            if (!done || (done < 0 && errno == EINTR))
                continue;
            workers[i] = 0;
            --alive;
            if (done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
                const int first = s->failure.load();
                if (first >= 0) {
                    r.message = "rank " + std::to_string(first) + ": " + s->errors[first];
                    r.status = s->codes[first] == 3 ? "UNSUPPORTED" : "FAILED";
                } else {
                    r.status = "FAILED";
                    r.message =
                        "rank " + std::to_string(i) + " exited unexpectedly, wait status " + std::to_string(status);
                }
                break;
            }
        }
        if (!alive || !r.status.empty())
            break;
        if (failing < 0 && Clock::now() >= deadline) {
            r.status = "TIMEOUT";
            r.message = "Plan watchdog expired";
            for (size_t rank = 0; rank < count; ++rank)
                r.message += ", rank " + std::to_string(rank) + " in " + phaseName(s->phase[rank].load());
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (alive) {
        // Only our still-unreaped children can be terminated here.
        for (pid_t pid : workers)
            if (pid > 0)
                kill(pid, SIGTERM);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        for (pid_t pid : workers)
            if (pid > 0) {
                if (waitpid(pid, nullptr, WNOHANG) == 0)
                    kill(pid, SIGKILL);
                while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
                }
            }
    }
    for (size_t i = 0; i < count; ++i)
        r.plan.socNames.emplace_back(s->models[i]);
    if (!r.status.empty())
        return;
    r.status = "PASS";
    for (uint32_t j = 0; j < p.samples; ++j) {
        for (size_t rank = 0; rank < count; ++rank) {
            const auto& row = m[rank * p.samples + j];
            if (p.op == "barrier" && rank)
                continue;
            if (!row.verified) {
                r.status = "UNVERIFIED";
                r.message = row.note;
            }
            if (!p.volume(rank) && p.op != "event" && p.op != "barrier")
                continue;
            r.samples.push_back(
                {j,
                 static_cast<int>(rank),
                 p.volume(rank) * p.rounds,
                 row.elapsed,
                 m[j].host,
                 {row.submit, row.latency, row.operations, row.note, row.verified, row.enqueue, row.kernel,
                  row.submitTicks}});
        }
    }
    summarize(r);
}
} // namespace
#endif

// Keep the coordinator free of runtime state before forking the rank workers.
std::vector<int> visibleDevices(unsigned timeout)
{
    std::vector<int> devices;
#ifdef ABW_ENABLE_CANN
    std::fflush(nullptr);
    const pid_t child = fork();
    if (child < 0)
        throw std::runtime_error("Cannot launch device discovery");
    if (!child) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (!std::freopen("/dev/null", "w", stdout))
            _exit(255);
        uint32_t count = 0;
        if (aclInit(nullptr) != ACL_SUCCESS)
            _exit(255);
        auto rc = aclrtGetDeviceCount(&count);
        if (aclFinalize() != ACL_SUCCESS || rc != ACL_SUCCESS)
            _exit(255);
        _exit(count > MaxRanks ? 254 : static_cast<int>(count));
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeout);
    int status = 0;
    while (true) {
        auto done = waitpid(child, &status, WNOHANG);
        if (done == child)
            break;
        if (done < 0 && errno != EINTR)
            throw std::runtime_error("Device discovery wait failed");
        if (std::chrono::steady_clock::now() >= deadline) {
            kill(child, SIGKILL);
            while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
            }
            throw std::runtime_error("Device discovery timed out");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) == 255)
        throw std::runtime_error("CANN device discovery failed");
    if (WEXITSTATUS(status) > static_cast<int>(MaxRanks))
        throw std::invalid_argument("Select at most 16 devices using --devices");
    for (int i = 0; i < WEXITSTATUS(status); ++i)
        devices.push_back(i);
#else
    (void)timeout;
#endif
    return devices;
}

Result execute(const Plan& plan)
{
    Result r{plan, {}, {}, {}, {}};
    auto reason = unavailable(plan);
    if (!reason.empty()) {
        r.status = "UNSUPPORTED";
        r.message = reason;
        return r;
    }
#ifdef ABW_ENABLE_CANN
    runRanks(r);
#else
    r.status = "UNSUPPORTED";
    r.message = "No CANN backend";
#endif
    return r;
}
} // namespace abw
