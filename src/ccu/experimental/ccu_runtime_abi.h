/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_RUNTIME_ABI_H
#define CCU_RUNTIME_ABI_H

#include "ccu/experimental/ccu_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ccu_image_descriptor_t {
    const char* target;
    const uint8_t* ccuobj;
    uint64_t ccuobj_size;
} ccu_image_descriptor_t;

typedef struct ccu_kernel_descriptor_t {
    const ccu_image_descriptor_t* image;
    uint32_t communicator_size;
    const uint32_t* kernel_indices;
    uint32_t task_arg_count;
    /* Occupies padding in the legacy 32-byte descriptor. */
    uint32_t descriptor_flags;
    const struct ccu_jit_plan_entry_t* jit_plans;
    uint32_t jit_plan_count;
    uint32_t reserved;
} ccu_kernel_descriptor_t;

enum { CCU_KERNEL_DESCRIPTOR_FLAG_JIT_PLAN = 1u };

typedef struct ccu_jit_plan_entry_t {
    uint32_t kernel_index;
    uint32_t plan_size;
    const uint8_t* plan;
} ccu_jit_plan_entry_t;

typedef struct ccu_external_arg_t {
    uint32_t kind;
    uint32_t count;
    void* set;
    uint64_t reserved[2];
} ccu_external_arg_t;

/* Parsed internally from the Host ELF JITPLAN; never passed by the Host wrapper. */
typedef struct ccu_jit_action_t {
    uint32_t kernel_index;
    uint32_t source_instruction;
    uint32_t constant_instruction;
    uint32_t target_instruction;
    uint32_t argument_index;
    uint16_t sqe_argument_id;
    uint16_t reserved;
    uint64_t expected_constant;
} ccu_jit_action_t;

#ifdef __cplusplus
static_assert(sizeof(ccu_jit_action_t) == 32, "ccu_jit_action_t ABI layout changed");
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* CCU_RUNTIME_ABI_H */
