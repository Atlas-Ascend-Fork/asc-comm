/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_api/resource/representation/reps/translator/ccu_rep_translator_v1.h"
#include "ccu_api/resource/representation/reps/translator/ccu_ins_generater_v1.h"
#include "ccu_api/resource/representation/reps/translator/ccu_ins_generater_v2.h"
#include "ccu_api/resource/representation/reps/translator/ccu_rep_reference_manager_v1.h"
#include "ccu_api/resource/representation/reps/control/ccu_rep_funcblock_v1.h"
#include "ccu_api/resource/representation/reps/control/ccu_rep_funccall_v1.h"
#include "ccu_api/resource/representation/reps/loop/ccu_rep_loopblock_v1.h"
#include "ccu_api/resource/representation/reps/loop/ccu_rep_loop_v1.h"
#include "ccu_api/resource/representation/reps/loop/ccu_rep_loopcall_v1.h"
#include "ccu_api/resource/representation/reps/common/ccu_rep_nop_v1.h"
#include "ccu_api/resource/representation/reps/common/ccu_rep_loadarg_v1.h"
#include "ccu_api/resource/representation/reps/common/ccu_rep_load_var_v1.h"
#include "ccu_api/resource/representation/reps/data/ccu_rep_loccpy_v1.h"
#include "ccu_api/resource/representation/reps/arithmetic/ccu_rep_assign_v1.h"
#include "ccu_api/resource/representation/interface/ccu_datatype_v1.h"
#include "ccu_api/resource/microcode/ccu_microcode_v1.h"
#include "ccu_api/resource/microcode_opt/config/barrier_config.h"
#include "ccu_api/resource/kernel/ccu_kernel.h"
#include <gtest/gtest.h>

using CcuUtException = ::asc::ccu::detail::ccu_exception;

namespace asc {
namespace ccu_rep {
namespace {

class CcuRepTranslatorTest : public ::testing::Test {
protected:
    ccu_ins_generater_v1 insGen{};
    std::shared_ptr<ccu_rep_reference_manager> refMgr{std::make_shared<ccu_rep_reference_manager>(0)};
    trans_dep dep{};
    ccu_kernel kernel{}; // common_process 需要真实 kernel (get_const_value2_var_map)

    void SetUp() override
    {
        dep.die_id = 0;
        dep.reserve_xn_id = 100;
        dep.reserve_gsa_id = 200;
        dep.reserve_cke_id = 300;
        ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_V1);
    }

    void TearDown() override { ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_V1); }
};

TEST_F(CcuRepTranslatorTest, Constructor_InvalidVersion_Throws)
{
    ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_INVALID);
    trans_dep local_dep{};
    EXPECT_THROW(ccu_rep_translator translator(refMgr, local_dep), CcuUtException);
}

TEST_F(CcuRepTranslatorTest, GetInstrNum_V1_Is4) { EXPECT_EQ(ccu_rep_translator::get_instr_num(), 4u); }

TEST_F(CcuRepTranslatorTest, GetInstrNum_V2_Is13)
{
    ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_V2);
    EXPECT_EQ(ccu_rep_translator::get_instr_num(), 13u);
}

TEST_F(CcuRepTranslatorTest, GetRes_PopulatesAllResourceTypes)
{
    // 历史 GTEST_SKIP 原因（全量运行静态状态干扰）已定位为桩库与 UT 目标
    // CXX11 ABI 不一致（见 tests/ccu/stub/CMakeLists.txt 注释），修复后恢复启用。
    ccu_rep_translator translator(refMgr, dep);
    ccu_rep_resource res;
    translator.get_res(res);

    EXPECT_EQ(res.variable[dep.die_id].size(), static_cast<size_t>(ccu_translator_xn_num));
    EXPECT_EQ(res.address[dep.die_id].size(), static_cast<size_t>(ccu_translator_gsa_num));
    EXPECT_EQ(res.completed_event[dep.die_id].size(), static_cast<size_t>(ccu_translator_cke_num));
}

TEST_F(CcuRepTranslatorTest, Translate_EmptyRepVec_V1)
{
    ccu_rep_translator translator(refMgr, dep);
    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    // 3 条通用指令 + 1 条终止指令
    EXPECT_EQ(info.start_instr_id, 0u);
    EXPECT_EQ(info.instr_count, 4u);
    EXPECT_EQ(info.instr_vec.size(), 4u);
}

