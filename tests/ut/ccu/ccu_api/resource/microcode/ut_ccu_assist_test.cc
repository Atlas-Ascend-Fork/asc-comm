/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_api/resource/microcode/ccu_assist_v1.h"
#include "ccu_api/resource/microcode/ccu_microcode_v1.h"
#include "ccu_api_exception.h"
#include <gtest/gtest.h>

#include "ccu/ccu_api/ccu_utils.h"

using CcuUtException = ::asc::ccu::detail::ccu_exception;

namespace asc {
namespace ccu_rep {
namespace {

// ccu_exception 的 what_ 为 192 字节定长缓冲，snprintf 超长会静默截断且长度恒不超过 191——
// 长度上限断言无法检出截断。截断必从尾部切起：校验 what() 以完整 "(ccu_result=N)" 后缀结尾，
// 即证明文案未被截断（否则后缀或其尾部会丢失）。
::testing::AssertionResult WhatEndsWithResultSuffix(const std::string& what, ccu_result code)
{
    const std::string suffix = " (ccu_result=" + std::to_string(static_cast<int>(code)) + ")";
    if (what.size() < suffix.size() || what.compare(what.size() - suffix.size(), suffix.size(), suffix) != 0) {
        return ::testing::AssertionFailure()
               << "exception what() is truncated (must end with \"" << suffix << "\"): " << what;
    }
    return ::testing::AssertionSuccess();
}

class CcuAssistTest : public ::testing::Test {};

TEST_F(CcuAssistTest, get_loop_param)
{
    uint64_t loop_ctx_id = 5;
    uint64_t gsa_offset = 100;
    uint64_t loop_iter_num_ = 200;
    uint64_t result = get_loop_param(loop_ctx_id, gsa_offset, loop_iter_num_);

    EXPECT_GT(result, 0);
}

TEST_F(CcuAssistTest, GetLoopParam_ZeroInputs)
{
    uint64_t result = get_loop_param(0, 0, 0);
    EXPECT_EQ(result, 0);
}

TEST_F(CcuAssistTest, get_token)
{
    uint64_t token_id = 10;
    uint64_t token_value = 0xABCD;
    uint64_t token_valid = 1;
    uint64_t result = get_token(token_id, token_value, token_valid);

    EXPECT_GT(result, 0);
}

TEST_F(CcuAssistTest, GetToken_ValidZero)
{
    uint64_t result = get_token(0, 0, 0);
    EXPECT_EQ(result, 0);
}

TEST_F(CcuAssistTest, GetTokenInfo_EncodesQueriedToken) { EXPECT_EQ(get_token_info(0, 0), 1ULL << 52); }

TEST_F(CcuAssistTest, GetCcuReduceType_SUM)
{
    uint16_t result = get_ccu_reduce_type(HCCL_REDUCE_SUM);
    EXPECT_EQ(result, ccu_reduce_sum);
}

TEST_F(CcuAssistTest, GetCcuReduceType_MAX)
{
    uint16_t result = get_ccu_reduce_type(HCCL_REDUCE_MAX);
    EXPECT_EQ(result, ccu_reduce_max);
}

TEST_F(CcuAssistTest, GetCcuReduceType_MIN)
{
    uint16_t result = get_ccu_reduce_type(HCCL_REDUCE_MIN);
    EXPECT_EQ(result, ccu_reduce_min);
}

TEST_F(CcuAssistTest, GetCcuReduceType_Unsupported)
{
    EXPECT_THROW(get_ccu_reduce_type(HCCL_REDUCE_PROD), CcuUtException);
}

TEST_F(CcuAssistTest, GetCcuDataType_FP32_SUM)
{
    uint16_t result = get_ccu_data_type(HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM);
    EXPECT_EQ(result, 0);
}

TEST_F(CcuAssistTest, GetCcuDataType_FP16_SUM)
{
    uint16_t result = get_ccu_data_type(HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM);
    EXPECT_EQ(result, 1);
}

TEST_F(CcuAssistTest, GetCcuDataType_INT32_SUM)
{
    uint16_t result = get_ccu_data_type(HCCL_DATA_TYPE_INT32, HCCL_REDUCE_SUM);
    EXPECT_EQ(result, 9);
}

TEST_F(CcuAssistTest, GetCcuDataType_FP32_MAX)
{
    uint16_t result = get_ccu_data_type(HCCL_DATA_TYPE_FP32, HCCL_REDUCE_MAX);
    EXPECT_EQ(result, 0);
}

TEST_F(CcuAssistTest, GetCcuDataType_INT32_MAX)
{
    uint16_t result = get_ccu_data_type(HCCL_DATA_TYPE_INT32, HCCL_REDUCE_MAX);
    EXPECT_EQ(result, 9);
}

TEST_F(CcuAssistTest, GetCcuDataType_UnsupportedType_SUM)
{
    EXPECT_THROW(get_ccu_data_type(HCCL_DATA_TYPE_RESERVED, HCCL_REDUCE_SUM), CcuUtException);
}

TEST_F(CcuAssistTest, GetCcuDataType_UnsupportedType_MAX)
{
    EXPECT_THROW(
        get_ccu_data_type(static_cast<HcclDataType>(HCCL_DATA_TYPE_FP8E5M2 + 1), HCCL_REDUCE_MAX), CcuUtException);
}

TEST_F(CcuAssistTest, GetUBReduceType_SUM)
{
    uint16_t result = get_ub_reduce_type(HCCL_REDUCE_SUM);
    EXPECT_EQ(result, 10);
}

TEST_F(CcuAssistTest, GetUBReduceType_MAX)
{
    uint16_t result = get_ub_reduce_type(HCCL_REDUCE_MAX);
    EXPECT_EQ(result, 8);
}

TEST_F(CcuAssistTest, GetUBReduceType_MIN)
{
    uint16_t result = get_ub_reduce_type(HCCL_REDUCE_MIN);
    EXPECT_EQ(result, 9);
}

TEST_F(CcuAssistTest, GetUBReduceType_Unsupported)
{
    EXPECT_THROW(get_ub_reduce_type(HCCL_REDUCE_PROD), CcuUtException);
}

TEST_F(CcuAssistTest, GetUBDataType_FP32)
{
    uint16_t result = get_ub_data_type(HCCL_DATA_TYPE_FP32);
    EXPECT_EQ(result, 7);
}

TEST_F(CcuAssistTest, GetUBDataType_FP16)
{
    uint16_t result = get_ub_data_type(HCCL_DATA_TYPE_FP16);
    EXPECT_EQ(result, 6);
}

TEST_F(CcuAssistTest, GetUBDataType_INT32)
{
    uint16_t result = get_ub_data_type(HCCL_DATA_TYPE_INT32);
    EXPECT_EQ(result, 2);
}

TEST_F(CcuAssistTest, GetUBDataType_Unsupported)
{
    EXPECT_THROW(get_ub_data_type(HCCL_DATA_TYPE_RESERVED), CcuUtException);
}

TEST_F(CcuAssistTest, GetUBDataType_Uint8Uint16_Unsupported)
{
    // 随路reduce硬件类型集不含uint8/uint16（曾为超卖映射，已移除），须拒绝。
    EXPECT_THROW(get_ub_data_type(HCCL_DATA_TYPE_UINT8), CcuUtException);
    EXPECT_THROW(get_ub_data_type(HCCL_DATA_TYPE_UINT16), CcuUtException);
}

TEST_F(CcuAssistTest, GetUBDataType_Uint32_Supported) { EXPECT_EQ(get_ub_data_type(HCCL_DATA_TYPE_UINT32), 5); }

TEST_F(CcuAssistTest, CheckUBReduceTypes_LegalSet_Passes)
{
    // 随路reduce合法类型集7类 × 3算子，均应在 rep 构造前通过校验（不抛异常）
    const HcclDataType legal_types[] = {
        HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_INT16, HCCL_DATA_TYPE_INT32, HCCL_DATA_TYPE_UINT32,
        HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_BFP16, HCCL_DATA_TYPE_FP32,
    };
    const HcclReduceOp legal_ops[] = {HCCL_REDUCE_SUM, HCCL_REDUCE_MAX, HCCL_REDUCE_MIN};
    for (HcclDataType t : legal_types) {
        for (HcclReduceOp op : legal_ops) {
            EXPECT_NO_THROW(check_ub_reduce_types("ut_inline_reduce", t, op));
        }
    }
}

TEST_F(CcuAssistTest, CheckUBReduceTypes_IllegalDataType_Rejected)
{
    // 超卖修复后 UINT8/UINT16 以及低精度类型须在 rep 构造前被拦截，异常携带 CCU_E_NOT_SUPPORT
    const HcclDataType illegal_types[] = {
        HCCL_DATA_TYPE_UINT8,   HCCL_DATA_TYPE_UINT16,  HCCL_DATA_TYPE_HIF8,
        HCCL_DATA_TYPE_FP8E4M3, HCCL_DATA_TYPE_FP8E5M2, HCCL_DATA_TYPE_RESERVED,
    };
    for (HcclDataType t : illegal_types) {
        try {
            check_ub_reduce_types("ut_inline_reduce", t, HCCL_REDUCE_SUM);
            FAIL() << "should throw for data_type " << static_cast<int>(t);
        } catch (const CcuUtException& e) {
            EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
            EXPECT_NE(std::string(e.what()).find("ut_inline_reduce"), std::string::npos);
        }
    }
}

TEST_F(CcuAssistTest, CheckUBReduceTypes_IllegalOp_Rejected)
{
    try {
        check_ub_reduce_types("ut_inline_reduce", HCCL_DATA_TYPE_FP16, HCCL_REDUCE_PROD);
        FAIL() << "should throw for HCCL_REDUCE_PROD";
    } catch (const CcuUtException& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
        EXPECT_NE(std::string(e.what()).find("ut_inline_reduce"), std::string::npos);
    }
}

TEST_F(CcuAssistTest, GetBufReduceMsSlotCount_ExpansionDominates)
{
    // 硬件契约：ms_id槽位数 = max(输入路数, 输出膨胀比例)；输出区仅由膨胀比决定、与count无关
    // 1字节低精度输入升FP32=4片、升FP16/BFP16=2片
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(3, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_HIF8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_FP8E4M3, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_FP8E5M2, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM), 2u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_BFP16, HCCL_REDUCE_SUM), 2u);
}

TEST_F(CcuAssistTest, GetBufReduceMsSlotCount_CountDominates)
{
    // count ≥ 膨胀比例时槽位数 = count；同精度及其它合法组合无膨胀（K=1）
    EXPECT_EQ(get_buf_reduce_ms_slot_count(4, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(8, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 8u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(4, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM), 2u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(4, HCCL_DATA_TYPE_UINT8, HCCL_DATA_TYPE_UINT8, HCCL_REDUCE_SUM), 4u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(4, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_MAX), 4u);
}

TEST_F(CcuAssistTest, GetBufReduceMsSlotCount_IllegalCombo_Rejected)
{
    // 非法组合返回0（读缓冲区句柄前拒绝，避免按升精度SUM的槽位数越界读取）：
    // 升精度仅SUM支持；非SUM须同精度；低精度输入的SUM须搭配升精度输出；非低精度输入的SUM须同精度
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_MAX), 0u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_MIN), 0u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(3, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_INT8, HCCL_REDUCE_SUM), 0u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(4, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM), 0u);
    EXPECT_EQ(get_buf_reduce_ms_slot_count(4, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_MAX), 0u);
}

