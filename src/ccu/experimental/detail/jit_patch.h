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
#include "ccu_reloc_format.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <array>
#include <vector>

namespace ccu::runtime::detail {

// JIT 计划指向一组已有的 SQE 装载、常量装载和加法指令。注册时只把加法改成立即数装载；
// SQE 参数仍在 launch 参数中，kernel 的其他部分照常读取。

constexpr size_t kJitInstructionBytes = 32;
constexpr size_t kJitHeaderSize = sizeof(uint16_t);
constexpr size_t kJitRegisterFieldOffset = kJitHeaderSize;
constexpr size_t kJitSqeIdFieldOffset = kJitHeaderSize + sizeof(uint16_t);
constexpr size_t kJitImmediateOffset = kJitHeaderSize + sizeof(uint16_t);
constexpr size_t kJitAddSourceLeftOffset = kJitHeaderSize + sizeof(uint16_t);
constexpr size_t kJitAddSourceRightOffset = kJitHeaderSize + 2 * sizeof(uint16_t);
constexpr uint16_t kJitLoadInstructionType = 0;
constexpr uint16_t kJitLoadSqeArgsToXnCode = 0x1;
constexpr uint16_t kJitLoadImdToXnCode = 0x3;
constexpr uint16_t kJitLoadXnAddCode = 0x6;
constexpr unsigned kJitInstructionTypeShift = 11;
constexpr uint16_t kJitInstructionCodeMask = (1u << kJitInstructionTypeShift) - 1u;
constexpr uint16_t kJitInstructionReservedMask = 0x8000;
constexpr uint32_t kJitSqeArgumentSlots = 13;

inline uint16_t jitRead16(const uint8_t* bytes)
{
    return static_cast<uint16_t>(bytes[0]) | static_cast<uint16_t>(static_cast<uint16_t>(bytes[1]) << 8);
}

inline uint64_t jitRead64(const uint8_t* bytes)
{
    uint64_t value = 0;
    for (size_t index = 0; index < sizeof(value); ++index)
        value |= static_cast<uint64_t>(bytes[index]) << (index * 8);
    return value;
}

inline void jitWrite16(uint8_t* bytes, uint16_t value)
{
    bytes[0] = static_cast<uint8_t>(value);
    bytes[1] = static_cast<uint8_t>(value >> 8);
}

inline void jitWrite64(uint8_t* bytes, uint64_t value)
{
    for (size_t index = 0; index < sizeof(value); ++index)
        bytes[index] = static_cast<uint8_t>(value >> (index * 8));
}

inline uint16_t jitCode(const uint8_t* instruction) { return jitRead16(instruction) & kJitInstructionCodeMask; }

inline uint16_t jitType(const uint8_t* instruction)
{
    return static_cast<uint16_t>((jitRead16(instruction) >> kJitInstructionTypeShift) & 0xf);
}

inline uint16_t jitRegister(const uint8_t* instruction, size_t offset) { return jitRead16(instruction + offset); }

inline bool jitLoadShape(const uint8_t* instruction, uint16_t code)
{
    const uint16_t header = jitRead16(instruction);
    return jitType(instruction) == kJitLoadInstructionType && jitCode(instruction) == code &&
           (header & kJitInstructionReservedMask) == 0;
}

inline bool applyJitAddConstantActions(
    std::vector<uint8_t>& instructions, uint32_t kernelIndex, const ccu_jit_action_t* actions, uint32_t actionCount,
    const uint64_t* arguments, uint32_t argumentCount, std::vector<ccu::ccuobj::RelocEntry>& relocs)
{
    // 修改任何指令前先校验全部动作，避免后面的动作无效时，私有指令副本已经被部分改写。
    if ((actionCount != 0 && (!actions || !arguments)) || instructions.size() % kJitInstructionBytes != 0)
        return false;

    const size_t instructionCount = instructions.size() / kJitInstructionBytes;
    std::vector<uint8_t> targetSeen(instructionCount, 0);
    std::vector<uint8_t> operandSeen(instructionCount, 0);
    for (uint32_t index = 0; index < actionCount; ++index) {
        const ccu_jit_action_t& action = actions[index];
        if (action.kernel_index != kernelIndex || action.reserved != 0 ||
            action.source_instruction >= instructionCount || action.constant_instruction >= instructionCount ||
            action.target_instruction >= instructionCount || action.source_instruction >= action.target_instruction ||
            action.constant_instruction >= action.target_instruction || action.argument_index >= argumentCount ||
            action.sqe_argument_id >= kJitSqeArgumentSlots || targetSeen[action.target_instruction] != 0 ||
            operandSeen[action.target_instruction] != 0 || targetSeen[action.source_instruction] != 0 ||
            targetSeen[action.constant_instruction] != 0)
            return false;
        targetSeen[action.target_instruction] = 1;
        operandSeen[action.source_instruction] = 1;
        operandSeen[action.constant_instruction] = 1;

        const size_t sourceOffset = static_cast<size_t>(action.source_instruction) * kJitInstructionBytes;
        const size_t constantOffset = static_cast<size_t>(action.constant_instruction) * kJitInstructionBytes;
        const size_t targetOffset = static_cast<size_t>(action.target_instruction) * kJitInstructionBytes;
        const uint8_t* source = instructions.data() + sourceOffset;
        const uint8_t* constant = instructions.data() + constantOffset;
        const uint8_t* target = instructions.data() + targetOffset;
        if (!jitLoadShape(source, kJitLoadSqeArgsToXnCode) ||
            jitRead16(source + kJitSqeIdFieldOffset) != action.sqe_argument_id ||
            !jitLoadShape(constant, kJitLoadImdToXnCode) ||
            jitRead64(constant + kJitImmediateOffset) != action.expected_constant ||
            !jitLoadShape(target, kJitLoadXnAddCode))
            return false;

        const uint16_t sourceRegister = jitRegister(source, kJitRegisterFieldOffset);
        const uint16_t constantRegister = jitRegister(constant, kJitRegisterFieldOffset);
        const uint16_t addLeft = jitRegister(target, kJitAddSourceLeftOffset);
        const uint16_t addRight = jitRegister(target, kJitAddSourceRightOffset);
        if (!((addLeft == sourceRegister && addRight == constantRegister) ||
              (addRight == sourceRegister && addLeft == constantRegister)))
            return false;

        // 加法指令有三个 Xn relocation：目标寄存器和两个输入寄存器。改写后保留目标寄存器，
        // 新的立即数装载指令不再有两个输入字段。
        uint32_t targetRelocCount = 0;
        uint32_t targetDestinationRelocCount = 0;
        std::array<bool, 3> targetRelocFields{};
        for (const ccu::ccuobj::RelocEntry& reloc : relocs) {
            if (reloc.instrIdx != action.target_instruction)
                continue;
            ++targetRelocCount;
            if (reloc.pool != static_cast<uint8_t>(ccu::ccuobj::RelocPool::Xn) ||
                reloc.kind != static_cast<uint8_t>(ccu::ccuobj::RelocKind::AddBase) || reloc.channelArg != 0 ||
                reloc.reserved != 0)
                return false;
            if (reloc.byteOff == kJitRegisterFieldOffset)
                ++targetDestinationRelocCount;
            else if (reloc.byteOff == kJitAddSourceLeftOffset) {
                if (targetRelocFields[1])
                    return false;
                targetRelocFields[1] = true;
            } else if (reloc.byteOff == kJitAddSourceRightOffset) {
                if (targetRelocFields[2])
                    return false;
                targetRelocFields[2] = true;
            } else {
                return false;
            }
        }
        if (targetRelocCount != 3 || targetDestinationRelocCount != 1 || !targetRelocFields[1] || !targetRelocFields[2])
            return false;
    }

    // 所有动作都校验通过后才修改私有副本。新立即数等于本次 launch 参数值加上原加法中的编译期常量。
    for (uint32_t index = 0; index < actionCount; ++index) {
        const ccu_jit_action_t& action = actions[index];
        const size_t offset = static_cast<size_t>(action.target_instruction) * kJitInstructionBytes;
        const uint8_t* target = instructions.data() + offset;
        const uint16_t destination = jitRegister(target, kJitRegisterFieldOffset);
        const uint64_t immediate = arguments[action.argument_index] + action.expected_constant;
        std::fill(instructions.begin() + offset, instructions.begin() + offset + kJitInstructionBytes, 0);
        jitWrite16(
            instructions.data() + offset,
            static_cast<uint16_t>((kJitLoadInstructionType << kJitInstructionTypeShift) | kJitLoadImdToXnCode));
        jitWrite16(instructions.data() + offset + kJitRegisterFieldOffset, destination);
        jitWrite64(instructions.data() + offset + kJitImmediateOffset, immediate);
    }

    // 保留目标寄存器的 relocation，以便继续应用寄存器基址；只删除改写后已不存在的两个源操作数 relocation。
    relocs.erase(
        std::remove_if(
            relocs.begin(), relocs.end(),
            [&](const ccu::ccuobj::RelocEntry& reloc) {
                if (reloc.byteOff == kJitRegisterFieldOffset)
                    return false;
                for (uint32_t index = 0; index < actionCount; ++index)
                    if (reloc.instrIdx == actions[index].target_instruction)
                        return true;
                return false;
            }),
        relocs.end());
    return true;
}

} // namespace ccu::runtime::detail

#endif // CCU_EXPERIMENTAL_DETAIL_JIT_PATCH_H
