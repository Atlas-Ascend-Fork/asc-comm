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
 * @file ccu_res_query.h
 * @brief CCU Kernel 资源诉求查询对外接口。
 */

#ifndef CCU_RES_QUERY_H
#define CCU_RES_QUERY_H

#include <stdint.h>

#include "ccu/ccu_api/ccu_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// Kernel 资源查询仅输出到 INSTRUCTION；CASC_CNT 不由该查询结果表达。
#define ASCCOMM_CCU_RES_DESC_TYPE_COUNT 7

/**
 * @brief CCU Kernel 资源诉求查询结果。
 *
 * resNum 数组下标与资源类型一一对应，取值语义与 hcomm HcommCcuResType 对齐：
 *   resNum[0] LOOP        LoopEngine 并发执行引擎
 *   resNum[1] CCU_BUF     CCU Buffer 片上缓存分片
 *   resNum[2] VARIABLE    通用寄存器
 *   resNum[3] ADDRESS     地址寄存器
 *   resNum[4] EVENT       同步寄存器
 *   resNum[5] CCU_THREAD  Mission 并发执行单元
 *   resNum[6] INSTRUCTION 指令空间
 */
typedef struct asccomm_ccu_res_desc {
    uint32_t dieId;                                   // Kernel 所属 die
    uint32_t resNum[ASCCOMM_CCU_RES_DESC_TYPE_COUNT]; // 各类资源诉求数量
} asccomm_ccu_res_desc;

/**
 * @brief 查询指定 Kernel 在目标 ioDie 上的资源诉求数量。
 *
 * 该接口对目标 kernel_func 执行一次资源诉求统计（回放 Kernel 函数体并记录资源使用），按 die_id
 * 汇总 Loop、CCU Buffer、Variable、Address、Event、Mission、Instruction 七类资源数量写入
 * res_desc->resNum[]。查询为规划视图，仅返回资源诉求数量，不实际分配资源。
 *
 * @param[in] ins_handle CCU 实例不透明句柄，标识资源快照所属实例，不可为 0。
 * @param[in] die_id 待查询资源的 ioDie 编号，取值范围 [0, CCU_MAX_IODIE_NUM)。
 * @param[in] kernel_func CCU Kernel 函数指针，不可为 nullptr。
 * @param[in] kernel_args Kernel 参数数组；arg_num == 0 时可为 nullptr。
 * @param[in] arg_num Kernel 参数个数，当前仅支持 0 或 1。
 * @param[out] res_desc 资源诉求查询结果，不可为 nullptr，由调用方提供有效内存。
 *
 * @return ccu_result。CCU_SUCCESS 成功；CCU_E_PTR 入参无效（ins_handle 为 0 或含空指针）；
 *         CCU_E_PARA die_id 越界或 arg_num 非法；CCU_E_NOT_FOUND 实例不存在；CCU_E_INTERNAL 内部统计失败。
 *
 * @note 仅允许 host 端调用，不能在 Kernel 函数体内调用；调用前须已通过 aclrtSetDevice 设置设备上下文；
 *       ins_handle 必须为当前设备上的有效实例句柄。
 */
extern ccu_result asccomm_ccu_kernel_query_res_req(
    CcuInsHandle ins_handle, uint32_t die_id, const void* kernel_func, const void** kernel_args, uint32_t arg_num,
    asccomm_ccu_res_desc* res_desc);

#ifdef __cplusplus
}
#endif

#endif // CCU_RES_QUERY_H
