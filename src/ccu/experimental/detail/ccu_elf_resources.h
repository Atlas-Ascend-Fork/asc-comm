/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_LOADER_CCU_ELF_RESOURCES_H
#define CCU_LOADER_CCU_ELF_RESOURCES_H

#include "byte_order.h"
#include "ccu_reloc_format.h"
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ccu::experimental::detail {

// 每个kernel独立保存资源需求；重定位继续沿用已部署的资源修正语义。
struct KernelResources {
    uint32_t channelCount = 0;
    uint32_t varCount = 0;
    uint32_t eventCount = 0;
    uint32_t localAddrCount = 0;
    uint32_t remoteAddrCount = 0;
    uint32_t msCount = 0;
    uint32_t executorCount = 0;
    std::string name;
    std::vector<ccu::reloc::RelocEntry> relocations;
};

namespace resource_detail {
constexpr uint32_t kVersion = 1;
constexpr size_t kWordSize = sizeof(uint32_t);
enum Field : size_t {
    Version,
    ChannelCount,
    VarCount,
    EventCount,
    LocalAddrCount,
    RemoteAddrCount,
    MsCount,
    ExecutorCount,
    NameSize,
    RelocationCount,
    RelocationSize,
    FieldCount
};
constexpr size_t kHeaderSize = FieldCount * kWordSize;
constexpr size_t kRecordSize = sizeof(ccu::reloc::RelocEntry);
constexpr size_t kInstructionBytes = 32;
constexpr size_t kResourceFieldBytes = sizeof(uint16_t);
constexpr size_t kImmediateFieldBytes = sizeof(uint64_t);
} // namespace resource_detail

// 全部按小端解码，不依赖输入地址对齐；失败时不返回部分可用的资源记录。
inline bool parseKernelResources(const uint8_t* data, size_t size, uint32_t instructionCount, KernelResources& out)
{
    using namespace resource_detail;
    using ccu::experimental::detail::read16;
    using ccu::experimental::detail::read32;
    if (!data || size < kHeaderSize)
        return false;
    auto field = [&](Field index) { return read32(data + index * kWordSize); };
    if (field(Version) != kVersion || field(RelocationSize) != kRecordSize)
        return false;
    const size_t nameSize = field(NameSize);
    const size_t count = field(RelocationCount);
    if (nameSize > size - kHeaderSize)
        return false;
    const size_t remaining = size - kHeaderSize - nameSize;
    if (count > remaining / kRecordSize || count * kRecordSize != remaining)
        return false;
    KernelResources parsed;
    parsed.channelCount = field(ChannelCount);
    parsed.varCount = field(VarCount);
    parsed.eventCount = field(EventCount);
    parsed.localAddrCount = field(LocalAddrCount);
    parsed.remoteAddrCount = field(RemoteAddrCount);
    parsed.msCount = field(MsCount);
    parsed.executorCount = field(ExecutorCount);
    parsed.name.assign(reinterpret_cast<const char*>(data + kHeaderSize), nameSize);
    if (parsed.name.empty() || parsed.name.find('\0') != std::string::npos)
        return false;
    parsed.relocations.reserve(count);
    for (size_t index = 0; index < count; ++index) {
        const uint8_t* raw = data + kHeaderSize + nameSize + index * kRecordSize;
        ccu::reloc::RelocEntry entry{};
        entry.instrIdx = read32(raw + offsetof(ccu::reloc::RelocEntry, instrIdx));
        entry.byteOff = read16(raw + offsetof(ccu::reloc::RelocEntry, byteOff));
        entry.pool = raw[offsetof(ccu::reloc::RelocEntry, pool)];
        entry.kind = raw[offsetof(ccu::reloc::RelocEntry, kind)];
        entry.channelArg = read16(raw + offsetof(ccu::reloc::RelocEntry, channelArg));
        entry.reserved = read16(raw + offsetof(ccu::reloc::RelocEntry, reserved));
        if (entry.instrIdx >= instructionCount ||
            entry.pool > static_cast<uint8_t>(ccu::reloc::RelocPool::ChannelRmtXn) ||
            entry.kind > static_cast<uint8_t>(ccu::reloc::RelocKind::MemToken))
            return false;
        const size_t width = entry.kind >= static_cast<uint8_t>(ccu::reloc::RelocKind::VarBackingAddr) ?
                                 kImmediateFieldBytes :
                                 kResourceFieldBytes;
        if (entry.byteOff > kInstructionBytes - width ||
            !ccu::reloc::hasValidChannelSelector(entry, parsed.channelCount))
            return false;
        parsed.relocations.push_back(entry);
    }
    out = std::move(parsed);
    return true;
}

} // namespace ccu::experimental::detail
#endif
