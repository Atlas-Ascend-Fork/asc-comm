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
#include <vector>

#include "ccu_api/dfx/ccu_profiling.h"
#include "common/dfx/ccu_profiling_broker.h"
#include "runtime/rt_external_base.h"

extern "C" {
uint32_t FakeProfApiTask(std::size_t index);
uint32_t FakeProfApiStream(std::size_t index);
const char* FakeProfApiEventText(std::size_t index);
void FakeProfApiReset(int32_t registerTypeResult);
void FakeProfApiSetRegisterTypeResult(int32_t result);
void FakeProfApiCommand(uint32_t type, uint64_t profSwitch);
const char* FakeProfApiEvent(std::size_t index);
uint32_t FakeProfApiEventNumber(std::size_t index);
uint32_t FakeProfApiEventLevel(std::size_t index);
uint32_t FakeProfApiEventType(std::size_t index);
uint32_t FakeProfApiEventThreadId(std::size_t index);
uint32_t FakeProfApiEventDataLen(std::size_t index);
uint64_t FakeProfApiEventValue(std::size_t index);
uint64_t FakeProfApiEventBeginTime(std::size_t index);
uint64_t FakeProfApiEventEndTime(std::size_t index);
uint64_t FakeProfApiEventTimeStamp(std::size_t index);
uint64_t FakeProfApiEventItemId(std::size_t index);
std::size_t FakeProfApiEventCount();
void FakeProfApiClearEvents();
}

namespace {
constexpr uint16_t kNodeLevel = MSPROF_REPORT_NODE_LEVEL;
constexpr uint16_t kHcclNodeLevel = MSPROF_REPORT_HCCL_NODE_LEVEL;
constexpr uint32_t kNodeLaunchType = 5U;
constexpr uint32_t kNodeBasicInfoType = MSPROF_REPORT_NODE_BASIC_INFO_TYPE;
constexpr uint32_t kHcclMasterType = MSPROF_REPORT_HCCL_MASTER_TYPE;
constexpr uint32_t kHcclInfoType = 0U;

void ExpectEvent(std::size_t index, const char* kind, uint32_t type, uint32_t level)
{
    EXPECT_STREQ(FakeProfApiEvent(index), kind);
    EXPECT_EQ(FakeProfApiEventType(index), type);
    EXPECT_EQ(FakeProfApiEventLevel(index), level);
}

asc::ccu_profiling::profiling_detail MakeDetail(asc::ccu_profiling::detail_type type)
{
    asc::ccu_profiling::profiling_detail detail{};
    detail.type = type;
    (void)snprintf(detail.name, sizeof(detail.name), "%s", "LoopGroup");
    detail.die_id = 1U;
    detail.mission_id = 2U;
    detail.instr_id = 3U;
    detail.reduce_op_type = 4U;
    detail.input_data_type = 5U;
    detail.output_data_type = 6U;
    detail.data_size = 1024U;
    detail.cke_id = 7U;
    detail.mask = 8U;
    detail.channel_id[0] = 9U;
    detail.remote_rank_id[0] = 10U;
    return detail;
}

asc::ccu_profiling::ccu_prof_report_context MakeContext()
{
    asc::ccu_profiling::ccu_prof_report_context context{};
    (void)snprintf(context.kernel_name, sizeof(context.kernel_name), "%s", "allgather");
    context.begin_time = 100U;
    context.end_time = 200U;
    context.session = asc::ccu_profiling::data_plane_session(context.device);
    context.task_info_valid = true;
    context.task_id = 30U;
    context.stream_id = 40U;
    return context;
}

class DataPlaneProfiling : public ::testing::Test {
protected:
    static void SetUpTestSuite()
    {
        FakeProfApiReset(0);
        ASSERT_TRUE(asc::ccu_profiling::init_ccu_profiling_once());
        ASSERT_EQ(FakeProfApiEventCount(), 1U);
        EXPECT_STREQ(FakeProfApiEvent(0U), "register_callback");
        EXPECT_EQ(FakeProfApiEventNumber(0U), 3U);
    }
};

TEST_F(DataPlaneProfiling, PreservesRegisterStopReregisterAndReportBehavior)
{
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    FakeProfApiClearEvents();
    EXPECT_TRUE(asc::ccu_profiling::init_ccu_profiling_once());
    EXPECT_TRUE(asc::ccu_profiling::init_ccu_profiling_once());
    EXPECT_EQ(FakeProfApiEventCount(), 0U);
    EXPECT_FALSE(asc::ccu_profiling::data_plane_session(0));

    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK);
    EXPECT_TRUE(asc::ccu_profiling::data_plane_session(0));
    ASSERT_EQ(FakeProfApiEventCount(), 4U);
    ExpectEvent(0U, "register_type", 14U, kHcclNodeLevel);
    EXPECT_STREQ(FakeProfApiEventText(0U), "ccu_task_info");
    ExpectEvent(1U, "register_type", 15U, kHcclNodeLevel);
    EXPECT_STREQ(FakeProfApiEventText(1U), "ccu_wait_signal_info");
    ExpectEvent(2U, "register_type", 16U, kHcclNodeLevel);
    EXPECT_STREQ(FakeProfApiEventText(2U), "ccu_group_info");
    ExpectEvent(3U, "register_type", kHcclInfoType, kHcclNodeLevel);
    EXPECT_STREQ(FakeProfApiEventText(3U), "hccl_info");

