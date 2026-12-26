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

#include "ccu_api/ccu_types_detail.h"
#include "ccu_api/common/ccu_exception.h"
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

// ==================== reduce前端校验：支持类型表（表驱动单一事实源） ====================

// 随路reduce（read_reduce/write_reduce/local_reduce mem→mem通路）数据类型集（fp16_sat未对外暴露）
constexpr HcclDataType ubReduceDataTypes[] = {
    HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_INT16, HCCL_DATA_TYPE_INT32, HCCL_DATA_TYPE_UINT32,
    HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_BFP16, HCCL_DATA_TYPE_FP32,
};

// N-buffer归约SUM数据类型集（HIF8/FP8E4M3/FP8E5M2仅作升精度输入），与buf_reduce指令映射表一致
constexpr HcclDataType bufReduceSumTypes[] = {
    HCCL_DATA_TYPE_INT8,  HCCL_DATA_TYPE_UINT8, HCCL_DATA_TYPE_INT16, HCCL_DATA_TYPE_INT32,   HCCL_DATA_TYPE_FP16,
    HCCL_DATA_TYPE_BFP16, HCCL_DATA_TYPE_FP32,  HCCL_DATA_TYPE_HIF8,  HCCL_DATA_TYPE_FP8E4M3, HCCL_DATA_TYPE_FP8E5M2,
};

// N-buffer归约MAX/MIN数据类型集
constexpr HcclDataType bufReduceMaxMinTypes[] = {
    HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_UINT8, HCCL_DATA_TYPE_INT16, HCCL_DATA_TYPE_INT32,
    HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_BFP16, HCCL_DATA_TYPE_FP32,
};

// 低精度输入类型集（仅SUM升精度输入）；升精度合法输出类型集
constexpr HcclDataType lowPrecisionInTypes[] = {
    HCCL_DATA_TYPE_INT8,
    HCCL_DATA_TYPE_HIF8,
    HCCL_DATA_TYPE_FP8E4M3,
    HCCL_DATA_TYPE_FP8E5M2,
};
constexpr HcclDataType lowPrecisionOutTypes[] = {
    HCCL_DATA_TYPE_FP16,
    HCCL_DATA_TYPE_BFP16,
    HCCL_DATA_TYPE_FP32,
};

// SUM升精度输出的膨胀比例表（输出类型→输出/输入元素大小比，未列出者按同精度1处理）
struct PromotedOutputRatio {
    HcclDataType type;
    uint32_t ratio;
};
constexpr PromotedOutputRatio promotedOutputRatios[] = {
    {HCCL_DATA_TYPE_FP32, 4},
    {HCCL_DATA_TYPE_FP16, 2},
    {HCCL_DATA_TYPE_BFP16, 2},
};

// 类型集成员判定
template <uint32_t n>
inline bool is_type_in_set(const HcclDataType (&types)[n], HcclDataType type)
{
    for (const HcclDataType t : types) {
        if (t == type) {
            return true;
        }
    }
    return false;
}

// 归约算子合法性判定（随路reduce与N-buffer归约共用：SUM/MAX/MIN）
inline bool is_reduce_op_supported(HcclReduceOp op_type)
{
    return op_type == HCCL_REDUCE_SUM || op_type == HCCL_REDUCE_MAX || op_type == HCCL_REDUCE_MIN;
}

// ==================== 前端校验函数 ====================

// 随路reduce（read_reduce/write_reduce/local_reduce mem→mem通路）的统一前端类型校验：
// 由公共API（ccu_primitives_api.cc）在接口实际处理的最前端调用，非法取值抛出携带
// CCU_E_NOT_SUPPORT的ccu_exception（由<<<>>>注册入口统一接住，不通过返回值表达），
// 在读缓冲区句柄与rep构造之前拦截。
inline void check_ub_reduce_types(const char* api_name, HcclDataType data_type, HcclReduceOp op_type)
{
    if (!is_type_in_set(ubReduceDataTypes, data_type)) {
        asc::throw_ccu_not_support(
            "[check_ub_reduce_types] %s: unsupported data_type[%d] for inline reduce; supported set: "
            "INT8/INT16/INT32/UINT32/FP16/BFP16/FP32",
            api_name, static_cast<int>(data_type));
    }
    if (!is_reduce_op_supported(op_type)) {
        asc::throw_ccu_not_support(
            "[check_ub_reduce_types] %s: unsupported reduce op[%d]; supported set: SUM/MAX/MIN", api_name,
            static_cast<int>(op_type));
    }
}

