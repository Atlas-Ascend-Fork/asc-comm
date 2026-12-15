/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_EXPERIMENTAL_DETAIL_JIT_PATCH_H
#define CCU_EXPERIMENTAL_DETAIL_JIT_PATCH_H

#include "../ccu_runtime_abi.h"
#include "byte_order.h"
#include "ccu_reloc_format.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ccu::runtime::detail {

constexpr size_t kJitInstructionBytes = 32;
constexpr size_t kJitHeaderSize = sizeof(uint16_t);
constexpr size_t kJitRegisterFieldOffset = kJitHeaderSize;
constexpr size_t kJitImmediateOffset = kJitHeaderSize + sizeof(uint16_t);
constexpr uint16_t kJitLoadInstructionType = 0;
constexpr uint16_t kJitLoadImdToXnCode = 0x3;
constexpr unsigned kJitInstructionTypeShift = 11;
constexpr uint16_t kJitInstructionCodeMask = (1u << kJitInstructionTypeShift) - 1u;
constexpr uint16_t kJitInstructionReservedMask = 0x8000;

// 与loop计划共用小端读写，避免维护两套字节序实现。
using ccu::experimental::detail::read16;
using ccu::experimental::detail::read64;
using ccu::experimental::detail::write64;

inline uint16_t jitCode(const uint8_t* instruction) { return read16(instruction) & kJitInstructionCodeMask; }

inline uint16_t jitType(const uint8_t* instruction)
{
    return static_cast<uint16_t>((read16(instruction) >> kJitInstructionTypeShift) & 0xf);
}

inline uint16_t jitRegister(const uint8_t* instruction) { return read16(instruction + kJitRegisterFieldOffset); }

// loop参数打包和JIT参数入口共用基本装载形态检查。
inline bool jitLoadShape(const uint8_t* instruction, uint16_t code)
{
    const uint16_t header = read16(instruction);
    return jitType(instruction) == kJitLoadInstructionType && jitCode(instruction) == code &&
           (header & kJitInstructionReservedMask) == 0;
}

inline bool jitLoadImmediatePlaceholder(const uint8_t* instruction, uint16_t expectedRegister)
{
    return jitLoadShape(instruction, kJitLoadImdToXnCode) && jitRegister(instruction) == expectedRegister &&
           read64(instruction + kJitImmediateOffset) == 0;
}

// 参数入口只允许目标Xn的基址修正；其他记录可能覆盖立即数或改坏指令。
inline bool validJitLoadRelocations(uint32_t instruction, const ccu::ccuobj::RelocEntry* relocs, size_t relocCount)
{
    if (relocCount != 0 && !relocs)
        return false;
    for (size_t index = 0; index < relocCount; ++index) {
        const auto& reloc = relocs[index];
        if (reloc.instrIdx != instruction)
            continue;
        if (reloc.byteOff != kJitRegisterFieldOffset ||
            reloc.pool != static_cast<uint8_t>(ccu::ccuobj::RelocPool::Xn) ||
            reloc.kind != static_cast<uint8_t>(ccu::ccuobj::RelocKind::AddBase))
            return false;
    }
    return true;
}

// 将每个 JIT 参数装入它原本对应的 Xn。参数后续的 CCU 运算保持原指令和原顺序。
inline bool applyJitArgLoadActions(
    std::vector<uint8_t>& instructions, uint32_t kernelIndex, const ccu_jit_action_t* actions, uint32_t actionCount,
    const uint64_t* arguments, uint32_t argumentCount, const ccu::ccuobj::RelocEntry* relocs, size_t relocCount)
{
    if ((actionCount != 0 && (!actions || !arguments)) || instructions.size() % kJitInstructionBytes != 0)
        return false;

    const size_t instructionCount = instructions.size() / kJitInstructionBytes;
    std::vector<uint8_t> instructionSeen(instructionCount, 0);
    std::vector<uint8_t> argumentSeen(argumentCount, 0);
    for (uint32_t index = 0; index < actionCount; ++index) {
        const ccu_jit_action_t& action = actions[index];
        if (action.kernel_index != kernelIndex || action.reserved != 0 || action.instruction >= instructionCount ||
            action.argument_index >= argumentCount || instructionSeen[action.instruction] != 0 ||
            argumentSeen[action.argument_index] != 0)
            return false;
        if (!validJitLoadRelocations(action.instruction, relocs, relocCount))
            return false;
        const size_t offset = static_cast<size_t>(action.instruction) * kJitInstructionBytes;
        if (!jitLoadImmediatePlaceholder(instructions.data() + offset, action.expected_register))
            return false;
        instructionSeen[action.instruction] = 1;
        argumentSeen[action.argument_index] = 1;
    }

    // 所有计划通过校验后才写立即数，避免坏计划只改了一部分指令。
    for (uint32_t index = 0; index < actionCount; ++index) {
        const ccu_jit_action_t& action = actions[index];
        const size_t offset = static_cast<size_t>(action.instruction) * kJitInstructionBytes + kJitImmediateOffset;
        write64(instructions.data() + offset, arguments[action.argument_index]);
    }
    return true;
}

} // namespace ccu::runtime::detail

#endif // CCU_EXPERIMENTAL_DETAIL_JIT_PATCH_H
