/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef CCU_PRIMITIVES_IMPL_H
#define CCU_PRIMITIVES_IMPL_H

#ifdef __cplusplus
#include <cstdbool>
#else
#error "ccu/ccu_api/ccu_primitives_impl.h 仅支持 C++：数据面 primitive 声明位于 namespace asc"
#endif // __cplusplus

// 内部 C ABI bridge：公开 C++ DSL 头通过本文件访问 asc-comm 数据面 primitive；不建议用户直接包含。
#include "ccu/ccu_api/ccu_types.h"
#include "hcomm/hcomm_primitives.h"
#include "hccl/hccl_types.h"

// 数据面 primitive 统一为 C++ linkage：声明与实现均位于 namespace asc，
// 与 hcomm 仓保留 C ABI 的同名接口（hcomm 仓路径 pkg_inc/hcomm/ccu/ccu_primitives_impl.h）符号隔离，
// 避免两个 SO 导出相同未修饰 C 符号、链接顺序决定实现选择。
namespace asc {

// Alloc 相关接口
extern ccu_result ccu_variable_alloc(ccu_variable_handle* var_handle);
extern ccu_result ccu_address_alloc(ccu_address_handle* addr_handle);
extern ccu_result ccu_event_alloc(ccu_event_handle* event_handle);
extern ccu_result ccu_buffer_alloc(ccu_buffer_handle* buf_handle);
extern ccu_result ccu_local_addr_alloc(
    ccu_local_addr_handle* local_addr_handle, ccu_address_handle* addr_handle, ccu_variable_handle* token_handle);
extern ccu_result ccu_remote_addr_alloc(
    ccu_remote_addr_handle* remote_addr_handle, ccu_address_handle* addr_handle, ccu_variable_handle* token_handle);

// block_alloc 相关接口
extern ccu_result ccu_block_variable_alloc(ccu_variable_handle* var_handles, uint32_t count);
extern ccu_result ccu_block_event_alloc(ccu_event_handle* event_handles, uint32_t count);
extern ccu_result ccu_block_buffer_alloc(ccu_buffer_handle* buf_handles, uint32_t count);

extern ccu_result ccu_variable_create_by_channel(
    ChannelHandle channel, uint32_t var_index, ccu_variable_handle* var_handle);

extern ccu_result ccu_variable_get_by_index(
    ccu_variable_handle acq_handle, uint32_t index, ccu_variable_handle* var_handle);

extern ccu_result ccu_event_get_by_index(ccu_event_handle acq_handle, uint32_t index, ccu_event_handle* event_handle);

// variable操作类 相关接口
extern ccu_result ccu_variable_assign_imm(ccu_variable_handle res_var, uint64_t immediate);
extern ccu_result ccu_variable_assign_var(ccu_variable_handle dst_var_handle, ccu_variable_handle src_var_handle);
extern ccu_result ccu_variable_add_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);
extern ccu_result ccu_variable_sub_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);
extern ccu_result ccu_variable_mul_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);
extern ccu_result ccu_variable_add_imm_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, uint16_t immediate);
extern ccu_result ccu_variable_sub_imm_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, uint16_t immediate);
extern ccu_result ccu_variable_mul_imm_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, uint16_t immediate);
extern ccu_result ccu_variable_and_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);
extern ccu_result ccu_variable_or_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);
extern ccu_result ccu_variable_xor_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);
extern ccu_result ccu_variable_not_var(ccu_variable_handle res_var, ccu_variable_handle var_a);
extern ccu_result ccu_variable_shl_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);
extern ccu_result ccu_variable_shr_var_to_var(
    ccu_variable_handle res_var, ccu_variable_handle var_a, ccu_variable_handle var_b);

// address操作类 相关接口
extern ccu_result ccu_address_assign_imm(ccu_address_handle addr, uint64_t immediate);
extern ccu_result ccu_address_assign_addr(ccu_address_handle dst_addr_handle, ccu_address_handle src_addr_handle);
extern ccu_result ccu_address_assign_var(ccu_address_handle addr, ccu_variable_handle var);
extern ccu_result ccu_address_add_var_to_addr(
    ccu_address_handle res_addr, ccu_address_handle lhs_addr, ccu_variable_handle rhs_var);
extern ccu_result ccu_address_add_addr_to_addr(
    ccu_address_handle res_addr, ccu_address_handle addr_a, ccu_address_handle addr_b);
extern ccu_result ccu_address_add_assign_var(ccu_address_handle addr, ccu_variable_handle var);
extern ccu_result ccu_address_add_imm_to_addr(ccu_address_handle res_addr, ccu_address_handle addr_a, uint16_t imm);

// 参数加载类 相关接口
extern ccu_result ccu_load_arg(ccu_variable_handle var_handle, uint32_t arg_id);
extern ccu_result ccu_load_var(uint64_t addr, ccu_variable_handle var_handle, uint32_t num);
extern ccu_result ccu_load_var_from_var_addr(
    ccu_variable_handle addr_handle, ccu_variable_handle var_handle, uint32_t num);
