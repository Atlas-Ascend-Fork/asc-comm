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
#include "ccu_launch_profiling.h"
#include "profiling/aprof_pub.h"

extern "C" void FakeDeviceCommand(uint32_t type, uint64_t mask, uint32_t device);

TEST(EarlyProfiling, RecordsBothDevicesBeforeFirstContext)
{
    FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK, 0);
    FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_START, PROF_TASK_TIME_L1_MASK, 1);
    const auto first = ccu::runtime::profiling::currentSession(0);
    EXPECT_NE(first, 0U);
    EXPECT_NE(ccu::runtime::profiling::currentSession(1), 0U);
    FakeDeviceCommand(PROF_COMMANDHANDLE_TYPE_STOP, 0, 1);
    EXPECT_EQ(ccu::runtime::profiling::currentSession(0), first);
    EXPECT_EQ(ccu::runtime::profiling::currentSession(1), 0U);
}

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
