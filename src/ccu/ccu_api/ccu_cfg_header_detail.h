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
 * @file ccu_cfg_header_detail.h
 * @brief CCU 带版本头的 loop 配置 POD 的版本头结构体 ccu_cfg_header 的定义。
 */

#ifndef CCU_CFG_HEADER_DETAIL_H
#define CCU_CFG_HEADER_DETAIL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// 带版本头的 loop 配置 POD：header 校验通过后，version + size 决定尾部哪些字段有效；
// 新字段仅可在尾部追加（reserved 区）以保持 ABI 兼容。布局与 CANN 包的 ccu_loop_cfg / ccu_loop_group_cfg 对齐。
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t size;
    uint32_t reserved;
} ccu_cfg_header;

#ifdef __cplusplus
}
#endif

#endif // CCU_CFG_HEADER_DETAIL_H