TEST_F(CcuAssistTest, GetParallelParamV2_EncodesFields)
{
    uint64_t result = get_parallel_param_v2(/*repeat_num=*/3, /*repeat_loop_index=*/2, /*total_loop_num=*/7);

    // 位域布局: total_loop_num 占低 10 位, repeat_loop_index 占第 10~18 位, repeat_num 占第 19~27 位
    EXPECT_EQ(result & 0x3FF, 7u);
    EXPECT_EQ((result >> 10) & 0x1FF, 2u);
    EXPECT_EQ((result >> 19) & 0x1FF, 3u);
}

TEST_F(CcuAssistTest, GetParallelParamV2_ZeroInputs) { EXPECT_EQ(get_parallel_param_v2(0, 0, 0), 0); }

TEST_F(CcuAssistTest, GetParallelParamV2_SaturatesEachField)
{
    // 各字段超位宽时按掩码截断: repeat_loop_index 传 10 位值 0x3FF, 9 位字段只保留低 9 位
    uint64_t result = get_parallel_param_v2(0x1FF, 0x3FF, 0x1FF);
    EXPECT_EQ(result & 0x3FF, 0x1FF);
    EXPECT_EQ((result >> 10) & 0x1FF, 0x1FF);
    EXPECT_EQ((result >> 19) & 0x1FF, 0x1FF);
}

