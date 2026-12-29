/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "runner.h"
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <exception>
#include <iostream>
#include <thread>
#ifdef ABW_ENABLE_CANN
#include "transfer.h"
#include <hccl/hccl_res.h>
#include <atomic>
#include <csignal>
#include <sched.h>
#include <semaphore.h>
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
struct Timings {
    bool reused = false, commReused = false;
    double device = 0, comm = 0, resources = 0, execution = 0, cleanup = 0;
};

double elapsedMs(Clock::time_point begin)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - begin).count();
}

struct Shared {
    Timings timings[MaxRanks]{};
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

// Only process-local ACL state survives a plan. The device is fixed, the rank is not.
struct DeviceSession {
    int device = -1;
    bool initialized = false, set = false;
    std::exception_ptr initError;
    void open(const Plan& plan, int id)
    {
        if (initError)
            std::rethrow_exception(initError);
        if (set) {
            if (id != device)
                throw std::logic_error("Worker device changed");
            return;
        }
        device = id;
        if (plan.route == Route::Ccu && setenv("HCCL_OP_EXPANSION_MODE", "CCU_SCHED", 1) != 0)
            throw std::runtime_error("setenv CCU_SCHED");
        check(aclInit(nullptr), "aclInit");
        initialized = true;
        check(aclrtSetDevice(device), "aclrtSetDevice");
        set = true;
        if (!plan.disableAffinity)
            bindLocalCpus(device, plan.verbose);
        void* probe = nullptr;
        check(aclrtMalloc(&probe, 1024, ACL_MEM_MALLOC_NORMAL_ONLY), "device allocation check");
        check(aclrtFree(probe), "device free check");
    }

    int close() noexcept
    {
        int rc = set ? aclrtResetDevice(device) : 0;
        int final = initialized ? aclFinalize() : 0;
        initialized = set = false;
        return rc ? rc : final;
    }
    ~DeviceSession() { close(); }
};

// A worker holds at most one live communication group. All captured state
// outlives the group, including the shared arena (reset at each dispatch).
struct CommSession {
    Plan current;
    Context ctx;
    aclrtEvent start = nullptr, end = nullptr;
    std::unique_ptr<Transfer> transfer;
    uint32_t epochBase = 0;

    CommSession(const Plan& p, int rank, Shared* s, bool reserveTsWarmup)
        : current(p),
          ctx{current,
              rank,
              nullptr,
              nullptr,
              [s, count = p.devices.size()] { barrier(s, count); },
              [s, rank, count = p.devices.size()](const void* src, void* dst, size_t bytes) {
                  if (!src || !dst || !bytes || bytes > Exchange)
                      throw std::invalid_argument("Invalid control exchange");
                  std::memcpy(s->exchange[rank], src, bytes);
                  barrier(s, count);
                  for (size_t r = 0; r < count; ++r)
                      std::memcpy(static_cast<unsigned char*>(dst) + r * bytes, s->exchange[r], bytes);
                  barrier(s, count);
              },
              {},
              0,
              reserveTsWarmup}
    {}

    void reconfigure(const Plan& p, int rank)
    {
        if (ctx.rank != rank || current.devices != p.devices || current.route != p.route || !ctx.comm)
            throw std::logic_error("Incompatible communication group");
        // The CLI limits the invocation to one million rank samples. Reserve
        // one additional epoch for each plan's optional standalone warmup.
        epochBase += current.samples + 1;
        current = p;
        transfer->reconfigure();
    }

    void open(Shared& s)
    {
        check(aclrtCreateStream(&ctx.stream), "aclrtCreateStream");
        auto begin = Clock::now();
        if (ctx.plan.path().requiresComm(ctx.plan.devices.size())) {
            s.phase[ctx.rank].store(Phase::Comm);
            if (ctx.rank == 0)
                check(HcclGetRootInfo(&s.root), "HcclGetRootInfo");
            ctx.barrier();
            check(HcclCommInitRootInfo(ctx.plan.devices.size(), &s.root, ctx.rank, &ctx.comm), "HcclCommInitRootInfo");
        }
        s.timings[ctx.rank].comm = elapsedMs(begin);
        check(aclrtCreateEventExWithFlag(&start, ACL_EVENT_TIME_LINE), "create start event");
        check(aclrtCreateEventExWithFlag(&end, ACL_EVENT_TIME_LINE), "create end event");
    }