TEST_F(CcuRepTranslatorTest, Translate_SimpleNop_V1)
{
    ccu_rep_translator translator(refMgr, dep);
    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(std::make_shared<ccu_rep_nop>(&insGen));

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_EQ(info.start_instr_id, 0u);
    EXPECT_EQ(info.instr_count, 5u); // 3 通用 + 1 nop + 1 终止
    EXPECT_GT(info.mission_instr_count, 0u);
    EXPECT_GE(info.mission_start_instr_id, info.start_instr_id);
}

TEST_F(CcuRepTranslatorTest, Translate_StartInstrIdOffset_V1)
{
    ccu_rep_translator translator(refMgr, dep);
    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(std::make_shared<ccu_rep_nop>(&insGen));

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/100);
    EXPECT_EQ(info.start_instr_id, 100u);
    EXPECT_EQ(info.instr_count, 5u);
}

TEST_F(CcuRepTranslatorTest, Translate_WithLoopBlock_V1)
{
    ccu_rep_translator translator(refMgr, dep);

    auto loop_block = std::make_shared<ccu_rep_loop_block>(&insGen, "my_loop");
    loop_block->append(std::make_shared<ccu_rep_nop>(&insGen));
    loop_block->append(std::make_shared<ccu_rep_nop>(&insGen));

    variable loop_param_(nullptr);
    auto loop = std::make_shared<ccu_rep_loop>(&insGen, "my_loop", loop_param_);

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(loop_block);
    rep_vec.push_back(loop);

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_GE(info.instr_count, 4u);
}

TEST_F(CcuRepTranslatorTest, Translate_UnknownLoopLabel_Throws)
{
    ccu_rep_translator translator(refMgr, dep);

    variable loop_param_(nullptr);
    auto loop = std::make_shared<ccu_rep_loop>(&insGen, "undefined_label", loop_param_);

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(loop);

    EXPECT_THROW(translator.translate(&kernel, rep_vec, 0), CcuUtException);
}

TEST_F(CcuRepTranslatorTest, Translate_FuncBlockAndCall_V1)
{
    ccu_rep_translator translator(refMgr, dep);

    auto func_block = std::make_shared<ccu_rep_func_block>(&insGen, "my_func");
    func_block->append(std::make_shared<ccu_rep_nop>(&insGen));

    auto func_call = std::make_shared<ccu_rep_func_call>(&insGen, "my_func");

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(func_block);
    rep_vec.push_back(func_call);

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_GE(info.instr_count, 4u);
}

TEST_F(CcuRepTranslatorTest, Translate_FuncCallUnknownLabel_Throws)
{
    ccu_rep_translator translator(refMgr, dep);

    auto func_call = std::make_shared<ccu_rep_func_call>(&insGen, "no_such_func");

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(func_call);

    EXPECT_THROW(translator.translate(&kernel, rep_vec, 0), CcuUtException);
}

TEST_F(CcuRepTranslatorTest, Translate_LoadArgSortedByFullArgId_V1)
{
    ccu_rep_translator translator(refMgr, dep);

    variable var_a_(nullptr);
    variable var_b_(nullptr);
    var_a_.reset(1); // full_arg_id=5 的目标变量
    var_b_.reset(2); // full_arg_id=1 的目标变量

    // 故意乱序: full_arg_id 大的在前
    auto load_hi = std::make_shared<ccu_rep_load_arg>(&insGen, var_a_, 0, 5);
    auto load_lo = std::make_shared<ccu_rep_load_arg>(&insGen, var_b_, 0, 1);

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(load_hi);
    rep_vec.push_back(load_lo);

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_GE(info.instr_count, 6u);

    // 精确断言：排序后 load_sqe_args_to_xn 指令应按 full_arg_id 升序生成
    // full_arg_id=1（var_b_.id()=2）在前，full_arg_id=5（var_a_.id()=1）在后
    // V1 主序列头 3 条为初始化指令，之后依次为排序后的 load_arg 指令
    // 编码使用 arg_id（本地序号）而非 full_arg_id（全局序号），
    // 排序结果通过 xn_id 的先后顺序验证
    std::vector<uint16_t> load_xn_ids;
    for (const auto& instr : info.instr_vec) {
        if (instr.header.type == 0x0 && instr.header.code == 0x1) { // load type=0x0, LOADSQEARGSTOX_CODE=0x1
            load_xn_ids.push_back(instr.v1.load_sqe_args_to_xn.xn_id);
        }
    }
    ASSERT_EQ(load_xn_ids.size(), 2u) << "应恰好生成2条load_sqe_args_to_xn指令";
    EXPECT_EQ(load_xn_ids[0], 2u) << "full_arg_id=1 的目标变量 id=2 应排在第一位（排序生效）";
    EXPECT_EQ(load_xn_ids[1], 1u) << "full_arg_id=5 的目标变量 id=1 应排在第二位（排序生效）";
}

