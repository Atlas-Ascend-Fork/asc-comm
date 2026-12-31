/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <future>
#include <thread>
#include "ccu_launch_profiling.h"
#include "profiling/aprof_pub.h"
#include "runtime/rt_external_base.h"

extern "C" {
bool DsoAttachSubscriber(ProfCommandHandle subscriber);
uint64_t DsoDataSession(uint32_t device);
void DsoDataReport(uint32_t device, uint64_t session);
void FakeDeviceCommand(uint32_t type, uint64_t mask, uint32_t device);
void FakeFailType(uint32_t type, uint32_t count);
void FakeBlockReport(bool block);
void FakeNestedStop();
void FakeStopDuringType();
bool DsoActive();
bool FakeWaitForReport();
void FakeProfApiSetRegisterCallbackResult(int32_t result);
void FakeProfApiClearEvents();
size_t FakeProfApiEventCount();
const char* FakeProfApiEvent(size_t index);
uint32_t FakeProfApiEventType(size_t index);
uint32_t FakeProfApiTask(size_t index);
uint32_t FakeProfApiStream(size_t index);
void FakeRuntimeSetLastTask(uint32_t task, uint32_t stream);
}

namespace {
namespace launch = ccu::runtime::profiling;

void Start(uint32_t device = UINT32_MAX, uint64_t mask = PROF_TASK_TIME_L1_MASK)
{
    FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_START, mask, device);
}

void Stop(uint32_t device = UINT32_MAX) { FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0, device); }

void ReportLaunchTask(uint32_t device, uint64_t session, uint32_t task)
{
    launch::LaunchContext ctx{};
    ctx.device = device;
    ctx.session = session;
    ctx.submitted = true;
    ctx.submitThreadId = 1U;
    ctx.kernelName = "B";
    ctx.kernelNameLength = 1;
    ctx.beginTime = 1;
    ctx.endTime = 2;
    FakeRuntimeSetLastTask(task, 2);
    ctx.captureTask(0U, 0U, 0U);
    launch::reportLaunchAfterSubmit(ctx);
}

void ReportLaunch(uint32_t device, uint64_t session) { ReportLaunchTask(device, session, 22); }

size_t Count(const char* name, uint32_t type = UINT32_MAX)
{
    size_t count = 0;
    for (size_t i = 0; i < FakeProfApiEventCount(); ++i) {
        if (std::strcmp(FakeProfApiEvent(i), name) == 0 && (type == UINT32_MAX || FakeProfApiEventType(i) == type)) {
            ++count;
        }
    }
    return count;
}

enum class Order { DataFirst, LaunchFirst, Concurrent };

void CheckOrder(Order order, bool failOnce)
{
    if (order == Order::Concurrent) {
        std::thread data(DsoDataSession, 0);
        std::thread runtime(launch::currentSession, 0);
        data.join();
        runtime.join();
    } else if (order == Order::LaunchFirst) {
        launch::currentSession(0);
        DsoDataSession(0);
    } else {
        DsoDataSession(0);
        launch::currentSession(0);
    }
    FakeFailType(14, failOnce ? 1 : 0);
    Start(0);
    const auto a = DsoDataSession(0);
    const auto b = launch::currentSession(0);
    ASSERT_NE(a, 0U);
    ASSERT_EQ(a, b);
    EXPECT_EQ(Count("register_callback"), 1U);
    EXPECT_EQ(Count("register_type", 14), failOnce ? 2U : 1U);
    std::thread data([a] {
        for (int i = 0; i < 100; ++i) {
            DsoDataReport(0, a);
        }
    });
    std::thread runtime([b] {
        for (int i = 0; i < 100; ++i) {
            ReportLaunch(0, b);
        }
    });
    data.join();
    runtime.join();
    EXPECT_EQ(Count("report_api"), 300U);
    EXPECT_EQ(Count("report_additional", 14), 200U);
    unsigned first = 0;
    unsigned second = 0;
    for (size_t i = 0; i < FakeProfApiEventCount(); ++i) {
        first += FakeProfApiTask(i) == 11 && FakeProfApiStream(i) == 1;
        second += FakeProfApiTask(i) == 22 && FakeProfApiStream(i) == 2;
    }
    EXPECT_EQ(first, 100U);
    EXPECT_EQ(second, 100U);
}