TEST_F(CcuAssistTest, CcuCombineTokenInfo_DelegatesToGetToken)
{
    uint64_t combined = ccu_combine_token_info(/*token_id=*/5, /*token_value=*/0xAB, /*token_valid=*/1);
    EXPECT_EQ(combined, get_token(5, 0xAB, 1));
}

TEST_F(CcuAssistTest, CcuCombineTokenInfo_ZeroValid)
{
    uint64_t combined = ccu_combine_token_info(3, 0x10, 0);
    EXPECT_EQ(combined, get_token(3, 0x10, 0));
}

TEST_F(CcuAssistTest, CheckBufReduceTypes_LegalSet_PassesAndOutputsSlot)
{
    // 合法组合通过校验并输出槽位数=max(count, 膨胀比例)
    uint32_t slot = 0;
    EXPECT_NO_THROW(check_buf_reduce_types("ut", 2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM, &slot));
    EXPECT_EQ(slot, 4U);
    EXPECT_NO_THROW(check_buf_reduce_types("ut", 4, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_MAX, &slot));
    EXPECT_EQ(slot, 4U);
    EXPECT_NO_THROW(
        check_buf_reduce_types("ut", 4, HCCL_DATA_TYPE_UINT8, HCCL_DATA_TYPE_UINT8, HCCL_REDUCE_MIN, &slot));
    EXPECT_EQ(slot, 4U);
}