TEST_F(CcuRepTranslatorTest, Translate_V2_RunsOptimizer)
{
    ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_V2);
    ccu_rep_translator translator(refMgr, dep);

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(std::make_shared<ccu_rep_nop>(&insGen));

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_EQ(info.start_instr_id, 0u);
    EXPECT_GT(info.instr_count, 0u);
}

TEST_F(CcuRepTranslatorTest, Translate_V2_MarksTokenConstantAsSecret)
{
    ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_V2);
    ccu_rep_translator translator(refMgr, dep);

    constexpr uint64_t token_value = 0x123456789ABCDEF0ULL;
    constexpr uint64_t normal_value = 0xDEADBEEFULL;
    ASSERT_EQ(kernel.add2_const_value2_var_map({normal_value, token_value}, {token_value}), HCCL_SUCCESS);

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);

    size_t token_instr_num = 0;
    size_t normal_instr_num = 0;
    for (const auto& instr : info.instr_vec) {
        if (instr.header.type == 0x0 && instr.header.code == 0x2 && instr.v2.load_imd_to_x.immediate == token_value) {
            ++token_instr_num;
            EXPECT_EQ(instr.v2.load_imd_to_x.sec_flag, ccu_load_to_xn_sec_info);
        }
        if (instr.header.type == 0x0 && instr.header.code == 0x2 && instr.v2.load_imd_to_x.immediate == normal_value) {
            ++normal_instr_num;
            EXPECT_EQ(instr.v2.load_imd_to_x.sec_flag, 0);
        }
    }
    EXPECT_EQ(token_instr_num, 1u);
    EXPECT_EQ(normal_instr_num, 1u);
}

TEST_F(CcuRepTranslatorTest, PrepareConstValue_V2_LocalReduceRegistersChannelConstant)
{
    ccu_ins_generater_v2 generator{};
    ccu_kernel kernel{};
    trans_dep local_dep{};
    local_dep.reserve_channal_id[0] = 0x5678;

    ccu_rep_context context;
    variable len{&context};
    completed_event sem{&context};
    address dst_addr;
    variable dst_token;
    address src_addr;
    variable src_token;
    local_addr dst{dst_addr, dst_token};
    local_addr src{src_addr, src_token};

    ccu_rep_loc_cpy rep(&generator, dst, src, len, /*data_type=*/1, /*op_type=*/2, sem, /*mask=*/0xF);

    ASSERT_EQ(generator.prepare_const_value(&rep, local_dep, &kernel), HcclResult::HCCL_SUCCESS);
    EXPECT_EQ(kernel.get_const_value2_var_map().size(), 1u);
    EXPECT_EQ(kernel.get_const_value2_var_map().count(0x5678), 1u);
    EXPECT_FALSE(kernel.is_sec_const_value(0x5678));
}