    // A late 2.0 subscriber replays START and reuses type 14 without any extra registration.
    const auto* api = asc::ccu_profiling::common::AscCommCcuProfilingV2();
    EXPECT_NE(api->launchSession(0), 0U);
    EXPECT_EQ(FakeProfApiEventCount(), 4U);

    FakeProfApiClearEvents();
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    EXPECT_EQ(api->launchSession(0), 0U);
    EXPECT_FALSE(asc::ccu_profiling::data_plane_session(0));
    EXPECT_EQ(FakeProfApiEventCount(), 0U);

    FakeProfApiClearEvents();
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK);
    ASSERT_EQ(FakeProfApiEventCount(), 4U);
    ExpectEvent(0U, "register_type", 14U, kHcclNodeLevel);
    ExpectEvent(1U, "register_type", 15U, kHcclNodeLevel);
    ExpectEvent(2U, "register_type", 16U, kHcclNodeLevel);
    ExpectEvent(3U, "register_type", kHcclInfoType, kHcclNodeLevel);

    const auto context = MakeContext();
    const std::vector<asc::ccu_profiling::profiling_detail> details = {
        MakeDetail(asc::ccu_profiling::detail_type::task),
        MakeDetail(asc::ccu_profiling::detail_type::wait_signal),
        MakeDetail(asc::ccu_profiling::detail_type::group),
    };
    asc::ccu_profiling::report_ccu_data_plane_after_launch(context, details);

    // Four profiling calls, then ccu_task_info / ccu_wait_signal_info / ccu_group_info reports.
    ASSERT_EQ(FakeProfApiEventCount(), 16U);
    ExpectEvent(4U, "str2id", 0U, 0U);
    ExpectEvent(5U, "report_api", kNodeLaunchType, kNodeLevel);
    ExpectEvent(6U, "report_compact", kNodeBasicInfoType, kNodeLevel);
    ExpectEvent(7U, "str2id", 0U, 0U);
    ExpectEvent(8U, "report_api", kHcclMasterType, kHcclNodeLevel);
    ExpectEvent(9U, "report_additional", kHcclInfoType, kHcclNodeLevel);
    ExpectEvent(10U, "str2id", 0U, 0U);
    ExpectEvent(11U, "report_additional", 14U, kHcclNodeLevel);
    ExpectEvent(12U, "str2id", 0U, 0U);
    ExpectEvent(13U, "report_additional", 15U, kHcclNodeLevel);
    ExpectEvent(14U, "str2id", 0U, 0U);
    ExpectEvent(15U, "report_additional", 16U, kHcclNodeLevel);
}

TEST_F(DataPlaneProfiling, ReportsAdditionalInfoPayloads)
{
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0U);
    FakeProfApiClearEvents();
    EXPECT_TRUE(asc::ccu_profiling::init_ccu_profiling_once());
    FakeProfApiCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK);
    FakeProfApiClearEvents();

    const auto context = MakeContext();
    const std::vector<asc::ccu_profiling::profiling_detail> details = {
        MakeDetail(asc::ccu_profiling::detail_type::task),
        MakeDetail(asc::ccu_profiling::detail_type::wait_signal),
        MakeDetail(asc::ccu_profiling::detail_type::group),
    };
    asc::ccu_profiling::report_ccu_data_plane_after_launch(context, details);

    // Node API, compact, HCCL API + hccl_info, then ccu_task_info / ccu_wait_signal_info /
    // ccu_group_info additional info.
    ASSERT_EQ(FakeProfApiEventCount(), 12U);
    ExpectEvent(0U, "str2id", 0U, 0U);
    ExpectEvent(1U, "report_api", kNodeLaunchType, kNodeLevel);
    ExpectEvent(2U, "report_compact", kNodeBasicInfoType, kNodeLevel);
    ExpectEvent(3U, "str2id", 0U, 0U);
    ExpectEvent(4U, "report_api", kHcclMasterType, kHcclNodeLevel);
    ExpectEvent(5U, "report_additional", kHcclInfoType, kHcclNodeLevel);
    ExpectEvent(6U, "str2id", 0U, 0U);
    ExpectEvent(7U, "report_additional", 14U, kHcclNodeLevel);
    ExpectEvent(8U, "str2id", 0U, 0U);
    ExpectEvent(9U, "report_additional", 15U, kHcclNodeLevel);
    ExpectEvent(10U, "str2id", 0U, 0U);
    ExpectEvent(11U, "report_additional", 16U, kHcclNodeLevel);

    EXPECT_GT(FakeProfApiEventThreadId(5U), 0U);
    EXPECT_EQ(FakeProfApiEventDataLen(7U), 48U);
    EXPECT_EQ(FakeProfApiTask(7U), context.task_id);
    EXPECT_EQ(FakeProfApiStream(7U), context.stream_id);
    EXPECT_EQ(FakeProfApiEventTimeStamp(7U), context.end_time);
    EXPECT_GT(FakeProfApiEventThreadId(7U), 0U);
    EXPECT_GT(FakeProfApiEventThreadId(9U), 0U);
    EXPECT_GT(FakeProfApiEventThreadId(11U), 0U);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