void CheckDevices()
{
    DsoDataSession(0);
    Start(0);
    const auto saved = DsoDataSession(0);
    ASSERT_NE(saved, 0U);
    EXPECT_EQ(launch::currentSession(0), saved);
    EXPECT_EQ(launch::currentSession(1), 0U);
    Start(1);
    const auto other = launch::currentSession(1);
    ASSERT_NE(other, 0U);
    EXPECT_EQ(launch::currentSession(0), saved);
    Stop(1);
    EXPECT_EQ(DsoDataSession(1), 0U);
    EXPECT_EQ(launch::currentSession(1), 0U);
    EXPECT_EQ(DsoDataSession(0), saved);
    EXPECT_EQ(launch::currentSession(0), saved);
    DsoDataReport(0, saved);
    ReportLaunch(0, saved);
    EXPECT_EQ(Count("report_additional", 14), 2U);
    Start(1);
    EXPECT_NE(launch::currentSession(1), other);
    EXPECT_EQ(Count("register_type", 14), 1U);
    Start(0, 0);
    EXPECT_EQ(DsoDataSession(0), 0U);
    EXPECT_EQ(launch::currentSession(0), 0U);
    EXPECT_NE(launch::currentSession(1), 0U);
    Stop();
    Start();
    FakeProfApiClearEvents();
    DsoDataReport(0, saved);
    ReportLaunch(1, other);
    EXPECT_EQ(FakeProfApiEventCount(), 0U);
}

void CheckFailure()
{
    FakeProfApiSetRegisterCallbackResult(-1);
    EXPECT_EQ(DsoDataSession(0), 0U);
    FakeProfApiSetRegisterCallbackResult(0);
    launch::currentSession(0);
    Start(0);
    ASSERT_NE(DsoDataSession(0), 0U);
    EXPECT_EQ(Count("register_callback"), 2U);
    Stop();
    for (uint32_t type : {15U, 16U, 0U}) {
        FakeProfApiClearEvents();
        FakeFailType(type, 10);
        Start();
        EXPECT_EQ(DsoDataSession(0), 0U);
        const auto session = launch::currentSession(0);
        ASSERT_NE(session, 0U);
        ReportLaunch(0, session);
        EXPECT_EQ(Count("report_additional", 14), 1U);
        FakeFailType(type, 0);
        EXPECT_EQ(DsoDataSession(0), session);
        Stop();
    }
}

