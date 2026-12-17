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

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ccu_image_descriptor_t {
    const char* target;
} ccu_image_descriptor_t;

typedef struct ccu_kernel_descriptor_t {
    const ccu_image_descriptor_t* image;
    uint32_t communicator_size;
    const uint32_t* kernel_indices;
    uint32_t task_arg_count;
    /* Required flags for the single kernel data table layout. */
    uint32_t descriptor_flags;
    const void* jit_plans;
    uint32_t jit_plan_count;
    uint32_t reserved;
} ccu_kernel_descriptor_t;

enum { CCU_KERNEL_DESCRIPTOR_FLAG_JIT_PLAN = 1u << 0 };

/* JIT plan plus code and metadata for one kernel/rank/die. */
typedef struct ccu_elf_kernel_entry_t {
    uint32_t kernel_index;
    uint32_t plan_size;
    const uint8_t* plan;
    uint32_t instruction_size;
    uint32_t metadata_size;
    const uint8_t* instructions;
    const uint8_t* metadata;
    uint32_t die_id;
    uint32_t reserved;
    const uint8_t* resources;
    uint32_t resources_size;
    uint32_t resources_reserved;
} ccu_elf_kernel_entry_t;

enum { CCU_KERNEL_DESCRIPTOR_FLAG_ELF_KERNEL_DATA = 1u << 1 };
enum { CCU_KERNEL_DESCRIPTOR_FLAG_DIE_KERNEL_DATA = 1u << 2 };
enum { CCU_KERNEL_DESCRIPTOR_FLAG_ELF_RESOURCES = 1u << 3 };

#ifdef __cplusplus
static_assert(
    offsetof(ccu_elf_kernel_entry_t, plan) == offsetof(ccu_elf_kernel_entry_t, plan_size) + sizeof(uint32_t),
    "ELF entry plan field offset mismatch");
static_assert(
    sizeof(ccu_elf_kernel_entry_t) == offsetof(ccu_elf_kernel_entry_t, resources_reserved) + sizeof(uint32_t),
    "ELF kernel entry layout changed");
#endif

typedef struct ccu_external_arg_t {
    uint32_t kind;
    uint32_t count;
    void* resource;
    uint64_t reserved[2];
} ccu_external_arg_t;

/* Parsed internally from the Host ELF JITPLAN; never passed by the Host wrapper. */
typedef struct ccu_jit_action_t {
    uint32_t kernel_index;
    uint32_t instruction;
    uint32_t argument_index;
    uint16_t expected_register;
    uint16_t reserved;
} ccu_jit_action_t;

#ifdef __cplusplus
static_assert(
    sizeof(ccu_jit_action_t) == offsetof(ccu_jit_action_t, reserved) + sizeof(uint16_t),
    "ccu_jit_action_t ABI layout changed");
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* CCU_RUNTIME_ABI_H */
