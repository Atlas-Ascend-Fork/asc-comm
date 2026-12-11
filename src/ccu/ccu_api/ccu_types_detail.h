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
 * @file ccu_types_detail.h
 * @brief CCU 未文档化基础类型：条件比较枚举、循环句柄与版本化 loop 配置初始化 helper。
 */

#ifndef CCU_TYPES_DETAIL_H
#define CCU_TYPES_DETAIL_H

#include <stdint.h>

#include "ccu/ccu_api/ccu_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// 未文档化的条件比较类型：供 variable 条件表达式与 CCU_IF/CCU_WHILE 等控制流宏内部传递。
typedef enum {
    ccu_condition_eq = 0,
    ccu_condition_ne = 1,
    ccu_condition_lt = 2,
    ccu_condition_le = 3,
    ccu_condition_gt = 4,
    ccu_condition_ge = 5,
} ccu_condition_type;

#ifdef __cplusplus
}
#endif

typedef uint64_t ccu_loop;
typedef uint64_t ccu_loop_group;
typedef uint64_t ccu_loop_executors;

// 版本化 loop 配置 POD 的版本头取值；POD 本体属于公开类型，见 ccu_types.h。
#define CCU_CFG_MAGIC_WORD 0xCC0CF000u
#define CCU_LOOP_CFG_VERSION 1u
#define CCU_LOOPGROUP_CFG_VERSION 1u

#ifdef __cplusplus
// 由封装统一盖版本头，用户无需关心；所有产出/传递 ccu_loop_config 的路径必须经此填头，
// 禁止手抄四元组内联构造。直接调用 C ABI（ccu_loop_group_create/ccu_loop_group_add_loop）的
// 调用方必须先经本函数初始化（或整体拷贝已初始化的 cfg），否则入口校验返回 CCU_E_PARA。
static inline void ccu_loop_config_init(ccu_loop_config* cfg)
{
    cfg->header.magic = CCU_CFG_MAGIC_WORD;
    cfg->header.version = CCU_LOOP_CFG_VERSION;
    cfg->header.size = static_cast<uint32_t>(sizeof(ccu_loop_config));
    cfg->header.reserved = 0u;
}

// 契约同 ccu_loop_config_init：直接调用 C ABI 前必须先初始化版本头。
static inline void ccu_loop_group_config_init(ccu_loop_group_config* cfg)
{
    cfg->header.magic = CCU_CFG_MAGIC_WORD;
    cfg->header.version = CCU_LOOPGROUP_CFG_VERSION;
    cfg->header.size = static_cast<uint32_t>(sizeof(ccu_loop_group_config));
    cfg->header.reserved = 0u;
}
#endif

#endif // CCU_TYPES_DETAIL_H
