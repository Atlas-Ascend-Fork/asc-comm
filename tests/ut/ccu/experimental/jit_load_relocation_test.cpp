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
#include <vector>

TEST(JitArgumentPlan, RejectConflictingRelocation)
{
    namespace jit = ccu::runtime::detail;
    namespace reloc = ccu::ccuobj;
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
