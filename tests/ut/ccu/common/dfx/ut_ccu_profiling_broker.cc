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

#include <cstdint>
#include <string>
#include <vector>

#include "common/dfx/ccu_profiling_broker.h"
#include "runtime/rt_external_base.h"

extern "C" {
void FakeProfApiReset(int32_t registerTypeResult);
void FakeProfApiSetRegisterTypeResult(int32_t result);
void FakeProfApiCommand(uint32_t type, uint64_t profSwitch);
const char* FakeProfApiEvent(std::size_t index);
uint32_t FakeProfApiEventNumber(std::size_t index);
uint64_t FakeProfApiEventValue(std::size_t index);
std::size_t FakeProfApiEventCount();
void FakeProfApiClearEvents();
void FakeRuntimeReset(int32_t queryResult);
void FakeRuntimeSetQueryResult(int32_t result);
}

namespace {

struct CommandRecord {
    uint32_t type = 0U;
    uint64_t profSwitch = 0U;
};

std::vector<CommandRecord> gFirstCommands;
std::vector<CommandRecord> gSecondCommands;

int32_t FirstSubscriber(uint32_t type, void* data, uint32_t length)
{
    (void)length;
    if (type != RT_PROF_CTRL_SWITCH || data == nullptr) {
        return 1;
    }
    const auto* command = static_cast<const rtProfCommandHandle_t*>(data);
    gFirstCommands.push_back({command->type, command->profSwitch});
    return 0;
}

int32_t SecondSubscriber(uint32_t type, void* data, uint32_t length)
{
    (void)length;
    if (type != RT_PROF_CTRL_SWITCH || data == nullptr) {
        return 1;
    }
    const auto* command = static_cast<const rtProfCommandHandle_t*>(data);
    gSecondCommands.push_back({command->type, command->profSwitch});
    return 0;
}

void ExpectEvent(std::size_t index, const char* kind, uint32_t number, uint64_t value = 0U)
{
    EXPECT_STREQ(FakeProfApiEvent(index), kind);
    EXPECT_EQ(FakeProfApiEventNumber(index), number);
    EXPECT_EQ(FakeProfApiEventValue(index), value);
}

void ExpectCommand(const std::vector<CommandRecord>& commands, std::size_t index, uint32_t type, uint64_t profSwitch)
{
    ASSERT_LT(index, commands.size());
    EXPECT_EQ(commands[index].type, type);
    EXPECT_EQ(commands[index].profSwitch, profSwitch);
}

// The broker is a process-wide singleton. This test executes one deterministic lifecycle and
// verifies callback registration, subscriber de-duplication, late START replay, STOP cleanup,
// registration retry, query failure, and report forwarding.
TEST(ProfilingBroker, CoversLifecycleReplayRetryAndReportForwarding)
{
    FakeProfApiReset(0);
    FakeRuntimeReset(0);
    gFirstCommands.clear();
    gSecondCommands.clear();
    auto& broker = asc::ccu_profiling::common::ProfilingBroker::instance();

    EXPECT_TRUE(broker.attach("ccu-data-plane", FirstSubscriber));
    uint32_t taskId = 0U;
    uint32_t streamId = 0U;
    EXPECT_TRUE(broker.queryTaskAndStreamId(taskId, streamId));
    EXPECT_EQ(taskId, 101U);
    EXPECT_EQ(streamId, 202U);

    EXPECT_TRUE(broker.attach("ccu-data-plane-again", FirstSubscriber));
    ASSERT_EQ(FakeProfApiEventCount(), 1U);
    ExpectEvent(0U, "register_callback", 3U);

    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, 7U);
    ASSERT_EQ(gFirstCommands.size(), 1U);
    ExpectCommand(gFirstCommands, 0U, PROF_COMMANDHANDLE_TYPE_START, 7U);
    EXPECT_TRUE(gSecondCommands.empty());
    EXPECT_TRUE(broker.enabled());

