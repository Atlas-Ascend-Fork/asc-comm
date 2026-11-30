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

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ccu::experimental::detail {

// JITPLAN 是编译器生成并存放在 Host ELF 中的 metadata。以下常量描述其小端磁盘格式，
// 不代表主机 ABI 结构体的大小。

constexpr size_t kJitPlanHeaderSize = 24;
constexpr size_t kJitPlanRecordSize = 28;
constexpr uint32_t kJitPlanVersion = 1;
constexpr uint16_t kJitPlanSqeSlots = 13;
constexpr uint8_t kJitPlanMagic[] = {'C', 'C', 'U', 'J', 'I', 'T', 'P', '1'};

inline uint16_t readJit16(const uint8_t* bytes)
{
    return static_cast<uint16_t>(bytes[0]) | static_cast<uint16_t>(bytes[1]) << 8;
}

inline uint32_t readJit32(const uint8_t* bytes)
{
    uint32_t value = 0;
    for (size_t byte = 0; byte < sizeof(value); ++byte)
        value |= static_cast<uint32_t>(bytes[byte]) << (byte * 8);
    return value;
}

inline uint64_t readJit64(const uint8_t* bytes)
{
    uint64_t value = 0;
    for (size_t byte = 0; byte < sizeof(value); ++byte)
        value |= static_cast<uint64_t>(bytes[byte]) << (byte * 8);
    return value;
}

inline bool parseJitPlan(
    const ccu_jit_plan_entry_t& entry, uint32_t expectedArgumentCount, uint32_t instructionCount,
    std::vector<ccu_jit_action_t>& actions)
{
    // 将该节视为外部输入：先校验整体格式以及所有指令和参数索引，再返回解析出的动作。
    if (!entry.plan || entry.plan_size < kJitPlanHeaderSize)
        return false;
    for (size_t index = 0; index < sizeof(kJitPlanMagic); ++index) {
        if (entry.plan[index] != kJitPlanMagic[index])
            return false;
    }

    const uint32_t version = readJit32(entry.plan + 8);
    const uint32_t argumentCount = readJit32(entry.plan + 12);
    const uint32_t actionCount = readJit32(entry.plan + 16);
    const uint32_t recordSize = readJit32(entry.plan + 20);
    const size_t remainingSize = entry.plan_size - kJitPlanHeaderSize;
    if (version != kJitPlanVersion || argumentCount != expectedArgumentCount || recordSize != kJitPlanRecordSize ||
        actionCount > remainingSize / kJitPlanRecordSize ||
        static_cast<size_t>(actionCount) * kJitPlanRecordSize != remainingSize)
        return false;

    // 先写入临时 vector；解析失败时，调用方已有的动作列表不会被部分覆盖。
    std::vector<ccu_jit_action_t> parsed;
    parsed.reserve(actionCount);
    std::vector<uint8_t> targetSeen(instructionCount, 0);
    for (uint32_t index = 0; index < actionCount; ++index) {
        const uint8_t* record = entry.plan + kJitPlanHeaderSize + static_cast<size_t>(index) * kJitPlanRecordSize;
        ccu_jit_action_t action{};
        action.kernel_index = entry.kernel_index;
        action.source_instruction = readJit32(record);
        action.constant_instruction = readJit32(record + 4);
        action.target_instruction = readJit32(record + 8);
        action.argument_index = readJit32(record + 12);
        action.sqe_argument_id = readJit16(record + 16);
        action.reserved = readJit16(record + 18);
        action.expected_constant = readJit64(record + 20);
        if (action.reserved != 0 || action.source_instruction >= instructionCount ||
            action.constant_instruction >= instructionCount || action.target_instruction >= instructionCount ||
            action.source_instruction >= action.target_instruction ||
            action.constant_instruction >= action.target_instruction || action.argument_index >= argumentCount ||
            action.sqe_argument_id >= kJitPlanSqeSlots || targetSeen[action.target_instruction] != 0)
            return false;
        targetSeen[action.target_instruction] = 1;
        parsed.push_back(action);
    }
    actions = std::move(parsed);
    return true;
}

} // namespace ccu::experimental::detail

#endif // CCU_EXPERIMENTAL_DETAIL_JIT_PLAN_H
