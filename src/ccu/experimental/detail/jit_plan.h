/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_EXPERIMENTAL_DETAIL_JIT_PLAN_H
#define CCU_EXPERIMENTAL_DETAIL_JIT_PLAN_H

#include "../ccu_runtime_abi.h"
#include "byte_order.h"

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ccu::experimental::detail {

// JITPLAN 是编译器生成并存放在 Host ELF 中的 metadata，描述 JIT 参数立即数装载。

constexpr size_t kJitPlanHeaderSize = 24;
constexpr size_t kJitPlanRecordSize = 12;
constexpr uint32_t kJitPlanVersion = 2;
constexpr uint8_t kJitPlanMagic[] = {'C', 'C', 'U', 'J', 'I', 'T', 'P', '2'};

inline bool parseJitPlan(
    uint32_t kernelIndex, const uint8_t* plan, uint32_t planSize, uint32_t expectedArgumentCount,
    uint32_t instructionCount, std::vector<ccu_jit_action_t>& actions)
{
    // 将该节视为外部输入：先校验整体格式以及所有指令和参数索引，再返回装载计划。
    if (!plan || planSize < kJitPlanHeaderSize)
        return false;
    for (size_t index = 0; index < sizeof(kJitPlanMagic); ++index) {
        if (plan[index] != kJitPlanMagic[index])
            return false;
    }

    const uint32_t version = read32(plan + 8);
    const uint32_t argumentCount = read32(plan + 12);
    const uint32_t entryCount = read32(plan + 16);
    const uint32_t recordSize = read32(plan + 20);
    const size_t remainingSize = planSize - kJitPlanHeaderSize;
    if (version != kJitPlanVersion || argumentCount != expectedArgumentCount || recordSize != kJitPlanRecordSize ||
        entryCount > remainingSize / kJitPlanRecordSize ||
        static_cast<size_t>(entryCount) * kJitPlanRecordSize != remainingSize)
        return false;

    // 先写入临时 vector；解析失败时，调用方已有的动作列表不会被部分覆盖。
    std::vector<ccu_jit_action_t> parsed;
    parsed.reserve(entryCount);
    std::vector<uint8_t> instructionSeen(instructionCount, 0);
    std::vector<uint8_t> argumentSeen(argumentCount, 0);
    for (uint32_t index = 0; index < entryCount; ++index) {
        const uint8_t* record = plan + kJitPlanHeaderSize + static_cast<size_t>(index) * kJitPlanRecordSize;
        ccu_jit_action_t action{};
        action.kernel_index = kernelIndex;
        action.instruction = read32(record);
        action.argument_index = read32(record + 4);
        action.expected_register = read16(record + 8);
        action.reserved = read16(record + 10);
        if (action.reserved != 0 || action.instruction >= instructionCount || action.argument_index >= argumentCount ||
            instructionSeen[action.instruction] != 0 || argumentSeen[action.argument_index] != 0)
            return false;
        instructionSeen[action.instruction] = 1;
        argumentSeen[action.argument_index] = 1;
        parsed.push_back(action);
    }
    actions = std::move(parsed);
    return true;
}

} // namespace ccu::experimental::detail

#endif // CCU_EXPERIMENTAL_DETAIL_JIT_PLAN_H