    EXPECT_TRUE(broker.ensureTypeInfo(2U, 14U, "ccu_task_info"));
    EXPECT_TRUE(broker.ensureTypeInfo(2U, 14U, "ccu_task_info"));
    ASSERT_EQ(FakeProfApiEventCount(), 2U);
    ExpectEvent(1U, "register_type", 14U, 2U);

    // 超长类型名：缓存只存得下 63 字节，比较必须用同样的截断规则，
    // 否则每次都会判定未登记、重复向 profapi 注册。
    const std::string longName(80U, 'x');
    EXPECT_TRUE(broker.ensureTypeInfo(2U, 20U, longName.c_str()));
    EXPECT_TRUE(broker.ensureTypeInfo(2U, 20U, longName.c_str()));
    ASSERT_EQ(FakeProfApiEventCount(), 3U);
    ExpectEvent(2U, "register_type", 20U, 2U);

    // 前缀不同也必须视为未登记：缓存了 "ccu_task_info" 后，同 (level, typeId)
    // 的 "ccu_task" 不能被误判为已登记而跳过注册。
    EXPECT_TRUE(broker.ensureTypeInfo(2U, 14U, "ccu_task"));
    ASSERT_EQ(FakeProfApiEventCount(), 4U);
    ExpectEvent(3U, "register_type", 14U, 2U);

    EXPECT_TRUE(broker.attach("late-subscriber", SecondSubscriber));
    ASSERT_EQ(gSecondCommands.size(), 1U);
    ExpectCommand(gSecondCommands, 0U, PROF_COMMANDHANDLE_TYPE_START, 7U);
    EXPECT_EQ(gFirstCommands.size(), 1U);
    EXPECT_EQ(FakeProfApiEventCount(), 4U);

    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    ASSERT_EQ(gFirstCommands.size(), 2U);
    ASSERT_EQ(gSecondCommands.size(), 2U);
    ExpectCommand(gFirstCommands, 1U, PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    ExpectCommand(gSecondCommands, 1U, PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    EXPECT_FALSE(broker.enabled());

    EXPECT_TRUE(broker.ensureTypeInfo(2U, 14U, "ccu_task_info"));
    ASSERT_EQ(FakeProfApiEventCount(), 5U);
    ExpectEvent(4U, "register_type", 14U, 2U);

    FakeProfApiClearEvents();
    FakeProfApiSetRegisterTypeResult(-1);
    EXPECT_FALSE(broker.ensureTypeInfo(2U, 15U, "ccu_wait_signal_info"));
    FakeProfApiSetRegisterTypeResult(0);
    EXPECT_TRUE(broker.ensureTypeInfo(2U, 15U, "ccu_wait_signal_info"));
    ASSERT_EQ(FakeProfApiEventCount(), 2U);
    ExpectEvent(0U, "register_type", 15U, 2U);
    ExpectEvent(1U, "register_type", 15U, 2U);

    FakeRuntimeSetQueryResult(-1);
    EXPECT_FALSE(broker.queryTaskAndStreamId(taskId, streamId));
    // The provider owns output initialization; broker only checks provider success.
    EXPECT_EQ(taskId, 101U);
    EXPECT_EQ(streamId, 202U);
    FakeRuntimeSetQueryResult(0);

    FakeProfApiClearEvents();
    EXPECT_EQ(broker.str2Id("ccu", 3U), 12345U);
    EXPECT_EQ(broker.sysCycleTime(), 67890U);

    MsprofApi api{};
    api.level = 1U;
    EXPECT_TRUE(broker.reportApi(api));

    MsprofAdditionalInfo additional{};
    additional.level = 1U;
    EXPECT_TRUE(broker.reportAdditionalInfo(additional));

    MsprofCompactInfo compact{};
    compact.level = 1U;
    EXPECT_TRUE(broker.reportCompactInfo(compact));

    ASSERT_EQ(FakeProfApiEventCount(), 5U);
    ExpectEvent(0U, "str2id", 3U);
    ExpectEvent(1U, "sys_cycle", 0U);
    ExpectEvent(2U, "report_api", 1U, 1U);
    ExpectEvent(3U, "report_additional", 1U, sizeof(additional));
    ExpectEvent(4U, "report_compact", 1U, sizeof(compact));
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
