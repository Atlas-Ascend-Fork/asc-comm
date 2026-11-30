/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
// 弱符号桩：UT 只验证用户 API 组合出的指令序列，数据面统一返回成功；
// UT 自身的强定义（记录型桩）优先于这里的弱定义。
#include "ccu/ccu_api/ccu_primitives_impl.h"

namespace asc {

#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_variable_alloc(ccu_variable_handle* var_handle) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_address_alloc(ccu_address_handle* addr_handle) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_event_alloc(ccu_event_handle* event_handle) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_buffer_alloc(ccu_buffer_handle* buf_handle) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_addr_alloc(
    ccu_local_addr_handle* local_addr_handle, ccu_address_handle* addr_handle, ccu_variable_handle* token_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_remote_addr_alloc(
    ccu_remote_addr_handle* remote_addr_handle, ccu_address_handle* addr_handle, ccu_variable_handle* token_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_block_variable_alloc(ccu_variable_handle* var_handles, uint32_t count)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_block_event_alloc(ccu_event_handle* event_handles, uint32_t count)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_block_buffer_alloc(ccu_buffer_handle* buf_handles, uint32_t count)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_create_by_channel(ChannelHandle channel, uint32_t var_index, ccu_variable_handle* var_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_get_by_index(ccu_variable_handle acq_handle, uint32_t index, ccu_variable_handle* var_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_event_get_by_index(ccu_event_handle acq_handle, uint32_t index, ccu_event_handle* event_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_variable_assign_imm(ccu_variable_handle res_var, uint64_t immediate)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_assign_var(ccu_variable_handle dst_var_handle, ccu_variable_handle src_var_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_add_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_sub_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_mul_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_add_imm_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, uint16_t immediate)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_sub_imm_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, uint16_t immediate)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_mul_imm_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, uint16_t immediate)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_and_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_or_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_xor_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_variable_not_var(ccu_variable_handle res_var, ccu_variable_handle var_a)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_shl_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_variable_shr_var_to_var(ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_address_assign_imm(ccu_address_handle addr, uint64_t immediate)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_address_assign_addr(ccu_address_handle dst_addr_handle, ccu_address_handle src_addr_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_address_assign_var(ccu_address_handle addr, ccu_variable_handle var)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_address_add_var_to_addr(ccu_address_handle res_addr, ccu_address_handle lhs_addr, ccu_variable_handle rhs_var)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_address_add_addr_to_addr(ccu_address_handle res_addr, ccu_address_handle addr_a, ccu_address_handle addr_b)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_address_add_assign_var(ccu_address_handle addr, ccu_variable_handle var)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_address_add_imm_to_addr(ccu_address_handle res_addr, ccu_address_handle addr_a, uint16_t imm)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_load_arg(ccu_variable_handle var_handle, uint32_t arg_id)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_load_var(uint64_t addr, ccu_variable_handle var_handle, uint32_t num)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_load_var_from_var_addr(ccu_variable_handle addr_handle, ccu_variable_handle var_handle, uint32_t num)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_store_var(uint64_t addr, ccu_variable_handle var_handle, uint32_t num)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_store_var_to_var_addr(ccu_variable_handle addr_handle, ccu_variable_handle var_handle, uint32_t num)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_event_record(ccu_event_handle event_handle, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_event_wait(ccu_event_handle event_handle, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_notify_record(ChannelHandle channel, uint32_t remote_notify_idx, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_notify_wait(ChannelHandle channel, uint32_t local_notify_idx, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_write_variable_with_notify(
    ChannelHandle channel, ccu_variable_handle var_handle, uint32_t remote_var_idx, uint32_t remote_notify_idx,
    uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_notify_record(const char* notify_tag, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_notify_wait(const char* notify_tag, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_copy_mem_to_mem(
    ccu_local_addr_handle dst, ccu_local_addr_handle src, ccu_variable_handle len, ccu_event_handle event,
    uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_copy_mem_to_buffer(
    ccu_buffer_handle dst, ccu_local_addr_handle src, ccu_variable_handle len, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_copy_buffer_to_mem(
    ccu_local_addr_handle dst, ccu_buffer_handle src, ccu_variable_handle len, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_mem_reduce(
    ccu_local_addr_handle dst, ccu_local_addr_handle src, ccu_variable_handle len, HcclDataType data_type,
    HcclReduceOp op_type, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_local_buffer_reduce(
    ccu_buffer_handle* buffers, uint32_t count, HcclDataType data_type, HcclDataType output_data_type,
    HcclReduceOp op_type, ccu_variable_handle len, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_read_mem_to_mem(
    ChannelHandle channel, ccu_local_addr_handle local_handle, ccu_remote_addr_handle remote_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_read_mem_to_buffer(
    ChannelHandle channel, ccu_buffer_handle local_handle, ccu_remote_addr_handle remote_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_read_mem_to_mem_reduce(
    ChannelHandle channel, ccu_local_addr_handle local_handle, ccu_remote_addr_handle remote_handle,
    ccu_variable_handle len, HcclDataType data_type, HcclReduceOp op_type, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_write_mem_to_mem(
    ChannelHandle channel, ccu_remote_addr_handle remote_handle, ccu_local_addr_handle local_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_write_buffer_to_mem(
    ChannelHandle channel, ccu_remote_addr_handle remote_handle, ccu_buffer_handle local_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_write_mem_to_mem_reduce(
    ChannelHandle channel, ccu_remote_addr_handle remote_handle, ccu_local_addr_handle local_handle,
    ccu_variable_handle len, HcclDataType data_type, HcclReduceOp op_type, ccu_event_handle event, uint16_t mask)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_if_begin(ccu_variable_handle var, uint64_t immediate, ccu_condition_type cond_type, const char* label)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_if_else(const char* label) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_if_end(const char* label) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_flush_pending_ifs() { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_while_begin(ccu_variable_handle var, uint64_t immediate, ccu_condition_type cond_type, const char* label)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_while_end(const char* label) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_do_while_begin(const char* label) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_do_while_end(ccu_variable_handle var, uint64_t immediate, ccu_condition_type cond_type, const char* label)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_if_begin_var(ccu_variable_handle lhs, ccu_variable_handle rhs, ccu_condition_type cond_type, const char* label)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_while_begin_var(ccu_variable_handle lhs, ccu_variable_handle rhs, ccu_condition_type cond_type, const char* label)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_do_while_end_var(ccu_variable_handle lhs, ccu_variable_handle rhs, ccu_condition_type cond_type, const char* label)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_func_block_lookup(const void* func_ptr, uint64_t* out_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_func_block_begin(const void* func_ptr, uint64_t* out_handle)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_func_block_end(uint64_t handle) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_func_define_in_arg(uint64_t handle, ccu_variable_handle formal)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_func_call(uint64_t handle, const ccu_variable_handle* in_args, uint32_t num_in)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) void ccu_if_stack_push(const char* label) {}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) void ccu_if_stack_mark_body_done() {}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) const char* ccu_if_stack_pop_for_else() { return nullptr; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) void ccu_do_while_stack_push(const char* label) {}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) const char* ccu_do_while_stack_pop_for_while() { return nullptr; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_loop_create(ccu_loop* loop) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_loop_body_enter(ccu_loop loop) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_loop_body_exit(ccu_loop loop) { return ccu_result::CCU_SUCCESS; }
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_loop_group_create(ccu_loop_group* group, uint32_t max_loop_num, const ccu_loop_group_config* config)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_loop_group_create_cfg(ccu_loop_group* group, uint32_t max_loop_num, const ccu_loop_group_cfg* cfg)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_loop_group_create_from_var(
    ccu_loop_group* group, uint32_t max_loop_num, ccu_variable_handle parallel_var, ccu_variable_handle offset_var)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_loop_group_add_loop(ccu_loop_group group, ccu_loop loop, const ccu_loop_config* config)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_loop_group_add_loop_cfg(ccu_loop_group group, ccu_loop loop, const ccu_loop_cfg* cfg)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result
ccu_loop_group_add_loop_from_var(ccu_loop_group group, ccu_loop loop, ccu_variable_handle loop_param_var)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_loop_group_create_from_var_v2(
    ccu_loop_group* group, uint32_t max_loop_num, ccu_variable_handle parallel_var_v2,
    ccu_variable_handle offset_var_v2, ccu_variable_handle var_offset_var)
{
    return ccu_result::CCU_SUCCESS;
}
#pragma GCC diagnostic ignored "-Wunused-parameter"
__attribute__((weak)) ccu_result ccu_loop_group_add_loop_from_var_v2(
    ccu_loop_group group, ccu_loop loop, ccu_variable_handle iter_num_var, ccu_variable_handle addr_offset_var,
    ccu_variable_handle ctx_id_var)
{
    return ccu_result::CCU_SUCCESS;
}
} // namespace asc
