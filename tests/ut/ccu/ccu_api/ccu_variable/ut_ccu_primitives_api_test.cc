/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

// 覆盖 ccu_primitives_api.cc 中 load/store 的 array<variable> 重载入参校验：
// num 为 0、num 超过数组长度、空数组（size() 为 0）均在取 v_arr[0] 之前返回 CCU_E_PARA，
// 合法范围时把首元素句柄与 num 原样转发给底层 C 接口。
#include "ccu_variable_ut_stub.h"

#include "ccu/ccu_api/ccu_primitives.h"
#include "ccu/ccu_api/ccu_variable.h"

#include <gtest/gtest.h>

namespace ccu = ::asc::ccu;
using asc::ut::kernel_call;

namespace {

class CcuArrayVarPrimitiveTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        asc::ut::set_current_kernel(asc::ut::recording_kernel());
        asc::ut::clear_calls();
    }

    void TearDown() override { asc::ut::set_current_kernel(nullptr); }
};

// ==================== load(立即数地址, array, num) ====================

TEST_F(CcuArrayVarPrimitiveTest, LoadImmAddr_EmptyArray_ReturnsPara)
{
    ccu::array<ccu::variable> vArr(0);
    EXPECT_EQ(ccu::load(0x1000ULL, vArr, 1), ccu_result::CCU_E_PARA);
    EXPECT_EQ(asc::ut::count_of("load_var"), 0U);
}

TEST_F(CcuArrayVarPrimitiveTest, LoadImmAddr_NumZero_ReturnsPara)
{
    ccu::array<ccu::variable> vArr(2);
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::load(0x1000ULL, vArr, 0), ccu_result::CCU_E_PARA);
    EXPECT_EQ(asc::ut::count_of("load_var"), 0U);
}

TEST_F(CcuArrayVarPrimitiveTest, LoadImmAddr_NumExceedsSize_ReturnsPara)
{
    ccu::array<ccu::variable> vArr(2);
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::load(0x1000ULL, vArr, 3), ccu_result::CCU_E_PARA);
    EXPECT_EQ(asc::ut::count_of("load_var"), 0U);
}

TEST_F(CcuArrayVarPrimitiveTest, LoadImmAddr_ValidRange_ForwardsFirstHandle)
{
    ccu::array<ccu::variable> vArr(2);
    const ccu_variable_handle first = vArr[0].handle;
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::load(0x1000ULL, vArr, 2), ccu_result::CCU_SUCCESS);
    const kernel_call* call = asc::ut::last_call("load_var");
    ASSERT_NE(call, nullptr);
    EXPECT_EQ(call->args[0], 0x1000ULL);
    EXPECT_EQ(call->args[1], first);
    EXPECT_EQ(call->args[2], 2U);
}

// ==================== load(variable 地址, array, num) ====================

TEST_F(CcuArrayVarPrimitiveTest, LoadVarAddr_EmptyArray_ReturnsPara)
{
    ccu::variable addrVar;
    ccu::array<ccu::variable> vArr(0);
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::load(addrVar, vArr, 1), ccu_result::CCU_E_PARA);
    EXPECT_EQ(asc::ut::count_of("ccu_load_var_from_var_addr"), 0U);
}

TEST_F(CcuArrayVarPrimitiveTest, LoadVarAddr_ValidRange_ForwardsFirstHandle)
{
    ccu::variable addrVar;
    ccu::array<ccu::variable> vArr(1);
    const ccu_variable_handle first = vArr[0].handle;
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::load(addrVar, vArr, 1), ccu_result::CCU_SUCCESS);
    const kernel_call* call = asc::ut::last_call("ccu_load_var_from_var_addr");
    ASSERT_NE(call, nullptr);
    EXPECT_EQ(call->args[0], addrVar.handle);
    EXPECT_EQ(call->args[1], first);
    EXPECT_EQ(call->args[2], 1U);
}

// ==================== store(立即数地址, array, num) ====================

TEST_F(CcuArrayVarPrimitiveTest, StoreImmAddr_EmptyArray_ReturnsPara)
{
    ccu::array<ccu::variable> vArr(0);
    EXPECT_EQ(ccu::store(0x2000ULL, vArr, 1), ccu_result::CCU_E_PARA);
    EXPECT_EQ(asc::ut::count_of("store_var"), 0U);
}