TEST_F(CcuRepTranslatorTest, Translate_EmptyRepVec_V2_DoesNotGenerateGsaInstruction)
{
    ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_V2);
    ccu_rep_translator translator(refMgr, dep);
    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_EQ(info.start_instr_id, 0u);
    // V2 mission 序言 3 条 + FinishMainBlock 固定 10 条。
    EXPECT_EQ(info.instr_count, 13u);
    ASSERT_EQ(info.instr_vec.size(), 13u);

    // 前 2 条为 AssignI，即 V2 LoadImdToXn；第 3 条为 SetCKE；末尾 10 条为 NOP。
    EXPECT_EQ(info.instr_vec[0].header.type, 0x0);
    EXPECT_EQ(info.instr_vec[0].header.code, 0x2);
    EXPECT_EQ(info.instr_vec[1].header.type, 0x0);
    EXPECT_EQ(info.instr_vec[1].header.code, 0x2);
    EXPECT_EQ(info.instr_vec[2].header.type, 0x1);
    for (size_t i = 3; i < info.instr_vec.size(); ++i) {
        EXPECT_EQ(info.instr_vec[i].header.type, 0x0) << "index=" << i;
        EXPECT_EQ(info.instr_vec[i].header.code, 0x9) << "index=" << i;
    }
}

TEST_F(CcuRepTranslatorTest, TranslateAssign_Var_V1)
{
    ccu_rep_translator translator(refMgr, dep);

    variable var_(nullptr);
    var_.reset(3);
    auto assign = std::make_shared<ccu_rep_assign>(&insGen, var_, uint64_t(0xABCD));

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(assign);

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_GE(info.instr_count, 5u);

    // 在生成指令中查找 immediate (load type=0x0, imd_to_xn code=0x3)
    bool found = false;
    for (const auto& instr : info.instr_vec) {
        if (instr.header.type == 0x0 && instr.header.code == 0x3 && instr.v1.load_imd_to_xn.immediate == 0xABCD) {
            found = true;
            break;
        }
    }
    EXPECT_TRUE(found);
}

TEST_F(CcuRepTranslatorTest, SetGetTransDep_RoundTrip)
{
    ccu_rep_translator translator(refMgr, dep);
    trans_dep new_dep{};
    new_dep.logical_id = 42;
    translator.set_trans_dep(new_dep);
    EXPECT_EQ(translator.get_trans_dep().logical_id, 42);
}

TEST_F(CcuRepTranslatorTest, BindResource_SetsReserveIds)
{
    ccu_rep_translator translator(refMgr, dep);

    // 先调用 translate 触发 common_process → bind_resource，
    // 通过 get_res() 取出翻译器持有的资源句柄
    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    (void)translator.translate(&kernel, rep_vec, 0);

    ccu_rep_resource res{};
    translator.get_res(res);

    // 翻译器持有 var_[xn_num]/addr_[gsa_num]/signal_[cke_num]，
    // 在 die=0 槽位上为三类资源的首项设置互不相同的物理 ID
    constexpr uint16_t expected_xn_id = 10;
    constexpr uint16_t expected_gsa_id = 20;
    constexpr uint16_t expected_cke_id = 30;
    ASSERT_FALSE(res.variable[0].empty()) << "翻译器应持有至少1个variable";
    ASSERT_FALSE(res.address[0].empty()) << "翻译器应持有至少1个address";
    ASSERT_FALSE(res.completed_event[0].empty()) << "翻译器应持有至少1个completed_event";
    res.variable[0][0].reset(expected_xn_id);
    res.address[0][0].reset(expected_gsa_id);
    res.completed_event[0][0].reset(expected_cke_id);

    // 重新触发 bind_resource（再次 translate），使 reserve id 绑定到新设置的 ID
    (void)translator.translate(&kernel, rep_vec, 0);

    const trans_dep& bound = translator.get_trans_dep();
    // 精确断言：三个 reserve id 应分别等于 var_[0]/addr_[0]/signal_[0] 的物理 ID
    EXPECT_EQ(bound.reserve_xn_id, expected_xn_id) << "reserve_xn_id 应取自 var_[0].id()，而非其他资源或槽位";
    EXPECT_EQ(bound.reserve_gsa_id, expected_gsa_id) << "reserve_gsa_id 应取自 addr_[0].id()，而非其他资源或槽位";
    EXPECT_EQ(bound.reserve_cke_id, expected_cke_id) << "reserve_cke_id 应取自 signal_[0].id()，而非其他资源或槽位";
}