extern ccu_result ccu_store_var(uint64_t addr, ccu_variable_handle var_handle, uint32_t num);
extern ccu_result ccu_store_var_to_var_addr(
    ccu_variable_handle addr_handle, ccu_variable_handle var_handle, uint32_t num);

// event信号同步类 相关接口
//  mask 由调用方独立传入（与 event 句柄解耦）；CcuSetMask 已废弃删除。
extern ccu_result ccu_event_record(ccu_event_handle event_handle, uint16_t mask);
extern ccu_result ccu_event_wait(ccu_event_handle event_handle, uint16_t mask);
extern ccu_result ccu_notify_record(ChannelHandle channel, uint32_t remote_notify_idx, uint16_t mask);
extern ccu_result ccu_notify_wait(ChannelHandle channel, uint32_t local_notify_idx, uint16_t mask);
extern ccu_result ccu_write_variable_with_notify(
    ChannelHandle channel, ccu_variable_handle var_handle, uint32_t remote_var_idx, uint32_t remote_notify_idx,
    uint16_t mask);

// 0.5rtt 专用（V2）：读改写装载，dst = src 段内偏移 offset+imm 处的值
extern ccu_result ccu_load_add_imm(
    ccu_variable_handle var_handle, uint16_t src_num, ccu_variable_handle offset_handle, uint16_t imm_add_value,
    ccu_variable_handle dst_handle);
// 0.5rtt 专用（V2）：读改写存储，src 写入 dst 段内偏移 offset+imm 处
extern ccu_result ccu_add_imm_store(
    ccu_variable_handle var_handle, uint16_t dst_num, ccu_variable_handle offset_handle, uint16_t imm_add_value,
    ccu_variable_handle src_handle);
// 0.5rtt 专用（V2）：经 channel 向对端计数地址原子加变量值
extern ccu_result ccu_write_var_atomic_add(
    ccu_variable_handle channel_id_handle, ccu_remote_addr_handle var_addr_handle, ccu_variable_handle add_value_handle,
    ccu_event_handle event_handle, uint32_t mask);
// 0.5rtt 专用（V2）：带计数递增的远端写（in_cnt_addr 指向对端 wish 计数器地址）
extern ccu_result ccu_write_with_cnt_inc(
    ccu_variable_handle channel_id_handle, ccu_remote_addr_handle remote_handle, ccu_local_addr_handle local_handle,
    ccu_variable_handle len_handle, ccu_remote_addr_handle in_cnt_addr_handle);
// 本地（同 device 内跨 core）通知同步：与 ccu_notify_record/wait 的区别在于
// 通知对端用 coreId 标识（同卡内某个 core），而不是 ChannelHandle（跨 rank 通道）。
extern ccu_result ccu_local_notify_record(const char* notify_tag, uint16_t mask);
extern ccu_result ccu_local_notify_wait(const char* notify_tag, uint16_t mask);

// 本地数据拷贝 相关接口
extern ccu_result ccu_local_copy_mem_to_mem(
    ccu_local_addr_handle dst, ccu_local_addr_handle src, ccu_variable_handle len, ccu_event_handle event,
    uint16_t mask);
extern ccu_result ccu_local_copy_mem_to_buffer(
    ccu_buffer_handle dst, ccu_local_addr_handle src, ccu_variable_handle len, ccu_event_handle event, uint16_t mask);
extern ccu_result ccu_local_copy_buffer_to_mem(
    ccu_local_addr_handle dst, ccu_buffer_handle src, ccu_variable_handle len, ccu_event_handle event, uint16_t mask);
// 本地reduce 相关接口
extern ccu_result ccu_local_mem_reduce(
    ccu_local_addr_handle dst, ccu_local_addr_handle src, ccu_variable_handle len, HcclDataType data_type,
    HcclReduceOp op_type, ccu_event_handle event, uint16_t mask);
extern ccu_result ccu_local_buffer_reduce(
    ccu_buffer_handle* buffers, uint32_t count, HcclDataType data_type, HcclDataType output_data_type,
    HcclReduceOp op_type, ccu_variable_handle len, ccu_event_handle event, uint16_t mask);

/* ========== 远端数据传输操作 ========== */
extern ccu_result ccu_read_mem_to_mem(
    ChannelHandle channel, ccu_local_addr_handle local_handle, ccu_remote_addr_handle remote_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask);
extern ccu_result ccu_read_mem_to_buffer(
    ChannelHandle channel, ccu_buffer_handle local_handle, ccu_remote_addr_handle remote_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask);
extern ccu_result ccu_read_mem_to_mem_reduce(
    ChannelHandle channel, ccu_local_addr_handle local_handle, ccu_remote_addr_handle remote_handle,
    ccu_variable_handle len, HcclDataType data_type, HcclReduceOp op_type, ccu_event_handle event, uint16_t mask);
extern ccu_result ccu_write_mem_to_mem(
    ChannelHandle channel, ccu_remote_addr_handle remote_handle, ccu_local_addr_handle local_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask);
extern ccu_result ccu_write_buffer_to_mem(
    ChannelHandle channel, ccu_remote_addr_handle remote_handle, ccu_buffer_handle local_handle,
    ccu_variable_handle len, ccu_event_handle event, uint16_t mask);
