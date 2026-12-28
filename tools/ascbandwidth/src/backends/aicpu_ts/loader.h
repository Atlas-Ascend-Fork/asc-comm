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
#include <cstring>
#include <stdexcept>

namespace abw::ts {
inline bool useStandardLoader(const char* mode)
{
    if (!mode || std::strcmp(mode, "standard") == 0)
        return true;
    if (std::strcmp(mode, "custom") == 0)
        return false;
    throw std::invalid_argument("ABW_TS_LOADER must be standard or custom");
}
} // namespace abw::ts
