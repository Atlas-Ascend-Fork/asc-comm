/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu/experimental/detail/ccu_elf_resources.h"
#include <gtest/gtest.h>

namespace {
using namespace ccu::experimental::detail;
void setResourceWord(std::vector<uint8_t>& bytes, resource_detail::Field field, uint32_t value)
{
    for (size_t byte = 0; byte < sizeof(value); ++byte)
        bytes[field * resource_detail::kWordSize + byte] = static_cast<uint8_t>(value >> (byte * CHAR_BIT));
}
std::vector<uint8_t> makeResources()
{
    using namespace resource_detail;
    std::vector<uint8_t> bytes(kHeaderSize + 1 + kRecordSize, 0);
    setResourceWord(bytes, Version, kVersion);
    setResourceWord(bytes, VarCount, 1);
    setResourceWord(bytes, NameSize, 1);
    setResourceWord(bytes, RelocationCount, 1);
    setResourceWord(bytes, RelocationSize, kRecordSize);
    bytes[kHeaderSize] = 'k';
    constexpr uint16_t destinationRegisterOffset = sizeof(uint16_t);
    write16(bytes.data() + kHeaderSize + 1 + offsetof(ccu::reloc::RelocEntry, byteOff), destinationRegisterOffset);
    return bytes;
}
} // namespace

TEST(ElfKernelResources, DecodeCountsAndRelocation)
{
    auto bytes = makeResources();
    KernelResources parsed;
    ASSERT_TRUE(parseKernelResources(bytes.data(), bytes.size(), 1, parsed));
    EXPECT_EQ(parsed.name, "k");
    EXPECT_EQ(parsed.varCount, 1u);
    ASSERT_EQ(parsed.relocations.size(), 1u);
    EXPECT_EQ(parsed.relocations[0].pool, static_cast<uint8_t>(ccu::reloc::RelocPool::Xn));
}

TEST(ElfKernelResources, RejectTruncationAndInvalidRelocationAtomically)
{
    using namespace resource_detail;
    const auto valid = makeResources();
    KernelResources parsed;
    parsed.name = "unchanged";
    for (size_t size = 0; size < valid.size(); ++size) {
        EXPECT_FALSE(parseKernelResources(valid.data(), size, 1, parsed));
        EXPECT_EQ(parsed.name, "unchanged");
    }
    for (Field field : {Version, NameSize, RelocationCount, RelocationSize}) {
        auto bytes = valid;
        setResourceWord(bytes, field, UINT32_MAX);
        EXPECT_FALSE(parseKernelResources(bytes.data(), bytes.size(), 1, parsed));
        EXPECT_EQ(parsed.name, "unchanged");
    }
    auto bytes = valid;
    const size_t record = kHeaderSize + 1;
    bytes[record + offsetof(ccu::reloc::RelocEntry, instrIdx)] = 1;
    EXPECT_FALSE(parseKernelResources(bytes.data(), bytes.size(), 1, parsed));
    bytes = valid;
    bytes[record + offsetof(ccu::reloc::RelocEntry, byteOff)] = kInstructionBytes;
    EXPECT_FALSE(parseKernelResources(bytes.data(), bytes.size(), 1, parsed));
    bytes = valid;
    bytes[record + offsetof(ccu::reloc::RelocEntry, pool)] = UINT8_MAX;
    EXPECT_FALSE(parseKernelResources(bytes.data(), bytes.size(), 1, parsed));
    EXPECT_EQ(parsed.name, "unchanged");
}
