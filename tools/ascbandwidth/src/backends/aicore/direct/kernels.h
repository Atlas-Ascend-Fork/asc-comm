/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#pragma once
#include <acl/acl.h>
#include <cstdint>

namespace abw {
constexpr uint32_t Threads = 256;
constexpr uint64_t ChainStride = 16; // 128 bytes, in units of 64-bit offsets
struct DirectLane {
    uint64_t src, dst;
};
enum class Access : uint32_t { Copy, ReadOnly, WriteOnly, Chase };

aclError launchSimt(
    aclrtStream stream, const DirectLane* table, uint32_t edges, uint32_t blocks, uint64_t bytes, Access access,
    uint32_t seed, uint32_t rounds);
aclError launchMte(
    aclrtStream stream, DirectLane data, uint32_t blocks, uint64_t bytes, uint32_t tile, bool readOnly,
    uint32_t rounds);
} // namespace abw
