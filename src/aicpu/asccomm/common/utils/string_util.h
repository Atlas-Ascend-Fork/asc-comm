/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_STRING_UTIL_H
#define ASCCOMM_STRING_UTIL_H

#include <string>
#include <vector>
#include <cstdio>
#include "asccomm_log.h"

namespace Asc {

template <typename... Args>
inline std::string string_format(const char* format, Args... args)
{
    // 先计算格式化结果长度（不含 '\0'）。snprintf_s 截断时返回 -1，无法得到所需长度，
    // 因此这里使用 std::snprintf，与 ccu_exception.h 中 format_ccu_message 的做法保持一致。
    const int length = std::snprintf(nullptr, 0, format, args...);
    if (length < 0) {
        ASCCOMM_ERROR(
            "[string_format] snprintf failed to calculate the formatted length, ret[%d], format[%s].", length, format);
        return "";
    }
    std::vector<char> buffer(static_cast<size_t>(length) + 1);
    const int result = std::snprintf(buffer.data(), buffer.size(), format, args...);
    if (result < 0 || result != length) {
        ASCCOMM_ERROR("[string_format] snprintf failed to format data, ret[%d], format[%s].", result, format);
        return "";
    }
    return std::string(buffer.data(), static_cast<size_t>(length));
}

} // namespace Asc

#endif // ASCCOMM_STRING_UTIL_H