// local_reduce N-buffer通路：组合校验与REDUCE.ADD指令ms_id列表槽位数推导（纯计算）。
// 组合规则：升精度输出仅SUM支持（低精度输入→FP16/BFP16/FP32）；非SUM及非低精度输入的SUM
// 均要求输入输出同精度，非法组合返回0。合法组合返回max(count, 膨胀比例)：硬件输出区
// {ms_id[K-1]..ms_id[0]}仅由数据类型膨胀比决定、与count无关（1字节低精度输入升FP32为4，
// 升FP16/BFP16为2，同精度为1）。前端校验由check_buf_reduce_types承担；kernel层以0为
// 越界防护信号（非法组合按count收集，避免按膨胀槽位数读取调用方未预留的句柄）。
inline uint32_t get_buf_reduce_ms_slot_count(
    uint32_t count, HcclDataType data_type, HcclDataType output_data_type, HcclReduceOp op_type)
{
    const bool lowPrecisionIn = is_type_in_set(lowPrecisionInTypes, data_type);
    const bool lowPrecisionOut = is_type_in_set(lowPrecisionOutTypes, output_data_type);
    const bool sum = (op_type == HCCL_REDUCE_SUM);
    if ((sum && lowPrecisionIn && !lowPrecisionOut) || (sum && !lowPrecisionIn && data_type != output_data_type) ||
        (!sum && data_type != output_data_type)) {
        return 0;
    }
    uint32_t expansion = 1;
    if (lowPrecisionIn) {
        for (const PromotedOutputRatio& entry : promotedOutputRatios) {
            if (entry.type == output_data_type) {
                expansion = entry.ratio;
                break;
            }
        }
    }
    return (count > expansion) ? count : expansion;
}

// local_reduce N-buffer通路的统一前端校验：类型集/组合/count上限一并校验，合法时经ms_slot
// 输出指令ms_id列表须携带的槽位数。由公共API（ccu_primitives_api.cc）在读缓冲区句柄前调用。
// 类型/组合非法抛CCU_E_NOT_SUPPORT，count超上限抛CCU_E_PARA，均由<<<>>>注册入口统一接住。
inline void check_buf_reduce_types(
    const char* api_name, uint32_t count, HcclDataType data_type, HcclDataType output_data_type, HcclReduceOp op_type,
    uint32_t* ms_slot)
{
    const bool maxMin = (op_type == HCCL_REDUCE_MAX || op_type == HCCL_REDUCE_MIN);
    if (op_type == HCCL_REDUCE_SUM) {
        if (!is_type_in_set(bufReduceSumTypes, data_type)) {
            asc::throw_ccu_not_support(
                "[check_buf_reduce_types] %s: unsupported data_type[%d] for SUM; supported set: "
                "INT8/UINT8/INT16/INT32/FP16/BFP16/FP32/HIF8/FP8E4M3/FP8E5M2",
                api_name, static_cast<int>(data_type));
        }
    } else if (maxMin) {
        if (!is_type_in_set(bufReduceMaxMinTypes, data_type)) {
            asc::throw_ccu_not_support(
                "[check_buf_reduce_types] %s: unsupported data_type[%d] for MAX/MIN; supported set: "
                "INT8/UINT8/INT16/INT32/FP16/BFP16/FP32",
                api_name, static_cast<int>(data_type));
        }
    } else {
        asc::throw_ccu_not_support(
            "[check_buf_reduce_types] %s: unsupported reduce op[%d]; supported set: SUM/MAX/MIN", api_name,
            static_cast<int>(op_type));
    }

    constexpr uint32_t maxMs = 8; // ccu_reduce_max_ms
    if (count > maxMs) {
        asc::throw_ccu(
            ccu_result::CCU_E_PARA, "[check_buf_reduce_types] %s: count[%u] exceeds upper limit[%u]", api_name, count,
            maxMs);
    }

    const uint32_t slot = get_buf_reduce_ms_slot_count(count, data_type, output_data_type, op_type);
    if (slot == 0) {
        asc::throw_ccu_not_support(
            "[check_buf_reduce_types] %s: unsupported data_type/output_data_type combination (input[%d], output[%d], "
            "op[%d]); promoted output only for SUM with low-precision input, otherwise same precision required",
            api_name, static_cast<int>(data_type), static_cast<int>(output_data_type), static_cast<int>(op_type));
    }
    *ms_slot = slot;
}

