/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#pragma once

#include <cstdint>

namespace abw {
// Host-only descriptors. Tokens are valid for this allocation and session only.
struct CcuRegion {
    uint64_t address = 0;
    uint64_t token = 0;
};

struct CcuDispatch {
    CcuRegion local;
    CcuRegion remote;
    uint64_t channel = 0;
    uint64_t instance = 0;
    uint64_t dieMask = 0;
    uint64_t bytes = 0;
    uint64_t chunk = 0;
    uint64_t completedAddress = 0; // local device word, never shared with the peer
    uint64_t cacheTag = 0;
    bool read = false;
};

// Enqueue one mission, including the final event_wait, on the measured stream.
int enqueueCcu(const CcuDispatch& dispatch, void* stream, uint32_t rounds);
} // namespace abw
