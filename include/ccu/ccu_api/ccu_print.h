/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

/**
 * @file ccu_print.h
 * @brief CCU 设备侧打印接口。
 */

#ifndef ASCCOMM_CCU_PRINT_H
#define ASCCOMM_CCU_PRINT_H

#include "ccu/ccu_api/ccu_print_detail.h"

// Returns status without returning from the caller. All arguments are runtime
// ccu::variable values; %u/%v print unsigned decimal, %x hexadecimal, %p 0x-prefixed
// hexadecimal, and %% a literal percent. No width/precision modifiers are used.
// Uses software IF blocks; do not emit inside a hardware ccu::loop body.
// Instruction generation runs on the Host. One emitted call must have one
// runtime writer: the same program must not run concurrently on several missions.
#if defined(ASCENDC_DUMP) && ASCENDC_DUMP == 0
#define CCU_PRINTF(fmt, ...) (ccu_result::CCU_SUCCESS)
#else
#define CCU_PRINTF(fmt, ...) ::asc::ccu::dfx::RegisterAndEmit(__FILE__, __LINE__, (fmt), ##__VA_ARGS__)
#endif

#endif // ASCCOMM_CCU_PRINT_H
