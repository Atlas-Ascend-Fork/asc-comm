/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "src/ccu/experimental/detail/jit_patch.h"

#include <gtest/gtest.h>
#include <limits>
#include <vector>

TEST(JitArgumentPlan, RejectConflictingRelocation)
{
    namespace jit = ccu::runtime::detail;
    namespace reloc = ccu::reloc;
    constexpr uint16_t registerId = 7;
    constexpr uint64_t argumentValue = 12;
    std::vector<uint8_t> original(jit::kJitInstructionBytes, 0);
    original[0] = static_cast<uint8_t>(jit::kJitLoadImdToXnCode);
    original[jit::kJitRegisterFieldOffset] = registerId;
    ccu_jit_action_t action{};
    action.expected_register = registerId;
    reloc::RelocEntry entry{};
    entry.byteOff = jit::kJitRegisterFieldOffset;
    entry.pool = static_cast<uint8_t>(reloc::RelocPool::Xn);
    entry.kind = static_cast<uint8_t>(reloc::RelocKind::AddBase);
    auto valid = original;
    EXPECT_TRUE(jit::applyJitArgLoadActions(valid, 0, &action, 1, &argumentValue, 1, &entry, 1));
    EXPECT_TRUE(jit::read64(valid.data() + jit::kJitImmediateOffset) == argumentValue);

    // 允许的Xn修正与恶意立即数重定位同时存在时，必须整批拒绝且不填JIT值。
    for (auto kind :
         {reloc::RelocKind::VarBackingAddr, reloc::RelocKind::CcuResSpaceToken, reloc::RelocKind::MemToken}) {
        reloc::RelocEntry conflict = entry;
        conflict.kind = static_cast<uint8_t>(kind);
        conflict.byteOff = jit::kJitImmediateOffset;
        const reloc::RelocEntry entries[] = {entry, conflict};
        auto rejected = original;
        EXPECT_TRUE(!jit::applyJitArgLoadActions(rejected, 0, &action, 1, &argumentValue, 1, entries, 2));
        EXPECT_TRUE(rejected == original);
        // 从目标寄存器位置开始的8字节写入同样重叠，不能仅检查起点>=立即数偏移。
        conflict.byteOff = jit::kJitRegisterFieldOffset;
        EXPECT_TRUE(!jit::applyJitArgLoadActions(rejected, 0, &action, 1, &argumentValue, 1, &conflict, 1));
        EXPECT_TRUE(rejected == original);
    }
}

TEST(JitArgumentPlan, ValidateRelocationsForAllJitLoadsBeforeWriting)
{
    namespace jit = ccu::runtime::detail;
    namespace reloc = ccu::reloc;
    // 两个 JIT 入口的顺序与重定位表不同，中间还有非 JIT 指令。
    const ccu_jit_action_t actions[] = {{0, 2, 0, 7, 0}, {0, 0, 1, 9, 0}};
    const uint64_t arguments[] = {12, 4};
    std::vector<uint8_t> original(3 * jit::kJitInstructionBytes, 0);
    for (const auto& action : actions) {
        const auto offset = action.instruction * jit::kJitInstructionBytes;
        original[offset] = jit::kJitLoadImdToXnCode;
        original[offset + jit::kJitRegisterFieldOffset] = static_cast<uint8_t>(action.expected_register);
    }
    const reloc::RelocEntry xn{
        0,
        jit::kJitRegisterFieldOffset,
        static_cast<uint8_t>(reloc::RelocPool::Xn),
        static_cast<uint8_t>(reloc::RelocKind::AddBase),
        0,
        0};
    reloc::RelocEntry entries[] = {xn, xn, xn, xn};
    entries[1].instrIdx = 1;
    entries[1].byteOff = jit::kJitImmediateOffset;
    entries[1].kind = static_cast<uint8_t>(reloc::RelocKind::MemToken);
    entries[2].instrIdx = 2;
    // 非目标记录不能越界访问标记表，其合法性由重定位阶段负责。
    entries[3].instrIdx = std::numeric_limits<uint32_t>::max();
    auto code = original;
    ASSERT_TRUE(jit::applyJitArgLoadActions(code, 0, actions, 2, arguments, 2, entries, 4));
    auto expected = original;
    jit::write64(expected.data() + jit::kJitImmediateOffset, arguments[1]);
    jit::write64(expected.data() + 2 * jit::kJitInstructionBytes + jit::kJitImmediateOffset, arguments[0]);
    EXPECT_EQ(code, expected);

    // 只在最后一条记录引入冲突，任何一个入口不合法都不能部分写入。
    for (const auto& action : actions) {
        entries[3] = xn;
        entries[3].instrIdx = action.instruction;
        entries[3].pool = static_cast<uint8_t>(reloc::RelocPool::Gsa);
        code = original;
        EXPECT_FALSE(jit::applyJitArgLoadActions(code, 0, actions, 2, arguments, 2, entries, 4));
        EXPECT_EQ(code, original);
        entries[3].pool = xn.pool;
        entries[3].byteOff = jit::kJitImmediateOffset;
        EXPECT_FALSE(jit::applyJitArgLoadActions(code, 0, actions, 2, arguments, 2, entries, 4));
        EXPECT_EQ(code, original);
    }
}

TEST(JitArgumentPlan, ValidateSingleJitLoadWithoutRelocations)
{
    namespace jit = ccu::runtime::detail;
    std::vector<uint8_t> code(jit::kJitInstructionBytes, 0);
    code[0] = jit::kJitLoadImdToXnCode;
    const auto original = code;
    ccu_jit_action_t action{};
    const uint64_t value = 8;
    EXPECT_TRUE(jit::applyJitArgLoadActions(code, 0, nullptr, 0, nullptr, 0, nullptr, 0));
    EXPECT_FALSE(jit::applyJitArgLoadActions(code, 0, &action, 1, &value, 1, nullptr, 1));
    action.expected_register = 7;
    EXPECT_FALSE(jit::applyJitArgLoadActions(code, 0, &action, 1, &value, 1, nullptr, 0));
    EXPECT_EQ(code, original);

    action.expected_register = 0;
    ASSERT_TRUE(jit::applyJitArgLoadActions(code, 0, &action, 1, &value, 1, nullptr, 0));
    EXPECT_EQ(jit::read64(code.data() + jit::kJitImmediateOffset), value);
}
