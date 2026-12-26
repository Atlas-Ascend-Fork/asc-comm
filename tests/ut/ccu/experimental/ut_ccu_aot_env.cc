/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu/experimental/ccu_aot_log.h"
#include "ccu/experimental/detail/ccu_aot_env.h"
#include <gtest/gtest.h>
#include <atomic>
#include <cstdlib>
#include <string>
#include <thread>

namespace {
using namespace ccu::experimental::aot;

class ScopedEnv {
public:
    explicit ScopedEnv(const char* name) : name_(name)
    {
        const char* value = std::getenv(name);
        if (value) {
            wasSet_ = true;
            original_ = value;
        }
    }

    ~ScopedEnv() { EXPECT_EQ(set(wasSet_ ? original_.c_str() : nullptr), 0); }

    int set(const char* value) const { return value ? setenv(name_, value, 1) : unsetenv(name_); }

private:
    const char* name_;
    bool wasSet_ = false;
    std::string original_;
};

constexpr const char* kInvalidValues[] = {"", "false", "true", "invalid", "1abc", "+1", " 1", "1 ", "01", "2", "-1"};

void checkConcurrentThreshold(int expected)
{
    constexpr int kReaders = 8;
    std::atomic<int> ready{0};
    std::thread readers[kReaders];
    for (auto& reader : readers) {
        reader = std::thread([&] {
            ++ready;
            while (ready.load() < kReaders)
                std::this_thread::yield();
            EXPECT_EQ(ccuAotLogThreshold(), expected);
        });
    }
    for (auto& reader : readers)
        reader.join();

    ASSERT_EQ(setenv("CCU_AOT_LOG_LEVEL", expected == CCU_AOT_LL_DEBUG ? "error" : "debug", 1), 0);
    EXPECT_EQ(ccuAotLogThreshold(), expected);
}

TEST(CcuAotEnv, ConcurrentFirstReadCachesLogThreshold)
{
    // 重新执行测试进程，避免继承其他用例打印告警时已初始化的日志阈值。
    ::testing::GTEST_FLAG(death_test_style) = "threadsafe";
    const struct {
        const char* value;
        int expected;
    } cases[] = {
        {nullptr, CCU_AOT_LL_WARN},   {"", CCU_AOT_LL_WARN},       {"invalid", CCU_AOT_LL_WARN},
        {"debug", CCU_AOT_LL_DEBUG},  {"info", CCU_AOT_LL_INFO},   {"warn", CCU_AOT_LL_WARN},
        {"warning", CCU_AOT_LL_WARN}, {"error", CCU_AOT_LL_ERROR},
    };
    ScopedEnv env("CCU_AOT_LOG_LEVEL");
    for (const auto& item : cases) {
        SCOPED_TRACE(item.value ? item.value : "<unset>");
        ASSERT_EQ(env.set(item.value), 0);
        ASSERT_EXIT(
            {
                checkConcurrentThreshold(item.expected);
                std::_Exit(::testing::Test::HasFailure() ? 1 : 0);
            },
            ::testing::ExitedWithCode(0), "");
    }
}

TEST(CcuAotEnv, TraceRequiresExactOne)
{
    const struct {
        const char* name;
        const EnvSwitch& flag;
    } cases[] = {
        {"CCU_AOT_TRACE_CHANNEL_POD", kTraceChannelPod},
        {"CCU_AOT_TRACE_EXTERNAL_RELOCS", kTraceExternalRelocs},
        {"CCU_AOT_TRACE_MS_RELOCS", kTraceMsRelocs},
        {"CCU_AOT_TRACE_CHANNEL_RELOCS", kTraceChannelRelocs},
    };
    for (const auto& item : cases) {
        SCOPED_TRACE(item.name);
        ScopedEnv env(item.name);
        ASSERT_EQ(env.set(nullptr), 0);
        EXPECT_FALSE(item.flag.enabled());
        ASSERT_EQ(env.set("1"), 0);
        EXPECT_TRUE(item.flag.enabled());
        ASSERT_EQ(env.set("0"), 0);
        EXPECT_FALSE(item.flag.enabled());
        for (const char* value : kInvalidValues) {
            ASSERT_EQ(env.set(value), 0);
            EXPECT_FALSE(item.flag.enabled()) << "value=[" << value << "]";
        }
    }
}

TEST(CcuAotEnv, DeviceAbortFallsBackToMissionTimeout)
{
    ScopedEnv env("CCU_AOT_DEVICE_ABORT");
    for (bool missionTimeout : {false, true}) {
        SCOPED_TRACE(missionTimeout);
        ASSERT_EQ(env.set(nullptr), 0);
        EXPECT_EQ(kDeviceAbort.enabled(missionTimeout), missionTimeout);
        for (const char* value : kInvalidValues) {
            ASSERT_EQ(env.set(value), 0);
            EXPECT_EQ(kDeviceAbort.enabled(missionTimeout), missionTimeout) << "value=[" << value << "]";
        }
        ASSERT_EQ(env.set("0"), 0);
        EXPECT_FALSE(kDeviceAbort.enabled(missionTimeout));
        ASSERT_EQ(env.set("1"), 0);
        EXPECT_TRUE(kDeviceAbort.enabled(missionTimeout));
    }
}
} // namespace
