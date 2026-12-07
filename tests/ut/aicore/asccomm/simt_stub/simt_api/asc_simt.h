/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#pragma once

#include <cstdint>
#include <cstring>

// The existing CPU-debug compiler cannot execute SIMT instructions. Model GM
// stores as ordinary memory writes. Host group barriers are provided by the test.
#define __simt_callee__

inline ulonglong2 make_ulonglong2(uint64_t x, uint64_t y) { return {{x}, y}; }

inline ulonglong4 make_ulonglong4(uint64_t x, uint64_t y, uint64_t z, uint64_t w) { return {{{{x}, y}, z}, w}; }

template <typename T>
inline void asc_stwt(T* addr, T value)
{
    std::memcpy(addr, &value, sizeof(value));
}

inline void asc_stcg(uint64_t* addr, uint64_t value) { *addr = value; }