TEST_F(CcuRepTranslatorTest, Translate_FuncBlock_IsFuncBlockFlag)
{
    ccu_rep_translator translator(refMgr, dep);

    auto func_block = std::make_shared<ccu_rep_func_block>(&insGen, "flag_func");
    func_block->append(std::make_shared<ccu_rep_nop>(&insGen));

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(func_block);

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0, /*is_func_block=*/true);
    EXPECT_GT(info.instr_count, 0u);
}

TEST_F(CcuRepTranslatorTest, Translate_V2_PinnedGroupsFollowReboundVariableIds)
{
    ccu_ins_generater_v2 v2Gen{};
    ccu_kernel local_kernel{};
    trans_dep local_dep{};

    constexpr uint64_t mem_token_value = 0x1234;
    constexpr uint64_t byte_len_value = HCOMM_CCU_RESOURCE_XN_PER_SIZE * 3;
    ASSERT_EQ(
        local_kernel.add2_const_value2_var_map({mem_token_value, byte_len_value}, {mem_token_value}), HCCL_SUCCESS);
    local_dep.mem_token_info = mem_token_value;
    local_dep.die_id = dep.die_id;
    local_dep.reserve_xn_id = dep.reserve_xn_id;
    local_dep.reserve_cke_id = dep.reserve_cke_id;

    ccu_rep_translator::set_ccu_version(HCOMM_CCU_VERSION_V2);
    ccu_rep_translator translator(refMgr, local_dep);

    variable base = local_kernel.create_variable();
    base.reset(2);
    auto load_rep = std::make_shared<ccu_rep_load_var>(&v2Gen, base, base, /*num=*/3);
    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec{load_rep};

    (void)translator.translate(&local_kernel, rep_vec, 0);

    // 模拟 manager 在翻译前执行的资源重绑定：数组从虚拟 id 2~4 重绑到物理 id 32~34。
    base.reset(32);
    // 翻译状态属于 rep 自身。复位后二次 translate 才会按重绑定后的 id 重新生成指令。
    load_rep->translated_ = false;
    ASSERT_EQ(load_rep->get_var().id(), 32u);
    auto info = translator.translate(&local_kernel, rep_vec, 0);
    ASSERT_EQ(info.instr_count, info.instr_vec.size());
    EXPECT_TRUE(load_rep->translated());

    bool load_immediate_id_32 = false;
    bool load_data_src_32 = false;
    for (const auto& instr : info.instr_vec) {
        // V2 的 rep_load_var 先把目标数组首地址写入 comm Xn，因此 id 32 是 immediate；
        // 后续 LoadFromMem 的 xs_id 再读取这个数组首地址。
        if (instr.header.type == 0x0 && instr.header.code == 0x2 && instr.v2.load_imd_to_x.immediate == 32) {
            load_immediate_id_32 = true;
        }
        if (instr.header.type == 0x0 && instr.header.code == 0xA && instr.v2.load.xs_id == 32) {
            load_data_src_32 = true;
        }
    }
    EXPECT_TRUE(load_immediate_id_32);
    EXPECT_TRUE(load_data_src_32);
}

TEST_F(CcuRepTranslatorTest, Translate_FuncBlockAndCall_VariableListArgs_V1)
{
    ccu_rep_translator translator(refMgr, dep);

    variable v1(nullptr);
    variable v2(nullptr);
    variable v3(nullptr);
    v1.reset(10);
    v2.reset(11);
    v3.reset(12);

    auto func_block = std::make_shared<ccu_rep_func_block>(&insGen, "var_list_func");
    func_block->define_in_arg(std::vector<variable>{v1, v2});
    func_block->define_out_arg(std::vector<variable>{v3});
    func_block->append(std::make_shared<ccu_rep_nop>(&insGen));

    auto func_call = std::make_shared<ccu_rep_func_call>(&insGen, "var_list_func");
    func_call->set_in_arg(std::vector<variable>{v1, v2});
    func_call->set_out_arg(std::vector<variable>{v3});

    std::vector<std::shared_ptr<ccu_rep_base>> rep_vec;
    rep_vec.push_back(func_block);
    rep_vec.push_back(func_call);

    auto info = translator.translate(&kernel, rep_vec, /*start_instr_id=*/0);
    EXPECT_GE(info.instr_count, 4u);
}

} // namespace
} // namespace ccu_rep
} // namespace asc
