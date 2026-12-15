/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_EXPERIMENTAL_DETAIL_BYTE_ORDER_H
#define CCU_EXPERIMENTAL_DETAIL_BYTE_ORDER_H

#include <climits>
#include <cstddef>
#include <cstdint>

namespace ccu::experimental::detail {

// 小端字节序的读写原语。磁盘上所有 CCU metadata / JITPLAN / 指令编码都使用
// 小端布局；这些函数是仓内唯一的实现，各消费者 include 本头文件，不自行定义。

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

inline uint64_t read64(const uint8_t* data)
{
    uint64_t value = 0;
    for (size_t index = 0; index < sizeof(value); ++index)
        value |= static_cast<uint64_t>(data[index]) << (index * CHAR_BIT);
    return value;
}

// 小端字节序的写入函数：按字节从低到高写入，与 read16/read64 对称。
// 消费方在任务私有的微码副本上写回指令字段值或 64 位立即数。
inline void write16(uint8_t* data, uint16_t value)
{
    data[0] = static_cast<uint8_t>(value);
    data[1] = static_cast<uint8_t>(value >> CHAR_BIT);
}

inline void write64(uint8_t* data, uint64_t value)
{
    for (size_t index = 0; index < sizeof(value); ++index)
        data[index] = static_cast<uint8_t>(value >> (index * CHAR_BIT));
}
} // namespace ccu::experimental::detail

#endif // CCU_EXPERIMENTAL_DETAIL_BYTE_ORDER_H