TEST_F(CcuArrayVarPrimitiveTest, StoreImmAddr_ValidRange_ForwardsFirstHandle)
{
    ccu::array<ccu::variable> vArr(2);
    const ccu_variable_handle first = vArr[0].handle;
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::store(0x2000ULL, vArr, 2), ccu_result::CCU_SUCCESS);
    const kernel_call* call = asc::ut::last_call("store_var");
    ASSERT_NE(call, nullptr);
    EXPECT_EQ(call->args[0], 0x2000ULL);
    EXPECT_EQ(call->args[1], first);
    EXPECT_EQ(call->args[2], 2U);
}

// ==================== store(variable 地址, array, num) ====================

TEST_F(CcuArrayVarPrimitiveTest, StoreVarAddr_EmptyArray_ReturnsPara)
{
    ccu::variable addrVar;
    ccu::array<ccu::variable> vArr(0);
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::store(addrVar, vArr, 1), ccu_result::CCU_E_PARA);
    EXPECT_EQ(asc::ut::count_of("ccu_store_var_to_var_addr"), 0U);
}

TEST_F(CcuArrayVarPrimitiveTest, StoreVarAddr_ValidRange_ForwardsFirstHandle)
{
    ccu::variable addrVar;
    ccu::array<ccu::variable> vArr(1);
    const ccu_variable_handle first = vArr[0].handle;
    asc::ut::clear_calls();
    EXPECT_EQ(ccu::store(addrVar, vArr, 1), ccu_result::CCU_SUCCESS);
    const kernel_call* call = asc::ut::last_call("ccu_store_var_to_var_addr");
    ASSERT_NE(call, nullptr);
    EXPECT_EQ(call->args[0], addrVar.handle);
    EXPECT_EQ(call->args[1], first);
    EXPECT_EQ(call->args[2], 1U);
}

} // namespace

// ==================== 随路reduce统一前端类型校验 ====================
// 类型/算子/组合校验统一在ccu_primitives_api.cc接口前端完成：非法取值抛携带
// CCU_E_NOT_SUPPORT的ccu_exception并中断（录制桩不可达），由<<<>>>注册入口统一接住。

TEST_F(CcuArrayVarPrimitiveTest, LocalReduceMemToMem_IllegalType_ThrowsNotSupport)
{
    ccu::local_addr dst;
    ccu::local_addr src;
    ccu::variable len;
    ccu::event evt;
    for (int t : {HCCL_DATA_TYPE_UINT8, HCCL_DATA_TYPE_UINT16, HCCL_DATA_TYPE_FP8E4M3, HCCL_DATA_TYPE_RESERVED}) {
        try {
            ccu::local_reduce(dst, src, len, static_cast<HcclDataType>(t), HCCL_REDUCE_SUM, evt);
            FAIL() << "should throw for data_type " << t;
        } catch (const ccu::detail::ccu_exception& e) {
            EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
            EXPECT_NE(std::string(e.what()).find("local_reduce"), std::string::npos);
        }
    }
    EXPECT_EQ(asc::ut::count_of("local_mem_reduce"), 0U);

    try {
        ccu::local_reduce(dst, src, len, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_PROD, evt);
        FAIL() << "should throw for PROD";
    } catch (const ccu::detail::ccu_exception& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }
}

TEST_F(CcuArrayVarPrimitiveTest, LocalReduceMemToMem_ValidType_ForwardsToStub)
{
    ccu::local_addr dst;
    ccu::local_addr src;
    ccu::variable len;
    ccu::event evt;
    EXPECT_EQ(ccu::local_reduce(dst, src, len, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM, evt), ccu_result::CCU_SUCCESS);
    EXPECT_EQ(asc::ut::count_of("local_mem_reduce"), 1U);
}