    int close() noexcept
    {
        transfer.reset();
        auto record = [&](int rc) { ctx.recordCleanup(rc); };
        if (start)
            record(aclrtDestroyEvent(start));
        if (end)
            record(aclrtDestroyEvent(end));
        start = end = nullptr;
        const int destroy = ctx.comm ? HcclCommDestroy(ctx.comm) : 0;
        record(destroy);
        ctx.comm = nullptr;
        // If unregistering failed, leave potentially registered memory to device teardown.
        if (!destroy)
            for (auto ptr : ctx.registeredAllocations)
                record(aclrtFree(ptr));
        ctx.registeredAllocations.clear();
        if (ctx.stream)
            record(aclrtDestroyStream(ctx.stream));
        ctx.stream = nullptr;
        return ctx.cleanupError;
    }
    ~CommSession() { close(); }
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

void worker(
    const Plan& p, int rank, Shared* s, Measurement* m, DeviceSession& device, std::unique_ptr<CommSession>& comm,
    const Step& step)
{
    auto gate = [&]() { barrier(s, p.devices.size()); };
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
    // Publish failures before unwinding the communicator to unblock peers.
    try {
        auto& times = s->timings[rank];
        s->phase[rank].store(Phase::Init);
        auto begin = Clock::now();
        times.reused = device.set;
        device.open(p, p.devices.at(rank));
        if (const char* model = aclrtGetSocName())
            std::snprintf(s->models[rank], sizeof(s->models[rank]), "%s", model);
        times.device = elapsedMs(begin);
        begin = Clock::now();
        times.commReused = static_cast<bool>(comm);
        if (!comm) {
            comm = std::make_unique<CommSession>(p, rank, s, step.reserveTsWarmup);
            comm->open(*s);
            s->phase[rank].store(Phase::Resources);
            comm->transfer = select(comm->ctx);
        } else {
            s->phase[rank].store(Phase::Resources);
            comm->reconfigure(p, rank);
        }
        auto& session = *comm;
        auto& ctx = session.ctx;
        auto& transfer = session.transfer;
        times.resources = elapsedMs(begin) - times.comm;
        begin = Clock::now();
        auto sync = [&]() { check(aclrtSynchronizeStream(ctx.stream), "stream completion"); };
        const bool separateWarmup = p.warmup && !p.warmupInKernel();
        for (uint32_t i = separateWarmup ? 0 : 1; i <= p.samples; ++i) {
            s->phase[rank].store(Phase::Prepare);
            transfer->prepare(session.epochBase + i);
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
        times.execution = elapsedMs(begin);
        begin = Clock::now();
        s->phase[rank].store(Phase::Cleanup);
        if (!step.retainComm) {
            check(session.close(), "session cleanup");
            comm.reset();
        }
        times.cleanup = elapsedMs(begin);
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

struct Mapping {
    size_t size;
    void* ptr;
    explicit Mapping(size_t bytes)
        : size(bytes), ptr(mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_SHARED, -1, 0))
    {
        if (ptr == MAP_FAILED)
            throw std::runtime_error("Cannot allocate worker coordination memory");
    }
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;
    ~Mapping() { munmap(ptr, size); }
};

void collect(Result& r, const Measurement* m)
{
    const auto& p = r.plan;
    const auto count = p.devices.size();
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

// Mailboxes persist across plans. The coordinator only rewrites the plan arena
// after every participating child publishes done. Idle children block in sem_wait.
struct Mailbox {
    sem_t ready;
    std::atomic<bool> done{true};
    double initMs = 0;
    Step step{};
    int rank = -1; // negative requests device shutdown
};
static_assert(std::atomic<bool>::is_always_lock_free);

int serve(Mailbox& box, const std::vector<Plan>& plans, Shared* s, Measurement* m, const Plan* startup, int id)
{
    DeviceSession device;
    if (startup) {
        // No rank or shared plan state exists yet. Attribute an ACL error to the
        // first plan using this device, even if other devices run earlier.
        const auto begin = Clock::now();
        try {
            device.open(*startup, id);
        } catch (...) {
            device.initError = std::current_exception();
        }
        box.initMs = elapsedMs(begin);
        box.done.store(true);
    }
    std::unique_ptr<CommSession> comm;
    for (;;) {
        while (sem_wait(&box.ready) != 0)
            if (errno != EINTR)
                return 1;
        const int rank = box.rank;
        if (rank < 0) {
            int rc = comm ? comm->close() : 0;
            comm.reset();
            return device.close() || rc ? 1 : 0;
        }
        try {
            worker(plans.at(box.step.offset), rank, s, m, device, comm, box.step);
            s->phase[rank].store(Phase::Done);
        } catch (...) {
            return s->codes[rank] ? s->codes[rank] : 1;
        }
        box.done.store(true);
    }
}

bool compatible(const Plan& a, const Plan& b)
{
    // A CCU launch tag may refer to a channel from an earlier communicator.
    // Keep those launches isolated until the cache has a cross-plan contract.
    return a.key == b.key && a.samples == b.samples && a.disableAffinity == b.disableAffinity &&
           a.route != Route::Ccu && b.route != Route::Ccu && a.op != "barrier" && b.op != "barrier" &&
           b.waiver.empty() && unavailable(b).empty();
}
} // namespace

struct Runner::Workers {
    struct Child {
        pid_t pid;
        int device;
        Mailbox* box;
    };

    Mapping arena{sizeof(Shared)}, mail{MaxRanks * sizeof(Mailbox)};
    Mapping samples;
    Shared* shared = new (arena.ptr) Shared{};
    Measurement* data = static_cast<Measurement*>(samples.ptr);
    std::vector<Child> children;

    explicit Workers(size_t capacity) : samples(capacity * sizeof(Measurement)) { children.reserve(MaxRanks); }

    ~Workers()
    {
        // Emergency path for a failed plan, fork failure or coordinator exception.
        // Never signal a PID after reaping it, even if another child fails later.
        bool live = false;
        for (auto& child : children) {
            if (child.pid > 0) {
                kill(child.pid, SIGTERM);
                live = true;
            }
        }
        if (live)
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
        for (auto& child : children) {
            if (child.pid > 0) {
                kill(child.pid, SIGKILL);
                while (waitpid(child.pid, nullptr, 0) < 0 && errno == EINTR) {
                }
            }
            sem_destroy(&child.box->ready);
        }
    }

    Mailbox* acquire(int id, const std::vector<Plan>& plans, const Plan* startup = nullptr)
    {
        for (auto& child : children)
            if (child.device == id)
                return child.box;
        if (children.size() == MaxRanks)
            return nullptr;
        auto box = new (static_cast<Mailbox*>(mail.ptr) + children.size()) Mailbox{};
        if (sem_init(&box->ready, 1, 0) != 0)
            return nullptr;
        box->done.store(!startup);
        auto parent = getpid();
        std::fflush(nullptr);
        auto pid = fork();
        if (!pid) {
            if (prctl(PR_SET_PDEATHSIG, SIGKILL) != 0 || getppid() != parent || dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
                _exit(1);
            int code = serve(*box, plans, shared, data, startup, id);
            std::fflush(nullptr);
            _exit(code);
        }
        if (pid < 0) {
            sem_destroy(&box->ready);
            return nullptr;
        }
        children.push_back({pid, id, box});
        return box;
    }

    bool failed(Result& r) const
    {
        const int first = shared->failure.load();
        if (first < 0)
            return false;
        r.message = "rank " + std::to_string(first) + ": " + shared->errors[first];
        r.status = shared->codes[first] == 3 ? "UNSUPPORTED" : "FAILED";
        return true;
    }

    bool wait(Result& r, Clock::time_point deadline, bool shutdown, bool startup = false)
    {
        for (;;) {
            bool complete = true;
            for (auto& child : children) {
                if (!child.pid)
                    continue;
                int status = 0;
                auto done = waitpid(child.pid, &status, WNOHANG);
                if (!done || (done < 0 && errno == EINTR)) {
                    if (shutdown || !child.box->done.load())
                        complete = false;
                    continue;
                }
                child.pid = 0;
                if (!shutdown || done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
                    if (!failed(r)) {
                        r.status = "FAILED";
                        r.message = "device " + std::to_string(child.device) +
                                    (shutdown ? " shutdown failed" : " worker exited unexpectedly") + ", wait status " +
                                    std::to_string(status);
                    }
                    return false;
                }
            }
            if (complete)
                return !failed(r);
            auto now = Clock::now();
            if (shared->failure.load() >= 0)
                deadline = std::min(deadline, now + std::chrono::seconds(3));
            if (now >= deadline) {
                if (failed(r))
                    return false;
                r.status = "TIMEOUT";
                if (startup) {
                    r.message = "Parallel device initialization timed out, pending devices:";
                    for (const auto& child : children)
                        if (!child.box->done.load())
                            r.message += " " + std::to_string(child.device);
                    return false;
                }
                r.message = shutdown ? "Device shutdown watchdog expired" : "Plan watchdog expired";
                for (size_t rank = 0; rank < r.plan.devices.size(); ++rank)
                    r.message += ", rank " + std::to_string(rank) + " in " + phaseName(shared->phase[rank].load());
                return false;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }

    void run(Result& r, const std::vector<Plan>& plans, const Step& step, bool last, const std::vector<int>& startup)
    {
        const auto& p = r.plan;
        const auto begin = Clock::now();
        const auto deadline = begin + std::chrono::seconds(p.timeout);
        if (!startup.empty()) {
            for (int id : startup) {
                if (!acquire(id, plans, &p)) {
                    r.status = "FAILED";
                    r.message = "Cannot start device worker " + std::to_string(id);
                    return;
                }
            }
            if (!wait(r, deadline, false, true))
                return;
            if (p.verbose) {
                for (const auto& child : children)
                    std::fprintf(stderr, "Plan %u device %d init_ms=%.3f\n", p.index, child.device, child.box->initMs);
                std::fprintf(stderr, "Plan %u parallel_init_ms=%.3f\n", p.index, elapsedMs(begin));
            }
        }
        new (shared) Shared{};
        for (size_t i = 0; i < p.devices.size() * p.samples; ++i)
            new (data + i) Measurement{};
        for (size_t rank = 0; rank < p.devices.size(); ++rank) {
            shared->phase[rank].store(Phase::Start);
            auto box = acquire(p.devices[rank], plans);
            if (!box) {
                r.status = "FAILED";
                r.message = "Cannot create worker";
                return;
            }
            box->rank = static_cast<int>(rank);
            box->step = step;
            box->done.store(false);
            if (sem_post(&box->ready) != 0) {
                r.status = "FAILED";
                r.message = "Cannot dispatch plan";
                return;
            }
        }
        bool success = wait(r, deadline, false);
        for (size_t rank = 0; rank < p.devices.size(); ++rank)
            if (success || shared->phase[rank].load() == Phase::Done)
                r.plan.socNames.emplace_back(shared->models[rank]);
            else
                r.plan.socNames.emplace_back();
        if (!success)
            return;
        collect(r, data);
        const auto stop = Clock::now();
        const bool shutdown = last || r.status != "PASS";
        if (shutdown) {
            for (auto& child : children) {
                child.box->rank = -1;
                if (sem_post(&child.box->ready) != 0) {
                    r.status = "FAILED";
                    r.samples.clear();
                    r.metrics.clear();
                    r.message = "Cannot stop worker";
                    return;
                }
            }
            if (!wait(r, deadline, true)) {
                r.samples.clear();
                r.metrics.clear();
                return;
            }
        }
        if (p.verbose) {
            for (size_t rank = 0; rank < p.devices.size(); ++rank) {
                const auto& t = shared->timings[rank];
                std::fprintf(
                    stderr,
                    "Plan %u rank %zu device %d reused=%d comm_reused=%d ms: device=%.3f comm=%.3f resources=%.3f "
                    "execution=%.3f cleanup=%.3f\n",
                    p.index, rank, p.devices[rank], t.reused, t.commReused, t.device, t.comm, t.resources, t.execution,
                    t.cleanup);
            }
            std::fprintf(
                stderr, "Plan %u ms: shutdown=%.3f total=%.3f\n", p.index, shutdown ? elapsedMs(stop) : 0.0,
                elapsedMs(begin));
        }
    }
};
#else
struct Runner::Workers {};
#endif

Runner::Runner(const std::vector<Plan>& plans, bool reuse, bool reorder, bool parallelInit)
    : plans_(plans), schedule_(plans, reuse, reorder), parallelInit_(parallelInit)
{}
Runner::~Runner() = default;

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

Result Runner::execute(size_t position)
{
    if (position != next_)
        throw std::logic_error("Execution must follow the scheduled order");
    const auto& step = schedule_[position];
    const auto& plan = plans_.at(step.offset);
    ++next_;
    if (!plan.waiver.empty())
        return Result{plan, "WAIVED", plan.waiver, {}, {}};
    Result r{plan, {}, {}, {}, {}};
    auto reason = unavailable(plan);
    if (!reason.empty()) {
        r.status = "UNSUPPORTED";
        r.message = reason;
        return r;
    }
#ifdef ABW_ENABLE_CANN
    const auto count = plan.devices.size();
    if (!count || count > MaxRanks || !plan.samples || plan.samples > 10000)
        throw std::invalid_argument("Invalid worker dimensions");
    const bool last = position + 1 == plans_.size() || !compatible(plan, plans_[offset(position + 1)]);
    std::vector<int> startup;
    if (!workers_) {
        workers_ = std::make_unique<Workers>(MaxRanks * plan.samples);
        if (parallelInit_ && !last) {
            startup = plan.devices;
            for (size_t i = position + 1; i < plans_.size(); ++i) {
                const auto& next = plans_[offset(i)];
                if (!compatible(plan, next) || next.timeout != plan.timeout)
                    break;
                for (int id : next.devices)
                    if (std::find(startup.begin(), startup.end(), id) == startup.end())
                        startup.push_back(id);
                if (startup.size() >= MaxRanks)
                    break;
            }
            // The first plan already starts its own ranks concurrently.
            if (startup.size() == count || startup.size() > MaxRanks)
                startup.clear();
        }
    }
    workers_->run(r, plans_, step, last, startup);
    // Do not repeatedly pre-open a faulty device on subsequent keep-going plans.
    if (!startup.empty() && r.status != "PASS")
        parallelInit_ = false;
    if (last || r.status != "PASS")
        workers_.reset();
#else
    (void)parallelInit_;
    r.status = "UNSUPPORTED";
    r.message = "No CANN backend";
#endif
    return r;
}
} // namespace abw
