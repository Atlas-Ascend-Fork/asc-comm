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

#include <cstring>

#include "../../../src/cpu/asccomm_cpu_primitives.cc"

namespace {

int dlopenCalls = 0;
int dlcloseCalls = 0;
bool dlopenSucceeds = true;
void* closedHandle = nullptr;
void* const MOCK_HANDLE = reinterpret_cast<void*>(1);

int32_t MockNotifyRecord(void*, void*) { return 0; }

int32_t MockNotifyWait(void*, void*, uint32_t) { return 0; }

} // namespace

extern "C" void* __wrap_dlopen(const char*, int)
{
    ++dlopenCalls;
    return dlopenSucceeds ? MOCK_HANDLE : nullptr;
}

extern "C" void* __wrap_dlsym(void*, const char* name)
{
    if (std::strcmp(name, "rtsNotifyRecord") == 0) {
        return reinterpret_cast<void*>(&MockNotifyRecord);
    }
    if (std::strcmp(name, "rtsNotifyWaitAndReset") == 0) {
        return reinterpret_cast<void*>(&MockNotifyWait);
    }
    return nullptr;
}

extern "C" int __wrap_dlclose(void* handle)
{
    ++dlcloseCalls;
    closedHandle = handle;
    return 0;
}

TEST(AsccommCpuPrimitivesTest, ReleasesRuntimeHandleAfterResolvingNotifyApi)
{
    dlopenCalls = 0;
    dlcloseCalls = 0;
    dlopenSucceeds = true;
    closedHandle = nullptr;

    const RuntimeNotifyApi api = LoadRuntimeNotifyApi();

    EXPECT_EQ(dlopenCalls, 1);
    EXPECT_EQ(dlcloseCalls, 1);
    EXPECT_EQ(closedHandle, MOCK_HANDLE);
    EXPECT_EQ(api.record, &MockNotifyRecord);
    EXPECT_EQ(api.wait, &MockNotifyWait);
}

TEST(AsccommCpuPrimitivesTest, DoesNotCloseFailedRuntimeHandle)
{
    dlopenCalls = 0;
    dlcloseCalls = 0;
    dlopenSucceeds = false;

    const RuntimeNotifyApi api = LoadRuntimeNotifyApi();

    EXPECT_EQ(dlopenCalls, 1);
    EXPECT_EQ(dlcloseCalls, 0);
    EXPECT_EQ(api.record, nullptr);
    EXPECT_EQ(api.wait, nullptr);
}

TEST(AsccommCpuPrimitivesTest, RejectsNullThreadHandles)
{
    EXPECT_NE(asccomm_cpu_thread_notify_record_on_thread(0, 0, 0), 0);
    EXPECT_NE(asccomm_cpu_thread_notify_wait_on_thread(0, 0, 1), 0);
}

int main(int argc, char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
