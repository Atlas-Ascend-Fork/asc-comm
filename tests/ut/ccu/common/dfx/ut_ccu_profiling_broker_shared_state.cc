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
#include <cstring>
#include <dlfcn.h>

#include "common/dfx/ccu_profiling_broker.h"

extern "C" {
void FakeProfApiReset(int32_t registerTypeResult);
std::size_t FakeProfApiEventCount();
const char* FakeProfApiEvent(std::size_t index);
}

namespace {

std::size_t RegisterCallbackCount()
{
    std::size_t count = 0U;
    const std::size_t total = FakeProfApiEventCount();
    for (std::size_t i = 0U; i < total; ++i) {
        const char* kind = FakeProfApiEvent(i);
        if (kind != nullptr && std::strcmp(kind, "register_callback") == 0) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST(ProfilingBrokerSharedState, LocalDsoAndRuntimeRegisterOnlyOnce)
{
    using asc::ccu_profiling::common::AscCommCcuProfilingV2;
    FakeProfApiReset(0);
    void* owner = dlopen("libccu_profiling_broker_dso.so", RTLD_NOW | RTLD_LOCAL);
    ASSERT_NE(owner, nullptr) << dlerror();
    auto attach = reinterpret_cast<int (*)()>(dlsym(owner, "DsoBrokerAttach"));
    ASSERT_NE(attach, nullptr);
    ASSERT_EQ(attach(), 0);
    EXPECT_EQ(RegisterCallbackCount(), 1U);

    void* client = dlopen("libccu_profiling_broker_dso.so", RTLD_NOW | RTLD_LOCAL);
    ASSERT_NE(client, nullptr);
    auto api = reinterpret_cast<decltype(&AscCommCcuProfilingV2)>(dlsym(client, "AscCommCcuProfilingV2"));
    ASSERT_NE(api, nullptr);
    EXPECT_EQ(api()->launchSession(0), 0U);
    EXPECT_EQ(RegisterCallbackCount(), 1U);
    dlclose(client);
    dlclose(owner);
}

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
