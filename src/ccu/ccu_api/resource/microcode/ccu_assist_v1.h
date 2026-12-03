/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_CCU_CONTEXT_ASSIST_H
#define ASCCOMM_CCU_CONTEXT_ASSIST_H

#include <string>

#include "ccu_api/resource/microcode/ccu_assist_pub.h"
// 微码辅助层用到的公共类型统一来自 HCCL 公共类型定义（ABI 边界约束）
#include "hccl/hccl_types.h"

namespace asc {
namespace ccu_rep {

uint64_t get_token(uint64_t token_id, uint64_t token_value, uint64_t token_valid);

// 按 token 寄存器位域规则将 (tokenId, tokenValue, tokenValid) 三元组合成单个 64bit token 字段。
// 与 GetToken 行为完全一致，提供更贴近 C API 调用方语义的命名，避免在 C 适配层重复实现位域逻辑。
uint64_t ccu_combine_token_info(uint64_t token_id, uint64_t token_value, uint64_t token_valid);

uint16_t get_ccu_reduce_type(HcclReduceOp reduce_op);
uint16_t get_ccu_data_type(HcclDataType data_type, HcclReduceOp reduce_op);
uint16_t get_ub_reduce_type(HcclReduceOp reduce_op);
uint16_t get_ub_data_type(HcclDataType data_type);

// 随路reduce（read_reduce/write_reduce/local_reduce mem→mem通路）的编译期（合成期）参数校验：
// 在 rep 构造前显式拦截非法 data_type / op_type，抛出携带 CCU_E_NOT_SUPPORT 的 ccu_exception。
// 随路reduce硬件类型集为 INT8/INT16/INT32/UINT32/FP16/BFP16/FP32（fp16_sat未对外暴露）；
// 算子集为 SUM/MAX/MIN。
void check_ub_reduce_types(const char* api_name, HcclDataType data_type, HcclReduceOp op_type);

// local_reduce N-buffer通路：校验类型组合并推导REDUCE.ADD指令ms_id列表须携带的槽位数。
// 组合规则（与kernel层local_reduce_nb一致）：升精度输出仅SUM支持（低精度输入→FP16/BFP16/
// FP32）；非SUM及非低精度输入的SUM均要求输入输出同精度。非法组合返回0，调用方须在读缓冲区
// 句柄前拒绝（返回CCU_E_NOT_SUPPORT），避免按升精度SUM的预留约束读取count之外的元素。
// 合法组合返回max(count, 膨胀比例)：硬件输出区{ms_id[K-1]..ms_id[0]}仅由数据类型膨胀比
// 决定、与count无关（1字节低精度输入升FP32为4，升FP16/BFP16为2，同精度为1）。
inline uint32_t get_buf_reduce_ms_slot_count(
    uint32_t count, HcclDataType data_type, HcclDataType output_data_type, HcclReduceOp op_type)
{
    const bool low_precision_in = data_type == HCCL_DATA_TYPE_INT8 || data_type == HCCL_DATA_TYPE_HIF8 ||
                                  data_type == HCCL_DATA_TYPE_FP8E4M3 || data_type == HCCL_DATA_TYPE_FP8E5M2;
    const bool low_precision_out = output_data_type == HCCL_DATA_TYPE_FP16 ||
                                   output_data_type == HCCL_DATA_TYPE_BFP16 || output_data_type == HCCL_DATA_TYPE_FP32;
    const bool sum = (op_type == HCCL_REDUCE_SUM);
    if ((sum && low_precision_in && !low_precision_out) ||
        (sum && !low_precision_in && data_type != output_data_type) || (!sum && data_type != output_data_type)) {
        return 0;
    }
    uint32_t expansion = 1;
    if (low_precision_in) {
        switch (output_data_type) {
            case HCCL_DATA_TYPE_FP32:
                expansion = 4;
                break;
            case HCCL_DATA_TYPE_FP16:
            case HCCL_DATA_TYPE_BFP16:
                expansion = 2;
                break;
            default:
                expansion = 1;
                break;
        }
    }
    return (count > expansion) ? count : expansion;
}

uint64_t get_loop_param(uint64_t loop_ctx_id, uint64_t gsa_offset, uint64_t loop_iter_num);
uint64_t get_parallel_param(uint64_t repeat_num, uint64_t repeat_loop_index, uint64_t total_loop_num);
uint64_t get_parallel_param_v2(uint64_t repeat_num, uint64_t repeat_loop_index, uint64_t total_loop_num);
uint64_t get_offset_param(uint64_t gsa_offset, uint64_t ms_offset, uint64_t cke_offset);

}; // namespace ccu_rep
}; // namespace asc

#endif // HCCL_CCU_CONTEXT_ASSIST_H