TEST_F(CcuArrayVarPrimitiveTest, LocalReduceBuffer_IllegalTypeOrCombo_ThrowsNotSupport)
{
    const uint32_t count = 2;
    ccu::array<ccu::ccu_buffer> bufs(4);
    ccu::variable len;
    ccu::event evt;

    // UINT16同精度：组合合法但类型不在buf_reduce指令类型集（历史为深层CCU_E_INTERNAL，统一后前置拦截）
    try {
        ccu::local_reduce(bufs.data(), count, HCCL_DATA_TYPE_UINT16, HCCL_DATA_TYPE_UINT16, HCCL_REDUCE_SUM, len, evt);
        FAIL() << "should throw for UINT16 same-precision";
    } catch (const ccu::detail::ccu_exception& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
        EXPECT_NE(std::string(e.what()).find("local_reduce"), std::string::npos);
    }

    // 非法组合：低精度输入未搭配升精度输出（INT8→INT8 SUM）
    try {
        ccu::local_reduce(bufs.data(), count, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_INT8, HCCL_REDUCE_SUM, len, evt);
        FAIL() << "should throw for INT8->INT8 SUM";
    } catch (const ccu::detail::ccu_exception& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }

    // 非法组合：非SUM升精度（INT8→FP32 MAX）
    try {
        ccu::local_reduce(bufs.data(), count, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_MAX, len, evt);
        FAIL() << "should throw for INT8->FP32 MAX";
    } catch (const ccu::detail::ccu_exception& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
    }

    // count超上限：抛CCU_E_PARA
    try {
        ccu::array<ccu::ccu_buffer> bufs9(9);
        ccu::local_reduce(bufs9.data(), 9, HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM, len, evt);
        FAIL() << "should throw for count>8";
    } catch (const ccu::detail::ccu_exception& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_PARA);
    }
    EXPECT_EQ(asc::ut::count_of("local_buffer_reduce"), 0U);
}

TEST_F(CcuArrayVarPrimitiveTest, LocalReduceBuffer_ValidCombo_ForwardsToStub)
{
    ccu::array<ccu::ccu_buffer> bufs(4); // 2路INT8输入升FP32输出：膨胀比例4，槽位数4
    ccu::variable len;
    ccu::event evt;
    EXPECT_EQ(
        ccu::local_reduce(bufs.data(), 2, HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32, HCCL_REDUCE_SUM, len, evt),
        ccu_result::CCU_SUCCESS);
    EXPECT_EQ(asc::ut::count_of("local_buffer_reduce"), 1U);
}

TEST_F(CcuArrayVarPrimitiveTest, ReadReduce_IllegalType_ThrowsNotSupport)
{
    ccu::local_addr dst;
    ccu::remote_addr remote;
    ccu::variable len;
    ccu::event evt;
    try {
        ccu::read_reduce(0, dst, remote, len, HCCL_DATA_TYPE_UINT8, HCCL_REDUCE_SUM, evt);
        FAIL() << "should throw for UINT8";
    } catch (const ccu::detail::ccu_exception& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
        EXPECT_NE(std::string(e.what()).find("read_reduce"), std::string::npos);
    }
    EXPECT_EQ(asc::ut::count_of("read_mem_to_mem_reduce"), 0U);

    EXPECT_EQ(
        ccu::read_reduce(0, dst, remote, len, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_MAX, evt), ccu_result::CCU_SUCCESS);
    EXPECT_EQ(asc::ut::count_of("read_mem_to_mem_reduce"), 1U);
}

TEST_F(CcuArrayVarPrimitiveTest, WriteReduce_IllegalType_ThrowsNotSupport)
{
    ccu::local_addr src;
    ccu::remote_addr remote;
    ccu::variable len;
    ccu::event evt;
    try {
        ccu::write_reduce(0, remote, src, len, HCCL_DATA_TYPE_UINT16, HCCL_REDUCE_MIN, evt);
        FAIL() << "should throw for UINT16";
    } catch (const ccu::detail::ccu_exception& e) {
        EXPECT_EQ(e.code(), ccu_result::CCU_E_NOT_SUPPORT);
        EXPECT_NE(std::string(e.what()).find("write_reduce"), std::string::npos);
    }
    EXPECT_EQ(asc::ut::count_of("write_mem_to_mem_reduce"), 0U);

    EXPECT_EQ(
        ccu::write_reduce(0, remote, src, len, HCCL_DATA_TYPE_INT8, HCCL_REDUCE_SUM, evt), ccu_result::CCU_SUCCESS);
    EXPECT_EQ(asc::ut::count_of("write_mem_to_mem_reduce"), 1U);
}