void CheckStop(bool dataPlane)
{
    DsoDataSession(0);
    launch::currentSession(0);
    Start();
    const auto session = DsoDataSession(0);
    ASSERT_NE(session, 0U);
    FakeBlockReport(true);
    std::thread reporter(dataPlane ? DsoDataReport : ReportLaunch, 0, session);
    EXPECT_TRUE(FakeWaitForReport());
    std::atomic<bool> stopped{false};
    std::thread stop([&] {
        Stop(0);
        stopped.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (launch::currentSession(0) && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    EXPECT_EQ(launch::currentSession(0), 0U);
    EXPECT_FALSE(stopped.load());
    std::atomic<bool> restarted{false};
    std::thread other([&] {
        Stop(1);
        Start(1);
        restarted.store(true);
    });
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!restarted.load() && std::chrono::steady_clock::now() < limit) {
        std::this_thread::yield();
    }
    EXPECT_TRUE(restarted.load());
    EXPECT_NE(DsoDataSession(1), 0U);
    ReportLaunch(1, launch::currentSession(1));
    FakeBlockReport(false);
    other.join();
    reporter.join();
    stop.join();
    EXPECT_TRUE(stopped.load());
    EXPECT_EQ(Count("report_additional", 14), 2U);
    FakeProfApiClearEvents();
    DsoDataReport(0, session);
    ReportLaunch(0, session);
    EXPECT_EQ(FakeProfApiEventCount(), 0U);
}

// Each case needs a fresh process: the production singleton and callback
// registration intentionally survive for the entire lifetime of a process.
void RunIsolated(void (*scenario)())
{
    ASSERT_EXIT(
        {
            scenario();
            std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
        },
        ::testing::ExitedWithCode(0), "");
}

TEST(MixedProfiling, NestedLaunchScopes)
{
    RunIsolated([] {
        launch::DeviceCapture outer;
        {
            launch::DeviceCapture inner;
            launch::DeviceCapture::record(1);
            EXPECT_EQ(inner.device(), 1U);
        }
        launch::DeviceCapture::record(0);
        EXPECT_EQ(outer.device(), 0U);
        DsoDataSession(0);
        Start(0);
        int stream = 0;
        int other = 0;
        launch::LaunchScope first(0, &stream, "first", 5, 0, 2);
        {
            launch::LaunchScope disabled(1, &stream, "second", 6, 1, 2);
            EXPECT_EQ(launch::LaunchScope::take(0, &stream), nullptr);
        }
        EXPECT_EQ(launch::LaunchScope::take(0, &other), nullptr);
        EXPECT_EQ(launch::LaunchScope::take(1, &stream), nullptr);
        auto* profile = launch::LaunchScope::take(0, &stream);
        ASSERT_NE(profile, nullptr);
        EXPECT_EQ(launch::LaunchScope::take(0, &stream), nullptr);
        profile->beginSubmission();
        profile->finishSubmission();
        Stop(0);
        Start(0);
        first.report();
        EXPECT_EQ(Count("report_api"), 0U);
    });
}

TEST(MixedProfiling, ConcurrentLaunchScopes)
{
    RunIsolated([] {
        DsoDataSession(0);
        Start();
        int stream = 0;
        std::atomic<unsigned> ready{0};
        auto submit = [&](uint32_t device) {
            launch::LaunchScope scope(device, &stream, "kernel", 6, device, 2);
            ++ready;
            while (ready.load() != 2)
                std::this_thread::yield();
            auto* profile = launch::LaunchScope::take(device, &stream);
            ASSERT_NE(profile, nullptr);
            std::thread worker([&] {
                profile->beginSubmission();
                FakeRuntimeSetLastTask(10 + device, 20 + device);
                profile->finishSubmission();
                profile->captureTask(0U, 0U, 0U);
            });
            worker.join();
            scope.report();
        };
        std::thread first(submit, 0);
        std::thread second(submit, 1);
        first.join();
        second.join();
        EXPECT_EQ(Count("report_additional", 14), 2U);
    });
}

TEST(MixedProfiling, LateAttachDuringLaunchReplaysOnlyStart)
{
    RunIsolated([] {
        static std::atomic<unsigned> commands{0};
        const auto subscriber = [](uint32_t type, void* data, uint32_t length) -> int32_t {
            if (type != RT_PROF_CTRL_SWITCH || !data || length < sizeof(rtProfCommandHandle_t)) {
                ADD_FAILURE() << "Invalid profiling command";
                return 1;
            }
            const auto& cmd = *static_cast<const rtProfCommandHandle_t*>(data);
            EXPECT_EQ(cmd.devNums, 1U);
            EXPECT_EQ(cmd.devIdList[0], 0U);
            const bool first = commands.fetch_add(1) == 0;
            EXPECT_EQ(cmd.type, first ? PROF_COMMANDHANDLE_TYPE_START : PROF_COMMANDHANDLE_TYPE_STOP);
            EXPECT_EQ(cmd.profSwitch, first ? static_cast<uint64_t>(PROF_TASK_TIME_L1_MASK) : 0U);
            return 0;
        };

        launch::currentSession(0);
        Start(0);
        const auto session = launch::currentSession(0);
        ASSERT_NE(session, 0U);
        ReportLaunchTask(0, session, 21);
        ASSERT_EQ(Count("report_api", MSPROF_REPORT_NODE_LAUNCH_TYPE), 1U);
        ASSERT_EQ(Count("report_additional", 14), 1U);

        // Block the second Node before the fake records it. Bound the wait for
        // attach so we can release the reporter even if attach waits for it.
        FakeBlockReport(true);
        std::thread reporter(ReportLaunchTask, 0, session, 22);
        const bool entered = FakeWaitForReport();
        auto attach = std::async(std::launch::async, DsoAttachSubscriber, subscriber);
        const bool ready = attach.wait_for(std::chrono::seconds(3)) == std::future_status::ready;
        if (entered && ready) {
            EXPECT_EQ(commands.load(), 1U);
            EXPECT_EQ(Count("report_api", MSPROF_REPORT_NODE_LAUNCH_TYPE), 1U);
            EXPECT_EQ(Count("report_additional", 14), 1U);
        }
        FakeBlockReport(false);
        reporter.join();
        ASSERT_TRUE(attach.get());
        ASSERT_TRUE(entered);
        ASSERT_TRUE(ready);
        EXPECT_EQ(launch::currentSession(0), session);
        EXPECT_EQ(Count("register_callback"), 1U);
        EXPECT_EQ(Count("register_type", 14), 1U);
        EXPECT_EQ(Count("report_api", MSPROF_REPORT_NODE_LAUNCH_TYPE), 2U);
        EXPECT_EQ(Count("report_additional", 14), 2U);
        uint32_t expectedTask = 21;
        for (size_t i = 0; i < FakeProfApiEventCount(); ++i) {
            if (std::strcmp(FakeProfApiEvent(i), "report_additional") == 0 && FakeProfApiEventType(i) == 14) {
                EXPECT_EQ(FakeProfApiTask(i), expectedTask);
                ++expectedTask;
            }
        }
        Stop(0);
        EXPECT_EQ(launch::currentSession(0), 0U);
        ReportLaunchTask(0, session, 23);
        EXPECT_EQ(Count("report_api", MSPROF_REPORT_NODE_LAUNCH_TYPE), 2U);
        EXPECT_EQ(Count("report_additional", 14), 2U);
        EXPECT_EQ(commands.load(), 2U);
    });
}

TEST(MixedProfiling, StopDuringTypeRegistration)
{
    RunIsolated([] {
        DsoDataSession(0);
        launch::currentSession(0);
        FakeStopDuringType();
        Start(0);
        EXPECT_FALSE(DsoActive());
        EXPECT_EQ(launch::currentSession(0), 0U);
        Start(0);
        EXPECT_NE(DsoDataSession(0), 0U);
        EXPECT_EQ(Count("register_type", 14), 2U);
    });
}

TEST(MixedProfiling, NestedStopAndFinalize)
{
    RunIsolated([] {
        DsoDataSession(0);
        launch::currentSession(0);
        for (auto report : {DsoDataReport, ReportLaunch}) {
            Start();
            FakeNestedStop();
            report(0, DsoDataSession(0));
            EXPECT_EQ(DsoDataSession(0), 0U);
            EXPECT_NE(launch::currentSession(1), 0U);
            FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_FINALIZE, 0, 0);
            EXPECT_EQ(launch::currentSession(1), 0U);
        }
        EXPECT_EQ(Count("report_additional", 14), 0U);
    });
}

TEST(MixedProfiling, DisabledHotPath)
{
    RunIsolated([] {
        FakeProfApiSetRegisterCallbackResult(-1);
        EXPECT_EQ(DsoDataSession(0), 0U);
        const auto start = std::chrono::steady_clock::now();
        unsigned active = 0;
        for (unsigned i = 0; i < 100000; ++i) {
            active += DsoActive();
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        std::fprintf(
            stderr, "100000 disabled checks: %lld ns\n",
            static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()));
        EXPECT_EQ(active, 0U);
        EXPECT_EQ(Count("register_callback"), 1U);
        FakeProfApiSetRegisterCallbackResult(0);
        launch::currentSession(0);
        Start(0);
        EXPECT_TRUE(DsoActive());
    });
}

TEST(MixedProfiling, DataFirst)
{
    RunIsolated([] { CheckOrder(Order::DataFirst, false); });
}
TEST(MixedProfiling, LaunchFirst)
{
    RunIsolated([] { CheckOrder(Order::LaunchFirst, false); });
}
TEST(MixedProfiling, ConcurrentAttach)
{
    RunIsolated([] { CheckOrder(Order::Concurrent, false); });
}
TEST(MixedProfiling, RetryDataFirst)
{
    RunIsolated([] { CheckOrder(Order::DataFirst, true); });
}
TEST(MixedProfiling, RetryLaunchFirst)
{
    RunIsolated([] { CheckOrder(Order::LaunchFirst, true); });
}
TEST(MixedProfiling, DeviceWindows) { RunIsolated(CheckDevices); }
TEST(MixedProfiling, RecoverAndIsolatePrivateTypes) { RunIsolated(CheckFailure); }
TEST(MixedProfiling, DrainData)
{
    RunIsolated([] { CheckStop(true); });
}
TEST(MixedProfiling, DrainLaunch)
{
    RunIsolated([] { CheckStop(false); });
}
} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
