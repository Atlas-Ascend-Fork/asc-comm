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

#include <chrono>
#include <cstdint>
#include <cstring>
#include <thread>

#include "common/dfx/ccu_profiling_broker.h"
#include "runtime/rt_external_base.h"

extern "C" {
void FakeProfApiReset(int32_t registerTypeResult);
void FakeProfApiArmRegisterGate();
void FakeProfApiWaitRegisterGate();
void FakeProfApiReleaseRegisterGate();
int FakeProfApiRegisterGateHits();
std::size_t FakeProfApiEventCount();
const char* FakeProfApiEvent(std::size_t index);
}

namespace {

int32_t Subscriber(uint32_t, void*, uint32_t) { return 0; }

} // namespace

// 两个线程同时首次 attach：第二个线程不能重复向 profapi 注册回调。
TEST(ProfilingBrokerInitRace, ConcurrentFirstAttachRegistersCallbackOnce)
{
    FakeProfApiReset(0);
    FakeProfApiArmRegisterGate();

    auto& broker = asc::ccu_profiling::common::ProfilingBroker::instance();
    // 线程 A 先卡在 MsprofRegisterCallback 里（此时 ready 仍为 false），
    // 线程 B 随后进入 attach 并在 initMutex 上等锁。若二次检查失效，B 拿到锁后会再注册一次。
    std::thread first([&broker]() { (void)broker.attach("race-first", Subscriber); });
    FakeProfApiWaitRegisterGate();

    std::thread second([&broker]() { (void)broker.attach("race-second", Subscriber); });
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    // 此刻 B 应已停在 initMutex 上，还没碰到 profapi。
    EXPECT_EQ(FakeProfApiRegisterGateHits(), 1);

    FakeProfApiReleaseRegisterGate();
    first.join();
    second.join();

    // 若发生双注册，B 拿到锁后会第二次进入 MsprofRegisterCallback，hits 变成 2。
    EXPECT_EQ(FakeProfApiRegisterGateHits(), 1);
}

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