extern ccu_result ccu_write_mem_to_mem_reduce(
    ChannelHandle channel, ccu_remote_addr_handle remote_handle, ccu_local_addr_handle local_handle,
    ccu_variable_handle len, HcclDataType data_type, HcclReduceOp op_type, ccu_event_handle event, uint16_t mask);

/* ========== 控制流操作 ========== */
extern ccu_result ccu_if_begin(
    ccu_variable_handle var, uint64_t immediate, ccu_condition_type cond_type, const char* label);
extern ccu_result ccu_if_else(const char* label);
extern ccu_result ccu_if_end(const char* label);
extern ccu_result ccu_flush_pending_ifs();
extern ccu_result ccu_while_begin(
    ccu_variable_handle var, uint64_t immediate, ccu_condition_type cond_type, const char* label);
extern ccu_result ccu_while_end(const char* label);
extern ccu_result ccu_do_while_begin(const char* label);
extern ccu_result ccu_do_while_end(
    ccu_variable_handle var, uint64_t immediate, ccu_condition_type cond_type, const char* label);

extern ccu_result ccu_if_begin_var(
    ccu_variable_handle lhs, ccu_variable_handle rhs, ccu_condition_type cond_type, const char* label);
extern ccu_result ccu_while_begin_var(
    ccu_variable_handle lhs, ccu_variable_handle rhs, ccu_condition_type cond_type, const char* label);
extern ccu_result ccu_do_while_end_var(
    ccu_variable_handle lhs, ccu_variable_handle rhs, ccu_condition_type cond_type, const char* label);

/* ========== 函数调用操作 ========== */
extern ccu_result ccu_func_block_lookup(const void* func_ptr, uint64_t* out_handle);
extern ccu_result ccu_func_block_begin(const void* func_ptr, uint64_t* out_handle);
extern ccu_result ccu_func_block_end(uint64_t handle);
extern ccu_result ccu_func_define_in_arg(uint64_t handle, ccu_variable_handle formal);
extern ccu_result ccu_func_call(uint64_t handle, const ccu_variable_handle* in_args, uint32_t num_in);

/*
 * 控制流宏内部使用的标签栈接口（以 _ 前缀标识为内部 API，
 * 仅供 ccu_control_flow_macro.h 中的 CCU_IF / CCU_ELSE / CCU_DO / CCU_WHILE
 * 等宏在调用现场展开时使用）。
 */
extern void ccu_if_stack_push(const char* label);
extern void ccu_if_stack_mark_body_done();
extern const char* ccu_if_stack_pop_for_else();

extern void ccu_do_while_stack_push(const char* label);
extern const char* ccu_do_while_stack_pop_for_while();

/* ========== 循环操作 ========== */
extern ccu_result ccu_loop_create(ccu_loop* loop);
extern ccu_result ccu_loop_body_enter(ccu_loop loop);
extern ccu_result ccu_loop_body_exit(ccu_loop loop);
// loop_group 创建时按需扩容 LoopEngine 池：传入本 group 实际要 add_loop 的次数
// （含展开复用）。各 loop_group 之间通过 local loop_idx 复用低位 executorId，
// 因此池子按"取最大值"被动扩容，不会按组累加。
extern ccu_result ccu_loop_group_create(
    ccu_loop_group* group, uint32_t max_loop_num, const ccu_loop_group_config* config);
extern ccu_result ccu_loop_group_create_cfg(
    ccu_loop_group* group, uint32_t max_loop_num, const ccu_loop_group_cfg* cfg);
extern ccu_result ccu_loop_group_create_from_var(
    ccu_loop_group* group, uint32_t max_loop_num, ccu_variable_handle parallel_var, ccu_variable_handle offset_var);
// 0.5rtt 专用（V2）：三变量创建 loop_group，var_offset_var 为 XN 变量偏移配置；V1 上返回 CCU_E_NOT_SUPPORT。
extern ccu_result ccu_loop_group_create_from_var_v2(
    ccu_loop_group* group, uint32_t max_loop_num, ccu_variable_handle parallel_var_v2,
    ccu_variable_handle offset_var_v2, ccu_variable_handle var_offset_var);
extern ccu_result ccu_loop_group_add_loop(ccu_loop_group group, ccu_loop loop, const ccu_loop_config* config);
extern ccu_result ccu_loop_group_add_loop_cfg(ccu_loop_group group, ccu_loop loop, const ccu_loop_cfg* cfg);
extern ccu_result ccu_loop_group_add_loop_from_var(
    ccu_loop_group group, ccu_loop loop, ccu_variable_handle loop_param_var);
// 0.5rtt 专用（V2）：向 loop_group 追加三变量 Loop；V1 上返回 CCU_E_NOT_SUPPORT。
extern ccu_result ccu_loop_group_add_loop_from_var_v2(
    ccu_loop_group group, ccu_loop loop, ccu_variable_handle iter_num_var, ccu_variable_handle addr_offset_var,
    ccu_variable_handle ctx_id_var);

} // namespace asc

#endif // CCU_PRIMITIVES_IMPL_H
