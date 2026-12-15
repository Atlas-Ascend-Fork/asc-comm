/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_EXPERIMENTAL_DETAIL_LOOP_PLAN_PATCH_H
#define CCU_EXPERIMENTAL_DETAIL_LOOP_PLAN_PATCH_H

#include "byte_order.h"
#include "ccu_elf_metadata.h"
#include "jit_patch.h"

#include <climits>
#include <cstdint>
#include <vector>

namespace ccu::experimental::detail {

// 每条 entry 的 64 字节磁盘布局，与 ccuc 的 CcuobjFormat.h JitLoopPlanEntry 一致。
// 字段全按小端读取（byte_order.h 的 read16/read32/read64）；位宽和移位全部
// 来自编译器写入的逐字段说明，这里不含任何 loop 专属的位表。
namespace loop_plan_detail {

constexpr size_t kEntrySize = 64;
// JitLoopPlanEntry 内本文件消费的字段偏移（小端磁盘布局；
// kernelIndex 由生产侧按 kernel 过滤，这里不读）。
constexpr size_t kTargetInstrOffset = 4;
constexpr size_t kFieldCountOffset = 8;
constexpr size_t kPlaceholderOffset = 16;
constexpr size_t kFieldOffset = 24; // fields[3] 在 entry 里的起始偏移
// JitPackField（字段描述符）内的偏移：argIdx(4B) + constant(4B) + bitWidth(1B) + shift(1B)。
constexpr size_t kFieldSize = 12;
constexpr size_t kArgIdxInFieldOffset = 0;
constexpr size_t kConstantInFieldOffset = 4;
constexpr size_t kBitWidthInFieldOffset = 8;
constexpr size_t kShiftInFieldOffset = 9;
// 一条 entry 最多带 3 个字段描述符。
constexpr uint32_t kMaxFieldCount = 3;
// u64 立即数的总位数，字段位宽与移位的上界。
constexpr uint32_t kBitsPerU64 = CHAR_BIT * sizeof(uint64_t);
constexpr uint32_t kConstSlotMarker = 0xFFFFFFFF; // argIdx 的常量标记
constexpr uint16_t kLoopPlanTlvType = 0x020A;
constexpr size_t kLoopPlanCountOffset = 0; // entry_count 在 TLV value 里的偏移
constexpr size_t kLoopPlanEntriesOffset = 4;

// 指令格式常量统一使用 jit_patch.h 的定义（kJitInstructionBytes 等），
// 本头文件不再重复定义。立即数偏移和 header 读取也复用 jit_patch.h。

} // namespace loop_plan_detail

/// 从 metadata 里扫描 0x020A TLV，返回该 kernel 的全部 loop plan 条目视图。
/// 返回的指针指向 metadata 原始字节（零拷贝）；没有 loop plan 时条目数为零。
/// 指针的生命周期与 metadata 字节一致（由 descriptor 持有）。
struct LoopPlanView {
    const uint8_t* entries = nullptr;
    uint32_t entryCount = 0;
    // true 表示扫到了 0x020A TLV 但长度/条目校验失败（截断或损坏）。
    // 与"TLV 不存在"必须区分：存在但损坏意味着微码里有占位值等着
    // 修正，注册必须拒绝而不是静默跳过补丁。
    bool invalid = false;
};

inline LoopPlanView findLoopPlanTlv(const uint8_t* metadata, size_t metadataSize)
{
    using namespace loop_plan_detail;
    using namespace ccuElfMetadataDetail;
    LoopPlanView result;
    if (!metadata || metadataSize < kTlvHeaderSize)
        return result;
    size_t offset = 0;
    while (offset + kTlvHeaderSize <= metadataSize) {
        const uint16_t type = read16(metadata + offset);
        const uint16_t length = read16(metadata + offset + sizeof(uint16_t));
        offset += kTlvHeaderSize;
        if (length > metadataSize - offset) {
            result.invalid = true; // TLV 头声称的长度超出 metadata 边界
            return result;
        }
        if (type == kLoopPlanTlvType) {
            if (length < kLoopPlanCountOffset + sizeof(uint32_t)) {
                result.invalid = true; // TLV 存在但没有完整的 entry_count
                return result;
            }
            result.entryCount = read32(metadata + offset + kLoopPlanCountOffset);
            const size_t entriesBytes = static_cast<size_t>(result.entryCount) * kEntrySize;
            if (length < kLoopPlanEntriesOffset + entriesBytes) {
                result.invalid = true; // 条目字节数不够 entryCount × 64
                return result;
            }
            result.entries = metadata + offset + kLoopPlanEntriesOffset;
            return result;
        }
        offset += length;
    }
    return result;
}

namespace loop_plan_detail {

/// 从 64 字节 entry 里解析出一条补丁的静态信息（不含 launch 实参的值）。
/// 两阶段协议共用：阶段一做校验时调用取字段元数据，阶段二做拼装时调用取位宽/移位。
struct ParsedEntry {
    uint32_t targetInstrIdx;
    uint32_t fieldCount;
    uint64_t placeholder;
};

inline ParsedEntry parseEntryHeader(const uint8_t* entry)
{
    ParsedEntry parsed;
    parsed.targetInstrIdx = read32(entry + kTargetInstrOffset);
    parsed.fieldCount = read32(entry + kFieldCountOffset);
    parsed.placeholder = read64(entry + kPlaceholderOffset);
    return parsed;
}

/// 取第 j 个字段的描述符值：argIdx（或常量标记）、常量值、位宽、移位。
struct ParsedField {
    uint32_t argIdx;
    uint32_t constant;
    uint8_t bitWidth;
    uint8_t shift;
};

inline ParsedField parseField(const uint8_t* entry, uint32_t fieldIndex)
{
    const uint8_t* field = entry + kFieldOffset + fieldIndex * kFieldSize;
    ParsedField parsed;
    parsed.argIdx = read32(field + kArgIdxInFieldOffset);
    parsed.constant = read32(field + kConstantInFieldOffset);
    parsed.bitWidth = field[kBitWidthInFieldOffset];
    parsed.shift = field[kShiftInFieldOffset];
    return parsed;
}

/// 按字段描述符取本次 launch 的实际值（常量槽取 constant，实参槽取 taskArgs[argIdx]）。
inline uint64_t fieldValue(const ParsedField& field, const uint64_t* taskArgs)
{
    return field.argIdx == kConstSlotMarker ? field.constant : taskArgs[field.argIdx];
}

/// 校验一条 entry 的所有字段描述符。任何一项不过返回 false。
inline bool validateEntryFields(
    const ParsedEntry& header, const uint8_t* entry, const uint64_t* taskArgs, uint32_t taskArgCount)
{
    for (uint32_t j = 0; j < header.fieldCount; ++j) {
        const ParsedField field = parseField(entry, j);
        if (field.argIdx != kConstSlotMarker && field.argIdx >= taskArgCount)
            return false;
        if (field.bitWidth == 0 || field.bitWidth > kBitsPerU64 ||
            static_cast<uint32_t>(field.shift) + field.bitWidth > kBitsPerU64)
            return false;
        const uint64_t value = fieldValue(field, taskArgs);
        // bitWidth=kBitsPerU64 时移位 1<<64 是 UB，全范围都合法，直接通过。
        if (field.bitWidth < kBitsPerU64 && value >= (uint64_t(1) << field.bitWidth))
            return false; // 超出该字段声明的位数
    }
    return true;
}

} // namespace loop_plan_detail

/// 在任务私有的微码副本上应用 loop plan 补丁。两阶段协议：先校验全部
/// 条目（目标指令形态、占位值、字段位宽/实参索引/值域），任何一条不过就
/// 整体返回 false、一个字节不动；全过了才逐条拼装新的 64 位立即数写回。
inline bool applyLoopPlanPatches(
    std::vector<uint8_t>& instrBytes, const LoopPlanView& plan, const uint64_t* taskArgs, uint32_t taskArgCount)
{
    using namespace loop_plan_detail;
    // 指令格式常量定义在 jit_patch.h 的 ccu::runtime::detail 命名空间里。
    using ccu::runtime::detail::jitLoadShape;
    using ccu::runtime::detail::kJitImmediateOffset;
    using ccu::runtime::detail::kJitInstructionBytes;
    using ccu::runtime::detail::kJitLoadImdToXnCode;
    if (plan.entryCount == 0)
        return true;
    if (!plan.entries || !taskArgs)
        return false;

    const size_t instrCount = instrBytes.size() / kJitInstructionBytes;
    if (instrBytes.size() % kJitInstructionBytes != 0)
        return false;

    // 阶段一：全部校验，不写一个字节。
    for (uint32_t i = 0; i < plan.entryCount; ++i) {
        const uint8_t* entry = plan.entries + static_cast<size_t>(i) * kEntrySize;
        const ParsedEntry header = parseEntryHeader(entry);
        if (header.targetInstrIdx >= instrCount || header.fieldCount == 0 || header.fieldCount > kMaxFieldCount)
            return false;
        if (!validateEntryFields(header, entry, taskArgs, taskArgCount))
            return false;
        // 校验目标指令确实是 LoadImdToXn 且立即数等于占位值（jit_patch.h 的形态检查）。
        const size_t instrOffset = static_cast<size_t>(header.targetInstrIdx) * kJitInstructionBytes;
        if (!jitLoadShape(instrBytes.data() + instrOffset, kJitLoadImdToXnCode))
            return false;
        const uint64_t currentImmediate = read64(instrBytes.data() + instrOffset + kJitImmediateOffset);
        if (currentImmediate != header.placeholder)
            return false;
    }

    // 阶段二：逐条拼装并写回（全部校验已过，不会失败）。
    for (uint32_t i = 0; i < plan.entryCount; ++i) {
        const uint8_t* entry = plan.entries + static_cast<size_t>(i) * kEntrySize;
        const ParsedEntry header = parseEntryHeader(entry);
        uint64_t result = 0;
        for (uint32_t j = 0; j < header.fieldCount; ++j) {
            const ParsedField field = parseField(entry, j);
            result |= fieldValue(field, taskArgs) << field.shift;
        }
        const size_t immediateOffset =
            static_cast<size_t>(header.targetInstrIdx) * kJitInstructionBytes + kJitImmediateOffset;
        write64(instrBytes.data() + immediateOffset, result);
    }
    return true;
}

} // namespace ccu::experimental::detail

#endif // CCU_EXPERIMENTAL_DETAIL_LOOP_PLAN_PATCH_H