TEST_F(CcuAssistTest, CheckBufReduceTypes_IllegalType_ThrowsNotSupport)
{
    // 类型不在buf_reduce指令类型集：UINT16/UINT32对任意算子、低精度类型对MAX/MIN均拒绝
    uint32_t slot = 0;
    for (int op : {HCCL_REDUCE_SUM, HCCL_REDUCE_MAX, HCCL_REDUCE_MIN}) {
        try {
            check_buf_reduce_types(
                "ut", 2, HCCL_DATA_TYPE_UINT16, HCCL_DATA_TYPE_UINT16, static_cast<HcclReduceOp>(op), &slot);
            FAIL() << "should throw for UINT16, op=" << op;
        } catch (const CcuUtException& e) {
            EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
            EXPECT_NE(std::string(e.what()).find("ut"), std::string::npos);
        }
    }
    try {
        check_buf_reduce_types("ut", 2, HCCL_DATA_TYPE_HIF8, HCCL_DATA_TYPE_HIF8, HCCL_REDUCE_MAX, &slot);
        FAIL() << "should throw for HIF8 MAX";
    } catch (const CcuUtException& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }
    // 非法算子
    try {
        check_buf_reduce_types("ut", 2, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_PROD, &slot);
        FAIL() << "should throw for PROD";
    } catch (const CcuUtException& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }
}

TEST_F(CcuAssistTest, CheckBufReduceTypes_IllegalComboOrCount_Throws)
{
    uint32_t slot = 0;
    // 非法组合：升精度非SUM / 低精度输入未搭配升精度输出 / 非同精度
    try {
        check_buf_reduce_types("ut", 2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_MAX, &slot);
        FAIL() << "should throw for INT8->FP32 MAX";
    } catch (const CcuUtException& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }
    try {
        check_buf_reduce_types("ut", 2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_INT8, HCCL_REDUCE_SUM, &slot);
        FAIL() << "should throw for INT8->INT8 SUM";
    } catch (const CcuUtException& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }
    try {
        check_buf_reduce_types("ut", 4, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM, &slot);
        FAIL() << "should throw for FP16->FP32 SUM";
    } catch (const CcuUtException& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }
    // count超上限：CCU_E_PARA
    try {
        check_buf_reduce_types("ut", 9, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM, &slot);
        FAIL() << "should throw for count>8";
    } catch (const CcuUtException& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_PARA);
    }
}

