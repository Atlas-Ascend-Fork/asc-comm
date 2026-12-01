/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_CCU_API_COMMON_CCU_COMMON_H
#define CCU_CCU_API_COMMON_CCU_COMMON_H

#include <cstdint>

// ccu_kernel_handle：CCU kernel 的仓内句柄类型（uint64_t）。
// 原位于 ccu/ccu/api/ccu_types.h（公开头），因仅被仓内 C ABI 桥接层（ccu_launch.h）
// 及 kernel 管理器使用，不随用户头发布，故下沉至本文件。
typedef uint64_t ccu_kernel_handle;

namespace asc {

#ifndef ASCCOMM_CCU_MAX_IODIE_NUM_DEFINED
#define ASCCOMM_CCU_MAX_IODIE_NUM_DEFINED
constexpr uint8_t CCU_MAX_IODIE_NUM = 2;
#endif

} // namespace asc

#endif // CCU_CCU_API_COMMON_CCU_COMMON_H
