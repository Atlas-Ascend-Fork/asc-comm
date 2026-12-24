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

#include <dlfcn.h>

#include <atomic>
#include <cstdint>

#include "common/dfx/ccu_profiling_broker.h"
#include "runtime/rt_external_base.h"

// 本可执行文件内拦截 dlopen/dlclose，统计 broker 对动态库的引用计数。
// broker 源码编进同一可执行文件，其 dlopen/dlclose 调用会解析到这里的定义。
namespace {
std::atomic<int32_t> gDlOpenCount{0};
std::atomic<int32_t> gDlCloseCount{0};
} // namespace

// 返回尚未释放的 dlopen 引用数（open - close）。
extern "C" int32_t FakeDlLiveReferences() { return gDlOpenCount.load() - gDlCloseCount.load(); }

// 拦截 dlopen：计数后转给 libc 的真实实现。
void* dlopen(const char* filename, int flags)
{
    using DlOpenFn = void* (*)(const char*, int);
    static DlOpenFn realDlOpen = reinterpret_cast<DlOpenFn>(dlsym(RTLD_NEXT, "dlopen"));
    gDlOpenCount.fetch_add(1);
    return realDlOpen(filename, flags);
}

// 拦截 dlclose：计数后转给 libc 的真实实现。
int dlclose(void* handle)
{
    using DlCloseFn = int (*)(void*);
    static DlCloseFn realDlClose = reinterpret_cast<DlCloseFn>(dlsym(RTLD_NEXT, "dlclose"));
    gDlCloseCount.fetch_add(1);
    return realDlClose(handle);
}

extern "C" {
void FakeProfApiReset(int32_t registerTypeResult);
void FakeProfApiSetRegisterCallbackResult(int32_t result);
const char* FakeProfApiEvent(std::size_t index);
uint32_t FakeProfApiEventNumber(std::size_t index);
std::size_t FakeProfApiEventCount();
}

namespace {

int32_t Subscriber(uint32_t type, void* data, uint32_t length)
{
    (void)type;
    (void)data;
    (void)length;
    return 0;
}

TEST(ProfilingBrokerFailureRetry, RetriesAfterRegisterCallbackFailure)
{
    FakeProfApiReset(0);
    FakeProfApiSetRegisterCallbackResult(-1);

    auto& broker = asc::ccu_profiling::common::ProfilingBroker::instance();
    EXPECT_FALSE(broker.attach("retry-owner", Subscriber));
    ASSERT_EQ(FakeProfApiEventCount(), 1U);
    EXPECT_STREQ(FakeProfApiEvent(0U), "register_callback");
    EXPECT_EQ(FakeProfApiEventNumber(0U), 3U);
    // 注册回调失败：本次 attach 产生的 dlopen 引用必须已释放，不能随重试累积。
    EXPECT_EQ(FakeDlLiveReferences(), 0);

    FakeProfApiSetRegisterCallbackResult(0);
    EXPECT_TRUE(broker.attach("retry-owner", Subscriber));
    ASSERT_EQ(FakeProfApiEventCount(), 2U);
    EXPECT_STREQ(FakeProfApiEvent(1U), "register_callback");
    EXPECT_EQ(FakeProfApiEventNumber(1U), 3U);
    EXPECT_TRUE(broker.available());
    // 成功后句柄随函数表常驻，保留恰好一个引用。
    EXPECT_EQ(FakeDlLiveReferences(), 1);
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