TEST_F(CcuAssistTest, CheckCondExprSupport_V1ImmOrdered_Rejected)
{
    // V1 + 立即数右值：仅 ==/!= 支持，<、<=、>、>= 在翻译期执行到该语句时即抛 CCU_E_NOT_SUPPORT。
    // 回归背景：此前拖到翻译期才报，且报错文案为取反后的条件（用户写'>'日志显示'<='）。
    struct Case {
        ccu_condition_type type;
        const char* op;
    };
    const Case cases[] = {
        {ccu_condition_lt, "<"}, {ccu_condition_le, "<="}, {ccu_condition_gt, ">"}, {ccu_condition_ge, ">="}};
    // 用最长的对外接口名（CCU_WHILE）覆盖最坏长度，确保文案不超 ccu_exception 缓冲
    for (const auto& item : cases) {
        try {
            check_cond_expr_support("CCU_WHILE", /*is_ccu_v1=*/true, /*is_var_compare=*/false, item.type);
            FAIL() << "should throw for " << item.op;
        } catch (const CcuUtException& e) {
            EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
            // 报错文案须含对外接口名与用户可感知的产品/架构名（不得用内部函数名与内部 V1/V2 词汇）
            EXPECT_NE(std::string(e.what()).find(item.op), std::string::npos) << "expect original op " << item.op;
            EXPECT_NE(std::string(e.what()).find("CCU_WHILE"), std::string::npos);
            EXPECT_EQ(std::string(e.what()).find("if_begin"), std::string::npos);
            EXPECT_EQ(std::string(e.what()).find("while_begin"), std::string::npos);
            EXPECT_EQ(std::string(e.what()).find("do_while_end"), std::string::npos);
            EXPECT_NE(std::string(e.what()).find("950PR&950DT"), std::string::npos);
            EXPECT_NE(std::string(e.what()).find("dav-3510"), std::string::npos);
            // 截断必切尾部：后缀完整即证明 192 字节缓冲内未截断（长度上限断言恒真、检出不了）
            EXPECT_TRUE(WhatEndsWithResultSuffix(std::string(e.what()), ccu_result::CCU_E_NOT_SUPPORT));
        }
    }
}

TEST_F(CcuAssistTest, CheckCondExprSupport_V1ImmEqNe_Passes)
{
    EXPECT_NO_THROW(check_cond_expr_support("ut_if_begin", true, false, ccu_condition_eq));
    EXPECT_NO_THROW(check_cond_expr_support("ut_while_begin", true, false, ccu_condition_ne));
    EXPECT_NO_THROW(check_cond_expr_support("ut_do_while_end", true, false, ccu_condition_eq));
}

TEST_F(CcuAssistTest, CheckCondExprSupport_V1VarCompare_Rejected)
{
    // V1 不支持 variable 间比较（含 ==/!=），全部在翻译期执行到该语句时拦截
    for (int type = ccu_condition_eq; type <= ccu_condition_ge; type++) {
        try {
            // 用最长的对外接口名（CCU_WHILE）覆盖该文案的最坏长度
            check_cond_expr_support("CCU_WHILE", true, true, static_cast<ccu_condition_type>(type));
            FAIL() << "should throw for var-compare cond_type " << type;
        } catch (const CcuUtException& e) {
            EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
            EXPECT_NE(std::string(e.what()).find("variable-to-variable"), std::string::npos);
            EXPECT_NE(std::string(e.what()).find("CCU_WHILE"), std::string::npos);
            EXPECT_EQ(std::string(e.what()).find("if_begin_var"), std::string::npos);
            EXPECT_NE(std::string(e.what()).find("950PR&950DT"), std::string::npos);
            EXPECT_NE(std::string(e.what()).find("dav-3510"), std::string::npos);
            // 截断必切尾部：后缀完整即证明 192 字节缓冲内未截断（长度上限断言恒真、检出不了）
            EXPECT_TRUE(WhatEndsWithResultSuffix(std::string(e.what()), ccu_result::CCU_E_NOT_SUPPORT));
        }
    }
}

TEST_F(CcuAssistTest, CheckCondExprSupport_V2AllPass)
{
    // V2 支持全部六种比较与 var 间比较：一律放行
    for (int type = ccu_condition_eq; type <= ccu_condition_ge; type++) {
        EXPECT_NO_THROW(check_cond_expr_support("ut", false, false, static_cast<ccu_condition_type>(type)));
        EXPECT_NO_THROW(check_cond_expr_support("ut", false, true, static_cast<ccu_condition_type>(type)));
    }
}

} // namespace
} // namespace ccu_rep
} // namespace asc
