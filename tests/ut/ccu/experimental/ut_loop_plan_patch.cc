/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu/experimental/detail/loop_plan_patch.h"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <vector>

namespace ccu::experimental::detail {
namespace {

// 造一条 64 字节 entry：kernelIndex、targetInstrIdx、fieldCount、placeholder、
// fields[3]。数值字段用小端写。
std::vector<uint8_t> makeEntry(
    uint32_t kernelIndex, uint32_t targetInstr, uint32_t fieldCount, uint64_t placeholder,
    const std::vector<std::array<uint32_t, 4>>& fields) // argIdx,constant,bitWidth,shift
{
    std::vector<uint8_t> entry(64, 0);
    auto put32 = [&](size_t off, uint32_t v) { std::memcpy(entry.data() + off, &v, 4); };
    put32(0, kernelIndex);
    put32(4, targetInstr);
    put32(8, fieldCount);
    std::memcpy(entry.data() + 16, &placeholder, 8);
    for (size_t j = 0; j < fields.size() && j < 3; ++j) {
        const size_t off = 24 + j * 12;
        put32(off, fields[j][0]);                            // argIdx
        put32(off + 4, fields[j][1]);                        // constant
        entry[off + 8] = static_cast<uint8_t>(fields[j][2]); // bitWidth
        entry[off + 9] = static_cast<uint8_t>(fields[j][3]); // shift
    }
    return entry;
}

// 造一个含 0x020A TLV 的 metadata（前面垫几条标量 TLV 再放 loop plan）
std::vector<uint8_t> makeMetadata(const std::vector<std::vector<uint8_t>>& entries)
{
    std::vector<uint8_t> meta;
    auto put16 = [&](uint16_t v) {
        meta.push_back(static_cast<uint8_t>(v & 0xFF));
        meta.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i)
            meta.push_back(static_cast<uint8_t>(v >> (i * 8)));
    };
    // 先放一条假的 kernel type TLV（0x0101, length=4, value=0）
    put16(0x0101);
    put16(4);
    put32(0);
    // loop plan TLV：type=0x020A, length=4+N*64, value=count+entries
    const uint32_t count = static_cast<uint32_t>(entries.size());
    const uint16_t valueSize = static_cast<uint16_t>(4 + count * 64);
    put16(0x020A);
    put16(valueSize);
    put32(count);
    for (const auto& e : entries)
        meta.insert(meta.end(), e.begin(), e.end());
    return meta;
}

// 造一条 LoadImdToXn 指令（32 字节）
std::vector<uint8_t> makeLoadImdToXn(uint16_t xnId, uint64_t immediate)
{
    std::vector<uint8_t> instr(32, 0);
    // header: type=0(4bit) code=3(11bit) → 0x0003
    uint16_t header = 3; // code=3, type=0
    std::memcpy(instr.data(), &header, 2);
    std::memcpy(instr.data() + 2, &xnId, 2);
    std::memcpy(instr.data() + 4, &immediate, 8);
    return instr;
}

TEST(LoopPlanPatch, FindTlv)
{
    auto e = makeEntry(0, 0, 2, 0x200000, {{0xFFFFFFFF, 256, 32, 13}, {2, 0, 13, 0}});
    auto meta = makeMetadata({e});
    auto view = findLoopPlanTlv(meta.data(), meta.size());
    EXPECT_EQ(view.entryCount, 1u);
    EXPECT_NE(view.entries, nullptr);
}

TEST(LoopPlanPatch, FindTlvEmpty)
{
    std::vector<uint8_t> meta;
    // 没有 loop plan TLV
    meta.resize(8, 0);
    auto view = findLoopPlanTlv(meta.data(), meta.size());
    EXPECT_EQ(view.entryCount, 0u);
}

TEST(LoopPlanPatch, ApplyPatch)
{
    auto e = makeEntry(0, 0, 2, 0x200000, {{0xFFFFFFFF, 256, 32, 13}, {2, 0, 13, 0}});
    auto meta = makeMetadata({e});
    auto view = findLoopPlanTlv(meta.data(), meta.size());

    std::vector<uint8_t> instr = makeLoadImdToXn(4, 0x200000);
    uint64_t args[] = {0, 0, 100}; // arg[2] = 100
    EXPECT_TRUE(applyLoopPlanPatches(instr, view, args, 3));
    // 256<<13 | 100 = 0x200000 + 0x64 = 0x200064
    uint64_t patched;
    std::memcpy(&patched, instr.data() + 4, 8);
    EXPECT_EQ(patched, 0x200000 + 100);
}

TEST(LoopPlanPatch, BadValueRejected)
{
    auto e = makeEntry(0, 0, 2, 0x200000, {{0xFFFFFFFF, 256, 32, 13}, {2, 0, 13, 0}});
    auto meta = makeMetadata({e});
    auto view = findLoopPlanTlv(meta.data(), meta.size());

    std::vector<uint8_t> instr = makeLoadImdToXn(4, 0x200000);
    uint64_t args[] = {0, 0, 8192}; // 超出 13 位上限 8191
    EXPECT_FALSE(applyLoopPlanPatches(instr, view, args, 3));
    // 微码不应被修改
    uint64_t unchanged;
    std::memcpy(&unchanged, instr.data() + 4, 8);
    EXPECT_EQ(unchanged, 0x200000);
}

TEST(LoopPlanPatch, PlaceholderMismatch)
{
    auto e = makeEntry(0, 0, 2, 0x200000, {{0xFFFFFFFF, 256, 32, 13}, {2, 0, 13, 0}});
    auto meta = makeMetadata({e});
    auto view = findLoopPlanTlv(meta.data(), meta.size());

    // 指令的立即数不是 entry 声明的占位值 → 拒绝
    std::vector<uint8_t> instr = makeLoadImdToXn(4, 0xDEAD);
    uint64_t args[] = {0, 0, 100};
    EXPECT_FALSE(applyLoopPlanPatches(instr, view, args, 3));
}

TEST(LoopPlanPatch, FullWidthFieldAccepted)
{
    // bitWidth=64：全范围都合法，不做 1<<64 的 UB 移位比较。
    auto e = makeEntry(0, 0, 1, 0, {{0xFFFFFFFF, 0xFFFFFFFF, 64, 0}});
    auto meta = makeMetadata({e});
    auto view = findLoopPlanTlv(meta.data(), meta.size());

    std::vector<uint8_t> instr = makeLoadImdToXn(4, 0);
    uint64_t args[] = {0, 0, 0}; // 无 jit 参数（纯常量字段）
    EXPECT_TRUE(applyLoopPlanPatches(instr, view, args, 0));
}

TEST(LoopPlanPatch, TruncatedTlvRejected)
{
    // TLV 存在但长度不够——必须返回 invalid=true，不是静默跳过。
    std::vector<uint8_t> meta;
    auto put16 = [&](uint16_t v) {
        meta.push_back(static_cast<uint8_t>(v & 0xFF));
        meta.push_back(static_cast<uint8_t>(v >> 8));
    };
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i)
            meta.push_back(static_cast<uint8_t>(v >> (i * 8)));
    };
    // 写一个声称 2 条 entry 但实际只有 1 条空间的 TLV。
    put16(0x020A);
    put16(static_cast<uint16_t>(4 + 1 * 64)); // 声称长度 = 4 + 1*64
    put32(2);                                 // 但 entry_count = 2（不够）
    meta.resize(meta.size() + 64, 0);         // 只提供 1 条的空间

    auto view = findLoopPlanTlv(meta.data(), meta.size());
    EXPECT_TRUE(view.invalid);
    EXPECT_EQ(view.entries, nullptr); // entries 不应被填充
}

TEST(LoopPlanPatch, ValidTlvNotInvalid)
{
    auto e = makeEntry(0, 0, 2, 0x200000, {{0xFFFFFFFF, 256, 32, 13}, {2, 0, 13, 0}});
    auto meta = makeMetadata({e});
    auto view = findLoopPlanTlv(meta.data(), meta.size());
    EXPECT_FALSE(view.invalid);
    EXPECT_EQ(view.entryCount, 1u);
}

TEST(LoopPlanPatch, AbsentTlvNotInvalid)
{
    std::vector<uint8_t> meta(8, 0); // 没有 0x020A TLV
    auto view = findLoopPlanTlv(meta.data(), meta.size());
    EXPECT_FALSE(view.invalid);
    EXPECT_EQ(view.entryCount, 0u);
}

} // namespace
} // namespace ccu::experimental::detail

int main(int argc, char** argv)
{
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
