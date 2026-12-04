/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_EXPERIMENTAL_DETAIL_CCU_ELF_METADATA_H
#define CCU_EXPERIMENTAL_DETAIL_CCU_ELF_METADATA_H

#include <climits>
#include <cstddef>
#include <cstdint>

namespace ccu::experimental::detail {

struct CcuElfMetadata {
    uint32_t kernelType = 0;
    uint32_t instructionCount = 0;
    uint32_t missionStart = 0;
    uint32_t missionCount = 0;
    uint32_t loadOffset = 0;
    uint32_t entryOffset = 0;
    uint32_t missionId = 0;
    uint32_t maxArgs = 0;
    uint32_t sensitiveMasked = 0;
};

namespace ccuElfMetadataDetail {

constexpr uint16_t kKernelType = 0x0101;
constexpr uint16_t kInstructionCount = 0x0201;
constexpr uint16_t kMissionStart = 0x0202;
constexpr uint16_t kMissionCount = 0x0203;
constexpr uint16_t kLoadOffset = 0x0204;
constexpr uint16_t kEntryOffset = 0x0205;
constexpr uint16_t kMissionId = 0x0206;
constexpr uint16_t kMaxArgs = 0x0207;
constexpr uint16_t kSensitiveMasked = 0x0208;
constexpr uint16_t kRela = 0x0209;
constexpr size_t kTlvHeaderSize = 2 * sizeof(uint16_t);
constexpr size_t kU32Size = sizeof(uint32_t);
constexpr size_t kBoolSize = sizeof(uint8_t);
constexpr size_t kRelaSize = 3 * sizeof(uint64_t);
// Matches KERNEL_FUNCTION_TYPE_CCU in the Ascend metadata definition.
constexpr uint32_t kCcuKernelType = 8;

enum SeenField : uint32_t {
    kSeenKernelType = 1u << 0,
    kSeenInstructionCount = 1u << 1,
    kSeenMissionStart = 1u << 2,
    kSeenMissionCount = 1u << 3,
    kSeenLoadOffset = 1u << 4,
    kSeenEntryOffset = 1u << 5,
    kSeenMissionId = 1u << 6,
    kSeenMaxArgs = 1u << 7,
    kSeenSensitiveMasked = 1u << 8,
};

inline uint16_t read16(const uint8_t* data)
{
    return static_cast<uint16_t>(data[0]) | static_cast<uint16_t>(data[1]) << CHAR_BIT;
}

inline uint32_t read32(const uint8_t* data)
{
    uint32_t value = 0;
    for (size_t index = 0; index < sizeof(value); ++index)
        value |= static_cast<uint32_t>(data[index]) << (index * CHAR_BIT);
    return value;
}

} // namespace ccuElfMetadataDetail

inline bool parseCcuElfMetadata(const uint8_t* bytes, size_t size, CcuElfMetadata& out)
{
    using namespace ccuElfMetadataDetail;
    if (!bytes || size == 0)
        return false;

    CcuElfMetadata parsed;
    uint32_t seen = 0;
    size_t offset = 0;
    while (offset < size) {
        if (size - offset < kTlvHeaderSize)
            return false;
        const uint16_t type = read16(bytes + offset);
        const uint16_t length = read16(bytes + offset + sizeof(uint16_t));
        offset += kTlvHeaderSize;
        if (length > size - offset)
            return false;
        const bool known = type == kKernelType || type == kInstructionCount || type == kMissionStart ||
                           type == kMissionCount || type == kLoadOffset || type == kEntryOffset || type == kMissionId ||
                           type == kMaxArgs || type == kSensitiveMasked || type == kRela;
        if (!known) {
            offset += length;
            continue;
        }
        if (type == kRela) {
            if (length != kRelaSize)
                return false;
            offset += length;
            continue;
        }
        const size_t expectedLength = type == kSensitiveMasked ? kBoolSize : kU32Size;
        if (length != expectedLength)
            return false;
        const uint32_t value = type == kSensitiveMasked ? bytes[offset] : read32(bytes + offset);
        if (type == kSensitiveMasked && value > 1)
            return false;
        uint32_t seenField = 0;
        if (type == kKernelType) {
            seenField = kSeenKernelType;
            parsed.kernelType = value;
        } else if (type == kInstructionCount) {
            seenField = kSeenInstructionCount;
            parsed.instructionCount = value;
        } else if (type == kMissionStart) {
            seenField = kSeenMissionStart;
            parsed.missionStart = value;
        } else if (type == kMissionCount) {
            seenField = kSeenMissionCount;
            parsed.missionCount = value;
        } else if (type == kLoadOffset) {
            seenField = kSeenLoadOffset;
            parsed.loadOffset = value;
        } else if (type == kEntryOffset) {
            seenField = kSeenEntryOffset;
            parsed.entryOffset = value;
        } else if (type == kMissionId) {
            seenField = kSeenMissionId;
            parsed.missionId = value;
        } else if (type == kMaxArgs) {
            seenField = kSeenMaxArgs;
            parsed.maxArgs = value;
        } else {
            seenField = kSeenSensitiveMasked;
            parsed.sensitiveMasked = value;
        }
        if ((seen & seenField) != 0)
            return false;
        seen |= seenField;
        offset += length;
    }

    constexpr uint32_t kRequired =
        kSeenKernelType | kSeenInstructionCount | kSeenMissionStart | kSeenMissionCount | kSeenMaxArgs;
    if ((seen & kRequired) != kRequired || parsed.kernelType != kCcuKernelType || parsed.instructionCount == 0 ||
        parsed.missionCount == 0 || parsed.missionStart > parsed.instructionCount ||
        parsed.missionCount > parsed.instructionCount - parsed.missionStart)
        return false;
    out = parsed;
    return true;
}

} // namespace ccu::experimental::detail

#endif // CCU_EXPERIMENTAL_DETAIL_CCU_ELF_METADATA_H