// ==================== 控制流条件支持性校验 ====================
// V1 硬件 JUMP 仅支持"变量与立即数"的 ==/!= 比较；<、<=、>、>= 与 variable 间比较均为 V2 能力。
// 翻译期（Kernel 函数体执行）到该语句时即拦截，比翻译期后段 rep 翻译的
// validate_ins_generator_for_jump/Unsupported Jump type 兜底提前到出错语句本身；
// 抛出携带 CCU_E_NOT_SUPPORT 的异常，中止整个 kernel 翻译
//（<<<>>> 入口统一接住；不可改为返回错误码——控制流宏对 rc!=SUCCESS 会静默跳过分支体并继续）。
// iface 须传对外接口名（CCU_IF/CCU_WHILE，do-while 的条件表达式也写在 CCU_WHILE 中），
// 不得传 kernel 层内部函数名。
inline void check_cond_expr_support(
    const char* iface, bool is_ccu_v1, bool is_var_compare, ccu_condition_type cond_type)
{
    if (!is_ccu_v1) {
        return;
    }
    const char* op = "invalid";
    switch (cond_type) {
        case ccu_condition_eq:
            op = "==";
            break;
        case ccu_condition_ne:
            op = "!=";
            break;
        case ccu_condition_lt:
            op = "<";
            break;
        case ccu_condition_le:
            op = "<=";
            break;
        case ccu_condition_gt:
            op = ">";
            break;
        case ccu_condition_ge:
            op = ">=";
            break;
        default:
            break;
    }
    if (is_var_compare) {
        // 注意：ccu_exception 的 what 缓冲为 192 字节，文案须保持在此长度内（含"[ccu]"/"(ccu_result=N)"前后缀）
        asc::throw_ccu_not_support(
            "[check_cond_expr_support] %s: variable-to-variable comparison is not supported on Ascend "
            "950PR&950DT (dav-3510); use '=='/'!=' with a uint64_t immediate",
            iface, op);
    }
    if (cond_type != ccu_condition_eq && cond_type != ccu_condition_ne) {
        asc::throw_ccu_not_support(
            "[check_cond_expr_support] %s: condition '%s' is not supported on Ascend 950PR&950DT (dav-3510); only "
            "'=='/'!=' with a uint64_t immediate is supported",
            iface, op);
    }
}

uint64_t get_loop_param(uint64_t loop_ctx_id, uint64_t gsa_offset, uint64_t loop_iter_num);
uint64_t get_parallel_param(uint64_t repeat_num, uint64_t repeat_loop_index, uint64_t total_loop_num);
uint64_t get_parallel_param_v2(uint64_t repeat_num, uint64_t repeat_loop_index, uint64_t total_loop_num);
uint64_t get_offset_param(uint64_t gsa_offset, uint64_t ms_offset, uint64_t cke_offset);

}; // namespace ccu_rep
}; // namespace asc

#endif // HCCL_CCU_CONTEXT_ASSIST_H
