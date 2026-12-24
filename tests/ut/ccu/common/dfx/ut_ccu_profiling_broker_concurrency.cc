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

#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <cstdint>
#include <thread>
#include <vector>

#include "common/dfx/ccu_profiling_broker.h"
#include "runtime/rt_external_base.h"

extern "C" {
void FakeProfApiCommand(uint32_t type, uint64_t profSwitch);
}

namespace {

constexpr uint32_t kStartSwitch = 2U;
constexpr uint32_t kSubscriberCount = 8U;

std::vector<uint32_t> gObserved[kSubscriberCount];
std::mutex gObservedMutex;

// 每个订阅者必须是不同的函数地址：broker 按函数地址去重，
// 共用同一个函数会让"8 个并发订阅者"退化成 1 个。
template <size_t Index>
int32_t SubscriberAt(uint32_t type, void* data, uint32_t length)
{
    (void)length;
    const auto* command = static_cast<const rtProfCommandHandle_t*>(data);
    if (type == RT_PROF_CTRL_SWITCH && command != nullptr &&
        (command->type == PROF_COMMANDHANDLE_TYPE_START || command->type == PROF_COMMANDHANDLE_TYPE_STOP)) {
        std::lock_guard<std::mutex> lock(gObservedMutex);
        gObserved[Index].push_back(command->type);
    }
    return 0;
}

// 把 Index 序列展开成 8 个不同的静态函数地址。
template <size_t... Is>
std::array<ProfCommandHandle, kSubscriberCount> MakeSubscribers(std::index_sequence<Is...>)
{
    return {{&SubscriberAt<Is>...}};
}

const std::array<ProfCommandHandle, kSubscriberCount> kSubscribers =
    MakeSubscribers(std::make_index_sequence<kSubscriberCount>{});

// The broker is a process-wide singleton. A previous test binary or a repeated
// run may leave it in the active state, so drive it to a known state first:
// attach, then force STOP so the test starts from disabled.
void ResetBrokerToStopped()
{
    // Keep the process-wide callback installed across test cases.
    auto& broker = asc::ccu_profiling::common::ProfilingBroker::instance();
    (void)broker.attach("concurrent-reset", kSubscribers[0]);
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    {
        std::lock_guard<std::mutex> lock(gObservedMutex);
        for (auto& observed : gObserved) {
            observed.clear();
        }
    }
    EXPECT_FALSE(broker.enabled());
}

TEST(ProfilingBrokerConcurrency, KeepsCommandOrderForConcurrentAttachAndCommands)
{
    ResetBrokerToStopped();
    auto& broker = asc::ccu_profiling::common::ProfilingBroker::instance();
    EXPECT_TRUE(broker.attach("concurrent-subscriber", kSubscribers[0]));

    std::vector<std::thread> threads;
    for (uint32_t i = 0; i < kSubscriberCount; ++i) {
        threads.emplace_back([&broker, i]() { (void)broker.attach("concurrent-subscriber", kSubscribers[i]); });
    }

    // 阶段一：8 个线程并发 attach，验证订阅者名单的并发插入不丢不重。
    for (auto& thread : threads) {
        thread.join();
    }

    const std::vector<uint32_t> expected = {
        PROF_COMMANDHANDLE_TYPE_START,
        PROF_COMMANDHANDLE_TYPE_STOP,
        PROF_COMMANDHANDLE_TYPE_START,
    };

    // 阶段二：所有订阅者都已入队后，顺序下发三条命令。
    // 此时每个订阅者都必须收到完整的三条，顺序一致。
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, kStartSwitch);
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, kStartSwitch);

    for (uint32_t subscriber = 0U; subscriber < kSubscriberCount; ++subscriber) {
        size_t index = 0U;
        for (const uint32_t observed : gObserved[subscriber]) {
            if (index < expected.size() && observed == expected[index]) {
                ++index;
            }
        }
        EXPECT_EQ(index, expected.size()) << "subscriber " << subscriber;
        EXPECT_EQ(gObserved[subscriber].size(), expected.size()) << "subscriber " << subscriber;
    }
    EXPECT_TRUE(broker.enabled());
}
std::mutex gateMutex;
std::condition_variable gateCv;
bool started = false;
bool releaseStart = false;
bool stopIssued = false;
bool stopped = false;
std::vector<uint32_t> order;

int32_t Gate(uint32_t, void* data, uint32_t)
{
    if (static_cast<rtProfCommandHandle_t*>(data)->type == PROF_COMMANDHANDLE_TYPE_START) {
        std::unique_lock<std::mutex> lock(gateMutex);
        started = true;
        gateCv.notify_all();
        gateCv.wait(lock, [] { return releaseStart; });
    }
    return 0;
}

int32_t Observer(uint32_t, void* data, uint32_t)
{
    std::lock_guard<std::mutex> lock(gateMutex);
    order.push_back(static_cast<rtProfCommandHandle_t*>(data)->type);
    return 0;
}

TEST(ProfilingBrokerConcurrency, StopCannotOvertakeBlockedStart)
{
    ResetBrokerToStopped();
    auto& broker = asc::ccu_profiling::common::ProfilingBroker::instance();
    ASSERT_TRUE(broker.attach("gate", Gate));
    ASSERT_TRUE(broker.attach("observer", Observer));
    std::unique_lock<std::mutex> lock(gateMutex);
    order.clear();
    started = releaseStart = stopIssued = stopped = false;
    std::thread start([] { FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, kStartSwitch); });
    EXPECT_TRUE(gateCv.wait_for(lock, std::chrono::seconds(2), [] { return started; }));
    std::thread stop([] {
        {
            std::lock_guard<std::mutex> guard(gateMutex);
            stopIssued = true;
            gateCv.notify_all();
        }
        FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
        std::lock_guard<std::mutex> guard(gateMutex);
        stopped = true;
        gateCv.notify_all();
    });
    EXPECT_TRUE(gateCv.wait_for(lock, std::chrono::seconds(2), [] { return stopIssued; }));
    EXPECT_FALSE(gateCv.wait_for(lock, std::chrono::milliseconds(100), [] { return stopped; }));
    releaseStart = true;
    gateCv.notify_all();
    lock.unlock();
    start.join();
    stop.join();
    EXPECT_FALSE(broker.enabled());
    EXPECT_EQ(order, (std::vector<uint32_t>{PROF_COMMANDHANDLE_TYPE_START, PROF_COMMANDHANDLE_TYPE_STOP}));
}
} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
