/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "src/ccu/experimental/detail/jit_plan.h"
#include <algorithm>
#include <gtest/gtest.h>
#include <cstdint>
#include <vector>

namespace plan = ccu::experimental::detail;
static void write32(std::vector<uint8_t>& bytes, size_t offset, uint32_t value)
{
    constexpr unsigned bitsPerByte = 8;
    for (size_t index = 0; index < sizeof(value); ++index)
        bytes[offset + index] = static_cast<uint8_t>(value >> (index * bitsPerByte));
}
TEST(JitArgumentPlan, RejectMalformedPlan)
{
    constexpr size_t versionOffset = 8;
    constexpr size_t argumentCountOffset = 12;
    constexpr size_t entryCountOffset = 16;
    constexpr size_t recordSizeOffset = 20;
    constexpr size_t argumentOffset = 4;
    constexpr size_t reservedOffset = 10;
    constexpr uint32_t kernelIndex = 3;
    constexpr uint32_t argumentCount = 2;
    constexpr uint32_t instructionCount = 2;
    std::vector<uint8_t> valid(plan::kJitPlanHeaderSize + plan::kJitPlanRecordSize, 0);
    std::copy(std::begin(plan::kJitPlanMagic), std::end(plan::kJitPlanMagic), valid.begin());
    write32(valid, versionOffset, plan::kJitPlanVersion);
    write32(valid, argumentCountOffset, argumentCount);
    write32(valid, entryCountOffset, 1);
    write32(valid, recordSizeOffset, plan::kJitPlanRecordSize);
    std::vector<ccu_jit_action_t> actions;
    EXPECT_TRUE(plan::parseJitPlan(kernelIndex, valid.data(), valid.size(), argumentCount, instructionCount, actions));
    EXPECT_TRUE(actions.size() == 1 && actions.front().kernel_index == kernelIndex);
    auto reject = [&](const std::vector<uint8_t>& bad) {
        actions.front().kernel_index = kernelIndex;
        EXPECT_TRUE(!plan::parseJitPlan(0, bad.data(), bad.size(), argumentCount, instructionCount, actions));
        EXPECT_TRUE(actions.size() == 1 && actions.front().kernel_index == kernelIndex);
    };
    for (size_t size = 0; size < valid.size(); ++size)
        reject(std::vector<uint8_t>(valid.begin(), valid.begin() + size));
    auto bad = valid;
    bad.front() ^= 1;
    reject(bad);
    for (const auto field : {versionOffset, argumentCountOffset, recordSizeOffset}) {
        bad = valid;
        write32(bad, field, UINT32_MAX);
        reject(bad);
    }
    bad = valid;
    write32(bad, plan::kJitPlanHeaderSize, instructionCount);
    reject(bad);
    bad = valid;
    write32(bad, plan::kJitPlanHeaderSize + argumentOffset, argumentCount);
    reject(bad);
    bad = valid;
    bad[plan::kJitPlanHeaderSize + reservedOffset] = 1;
    reject(bad);
    bad = valid;
    bad.push_back(0);
    reject(bad);
    // 两条记录分别覆盖重复指令、重复参数两种情况。
    for (bool duplicateInstruction : {true, false}) {
        bad = valid;
        bad.insert(bad.end(), valid.begin() + plan::kJitPlanHeaderSize, valid.end());
        write32(bad, entryCountOffset, 2);
        const size_t second = plan::kJitPlanHeaderSize + plan::kJitPlanRecordSize;
        write32(bad, second, duplicateInstruction ? 0 : 1);
        write32(bad, second + argumentOffset, duplicateInstruction ? 1 : 0);
        reject(bad);
    }
}
