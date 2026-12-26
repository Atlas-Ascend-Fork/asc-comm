/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_api/resource/microcode_opt/instruction_scheduler.h"
#include "ccu_api/resource/microcode_opt/config/barrier_config.h"
#include "ccu_api/resource/microcode/ccu_microcode_v1.h"
#include <gtest/gtest.h>

namespace asc {
namespace ccu_opt {
namespace {

using ccu_rep::ccu_instr;
namespace code = instr_code_v2;

ccu_instr make_set_cke(uint16_t wait_cke_id, uint16_t clear_type = 1, uint16_t wait_mask = 1)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::ctrl_type, code::setckbit_code);
    instr.v2.set_cke.wait_cke_id = wait_cke_id;
    instr.v2.set_cke.wait_cke_mask = wait_mask;
    instr.v2.set_cke.clear_type = clear_type;
    return instr;
}

ccu_instr make_clear_cke(uint16_t wait_cke_id, uint16_t clear_type = 0, uint16_t wait_mask = 1)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::ctrl_type, code::clearckbit_code);
    instr.v2.clear_cke.wait_cke_id = wait_cke_id;
    instr.v2.clear_cke.wait_cke_mask = wait_mask;
    instr.v2.clear_cke.clear_type = clear_type;
    return instr;
}

ccu_instr make_nop()
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, code::nop_code);
    return instr;
}

ccu_instr make_loop(uint16_t start_id, uint16_t end_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::ctrl_type, code::loop_code);
    instr.v2.loop.start_instr_id = start_id;
    instr.v2.loop.end_instr_id = end_id;
    instr.v2.loop.xm_id = 1;
    instr.v2.loop.xn_id = 2;
    instr.v2.loop.xp_id = 3;
    return instr;
}

ccu_instr make_loop_group(uint16_t start_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::ctrl_type, code::loopgroup_code);
    instr.v2.loop_group.start_loop_instr_id = start_id;
    instr.v2.loop_group.xn_id = 1;
    instr.v2.loop_group.xm_id = 2;
    instr.v2.loop_group.xp_id = 3;
    return instr;
}

ccu_instr make_load_imd(uint16_t xn_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, code::loadimdtox_code);
    instr.v2.load_imd_to_x.xn_id = xn_id;
    return instr;
}

bool is_nop(const ccu_instr& instr)
{
    return instr.header.type == code::load_type && instr.header.code == code::nop_code;
}

ccu_instr make_loadx_reader(uint16_t xn_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, code::loadstorex_code);
    instr.v2.load_store_x.xso_id = xn_id;
    return instr;
}

ccu_instr make_loadx(uint16_t xn_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, code::loadstorex_code);
    instr.v2.load_store_x.xd_id = xn_id;
    return instr;
}

ccu_instr make_storex(uint16_t array_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, code::storex_code);
    instr.v2.load_store_x.xdo_id = array_id;
    return instr;
}

ccu_instr make_trans_mem_reader(uint16_t xn_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::trans_type, code::transmem_code);
    instr.v2.trans_mem.xs_id = xn_id;
    return instr;
}

ccu_instr make_clearx(uint16_t xn_id, uint16_t xm_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, code::clearx_code);
    instr.v2.clear_x.xn_id = xn_id;
    instr.v2.clear_x.xm_id = xm_id;
    return instr;
}

class InstructionSchedulerTest : public ::testing::Test {
protected:
    instruction_scheduler sched_;
};

TEST_F(InstructionSchedulerTest, EmptyInput_EmptyOutput)
{
    ccu_rep::ccu_instr_info input;

    auto out = sched_.schedule(input);
    EXPECT_TRUE(out.instr_vec.empty());
    EXPECT_EQ(out.instr_count, 0u);
    EXPECT_EQ(sched_.stats().basic_blocks, 0u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
    EXPECT_TRUE(sched_.stats().origin_index.empty());
}

TEST_F(InstructionSchedulerTest, NoCkeDependency_Passthrough)
{
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 100;
    input.instr_vec = {make_load_imd(1), make_load_imd(2), make_nop()};
    input.instr_count = 3;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), 3u);
    EXPECT_EQ(out.start_instr_id, 100u);
    EXPECT_EQ(out.instr_count, 3u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
    EXPECT_EQ(sched_.stats().basic_blocks, 1u);
    // 无重排: origin_index 与输入一一对应
    for (size_t i = 0; i < 3; ++i) {
        EXPECT_EQ(sched_.stats().origin_index[i], static_cast<int32_t>(i));
    }
}

TEST_F(InstructionSchedulerTest, CkeWriteToRead_InsertsLatencyNops)
{
    // setcke 写 cke(5), 紧跟 clearcke 读同一 cke -> 需要补 (latency-1) 条 nop
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {make_set_cke(5), make_clear_cke(5)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    // 第 0 条是 setcke, 中间全是 nop, 最后一条是 clearcke
    EXPECT_EQ(out.instr_vec.front().header.code, code::setckbit_code);
    EXPECT_EQ(out.instr_vec.back().header.code, code::clearckbit_code);
    for (size_t i = 1; i + 1 < out.instr_vec.size(); ++i) {
        EXPECT_TRUE(is_nop(out.instr_vec[i])) << "i=" << i;
    }
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));

    // origin_index: [0, -1 x (L-1), 1]
    const auto& origin = sched_.stats().origin_index;
    ASSERT_EQ(origin.size(), out.instr_vec.size());
    EXPECT_EQ(origin.front(), 0);
    EXPECT_EQ(origin.back(), 1);
    for (size_t i = 1; i + 1 < origin.size(); ++i) {
        EXPECT_EQ(origin[i], -1) << "i=" << i;
    }
}

TEST_F(InstructionSchedulerTest, DifferentCkeIds_NoDependency)
{
    // 写 cke(1) 后读 cke(2), 无依赖不补 nop
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(1), make_clear_cke(2)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
}

TEST_F(InstructionSchedulerTest, FartherThanLatency_NoNop)
{
    // 写 cke 后隔足够多的无关指令再读, 间隔已满足 latency, 不补 nop:
    // writer@0, 需 latency-1 条填充 (读者发射于 cycle=latency)
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.instr_vec.push_back(make_set_cke(3, 1));
    for (int64_t i = 0; i + 1 < latency; ++i) {
        input.instr_vec.push_back(make_load_imd(static_cast<uint16_t>(100 + i)));
    }
    input.instr_vec.push_back(make_clear_cke(3));
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), input.instr_vec.size());
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
}

TEST_F(InstructionSchedulerTest, LaterWriterOverridesEarlier)
{
    // 两次写同一 cke (clear_type=1), 读依赖最近一次写
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(7, 1), make_load_imd(1), make_set_cke(7, 1), make_clear_cke(7)};
    input.instr_count = 4;

    auto out = sched_.schedule(input);
    // 输出末尾应为 clearcke
    EXPECT_EQ(out.instr_vec.back().header.code, code::clearckbit_code);
    // 确实插入了 nop (两次写后读)
    EXPECT_GT(sched_.stats().nop_inserted, 0u);
}

TEST_F(InstructionSchedulerTest, SetCkeAutoClear_TreatedAsWriter)
{
    // clear_type=1 时 setcke/wait_cke_id 同时是写者: setcke(autoclear) 后读需补 nop
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(9, /*clear_type=*/1), make_clear_cke(9)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_GT(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(ccu_rep::ccu_cke_raw_latency - 1));
}

TEST_F(InstructionSchedulerTest, ClearCkeAutoClear_ChainDependency)
{
    // clearcke(autoclear) 写 cke 后, 再一次读同一 cke 也要补 nop
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_clear_cke(4, /*clear_type=*/1), make_clear_cke(4)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_GT(out.instr_vec.size(), 2u);
    EXPECT_EQ(out.instr_vec.back().header.code, code::clearckbit_code);
}

TEST_F(InstructionSchedulerTest, CkeIdZeroMaskNonZero_TrackedAndNopInserted)
{
    // CKE id 0 是合法寄存器（translator 首个 event 恒映射 CKE0，样例全部 wait 都在它上面）：
    // id=0+mask=1 的写后读必须插 NOP——修复前被 id==0 过滤，零 NOP（docs/report.md 缺陷）
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(0), make_clear_cke(0)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

TEST_F(InstructionSchedulerTest, CkeIdZero_DifferentMasks_NoDependency)
{
    // CKE0 的 bit0 与 bit1 相互独立（位级 key）：写 bit0 后读 bit1 无须补 nop
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(0, 1, 0x0001), make_clear_cke(0, 0, 0x0002)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
}

TEST_F(InstructionSchedulerTest, CkeIdZero_HighMaskBits_DifferentBits_NoNop)
{
    // CKE mask 是完整 16bit：bit12 与 bit13 相互独立，不能因 key 截断而误判依赖。
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(0, 1, 0x1000), make_clear_cke(0, 0, 0x2000)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
}

TEST_F(InstructionSchedulerTest, CkeIdZero_HighMaskBits_SameBit_NopInserted)
{
    // CKE0 的 bit15 仍然要按完整 16bit mask 建模：同 bit 写读必须补 NOP。
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(0, 1, 0x8000), make_clear_cke(0, 0, 0x8000)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

TEST_F(InstructionSchedulerTest, CkeIdZero_SameMaskOverlap_NopInserted)
{
    // CKE0 上 mask 有公共位（0x0005 & 0x0007 = 0x0005）→ 构成写后读，补 nop
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(0, 1, 0x0005), make_clear_cke(0, 0, 0x0007)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_GT(sched_.stats().nop_inserted, 0u);
}

TEST_F(InstructionSchedulerTest, TransSetCkeZero_WaitCkeZeroBit0_NopInserted)
{
    // 样例 10/04 的真实形态：搬运完成置位 CKE0:bit0（id=0!），相邻 event_wait
    // （clear_cke wait CKE0:bit0）读同位 → 必须补 nop。
    // 修复前：搬运的 set_cke_id 不提取 + CKE0 被过滤 → 零 NOP（docs/report.md 缺陷）
    ccu_instr trans{};
    trans.header = ccu_rep::instr_header(code::trans_type, code::transmem_code);
    trans.v2.trans_mem.xd_id = 1;
    trans.v2.trans_mem.xs_id = 2;
    trans.v2.trans_mem.set_cke_id = 0; // 样例 event 映射 CKE0
    trans.v2.trans_mem.set_cke_mask = 0x0001;

    ccu_rep::ccu_instr_info input;
    input.instr_vec = {trans, make_clear_cke(0, 0, 0x0001)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_GT(sched_.stats().nop_inserted, 0u);
    EXPECT_EQ(out.instr_vec.back().header.code, code::clearckbit_code);
}

TEST_F(InstructionSchedulerTest, TransSetCkeZero_WaitDifferentBit_NoNop)
{
    // 搬运置位 CKE0:bit0，wait 等 CKE0:bit4 → 位级独立，无须 nop
    ccu_instr trans{};
    trans.header = ccu_rep::instr_header(code::trans_type, code::transmem_code);
    trans.v2.trans_mem.xd_id = 1;
    trans.v2.trans_mem.xs_id = 2;
    trans.v2.trans_mem.set_cke_id = 0;
    trans.v2.trans_mem.set_cke_mask = 0x0001;

    ccu_rep::ccu_instr_info input;
    input.instr_vec = {trans, make_clear_cke(0, 0, 0x0010)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
}

TEST_F(InstructionSchedulerTest, LoopStartEndRemappedAfterNopInsertion)
{
    // setcke 写 cke 后紧跟 clearcke 读同一 cke, 触发补 (latency-1) 条 nop;
    // loop 引用的 start/end 应平移到插入 nop 后的新全局 ID
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    // 输入布局: [0]setcke(写) [1]clearcke(读) [2]load1 [3]load2 [4]loop(引用两条 load)
    constexpr uint16_t startId = 10;
    constexpr uint16_t load1LocalId = 2;
    constexpr uint16_t load2LocalId = 3;
    constexpr int64_t expectedNops = latency - 1;
    // setcke 与 clearcke 必须操作同一 cke 才构成写后读依赖; load 的 xn 寄存器号任意, 复用布局下标
    constexpr uint16_t ckeId = 5;
    // loop 原始引用: 指向两条 load 的原始全局 ID
    constexpr uint16_t loopOrigStart = static_cast<uint16_t>(startId + load1LocalId);
    constexpr uint16_t loopOrigEnd = static_cast<uint16_t>(startId + load2LocalId);
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = startId;
    input.instr_vec = {
        make_set_cke(ckeId), make_clear_cke(ckeId), make_load_imd(load1LocalId), make_load_imd(load2LocalId),
        make_loop(loopOrigStart, loopOrigEnd)};
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), input.instr_vec.size() + static_cast<size_t>(expectedNops));
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(expectedNops));
    const auto& last = out.instr_vec.back();
    ASSERT_EQ(last.header.type, code::ctrl_type);
    ASSERT_EQ(last.header.code, code::loop_code);
    // nop 全部插在读者 clearcke 之前, 引用平移量 = 插入 nop 数
    EXPECT_EQ(last.v2.loop.start_instr_id, static_cast<uint16_t>(loopOrigStart + expectedNops));
    EXPECT_EQ(last.v2.loop.end_instr_id, static_cast<uint16_t>(loopOrigEnd + expectedNops));
}

TEST_F(InstructionSchedulerTest, LoopGroupStartRemapped)
{
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {make_loop_group(/*start_id=*/0)};
    input.instr_count = 1;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), 1u);
    EXPECT_EQ(out.instr_vec[0].v2.loop_group.start_loop_instr_id, 0u);
}

TEST_F(InstructionSchedulerTest, MissionStartWithinRange_Remapped)
{
    // start=0, 2 条指令, mission 从第 1 条开始: 补 nop 后 mission_start 应平移
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {make_set_cke(5), make_load_imd(1)};
    input.instr_count = 2;
    input.mission_start_instr_id = 1;
    input.mission_instr_count = 1;

    auto out = sched_.schedule(input);
    // setcke 后立即 load 是无关指令, 但 mission_start 引用保持指向第 1 条指令的新位置
    EXPECT_EQ(
        out.mission_start_instr_id,
        sched_.stats().origin_index.size() > 1 ? static_cast<uint16_t>(sched_.stats().origin_index[1]) : 1u);
    EXPECT_GT(out.mission_instr_count, 0u);
}

TEST_F(InstructionSchedulerTest, MissionStartOutOfRange_Kept)
{
    // mission 起点在序列范围之外: 原样保留
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {make_load_imd(1)};
    input.instr_count = 1;
    input.mission_start_instr_id = 100;
    input.mission_instr_count = 5;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.mission_start_instr_id, 100u);
    EXPECT_EQ(out.mission_instr_count, 5u);
}

TEST_F(InstructionSchedulerTest, MissionStartBeforeRange_Kept)
{
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 50;
    input.instr_vec = {make_load_imd(1)};
    input.instr_count = 1;
    input.mission_start_instr_id = 10;
    input.mission_instr_count = 5;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.mission_start_instr_id, 10u);
    EXPECT_EQ(out.mission_instr_count, 5u);
}

TEST_F(InstructionSchedulerTest, OutOfRangeLoopRef_KeptUnchanged)
{
    // loop 引用超出序列范围: 引用原样返回
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {make_loop(/*start_id=*/100, /*end_id=*/200)};
    input.instr_count = 1;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec[0].v2.loop.start_instr_id, 100u);
    EXPECT_EQ(out.instr_vec[0].v2.loop.end_instr_id, 200u);
}

TEST_F(InstructionSchedulerTest, StatsResetBetweenRuns)
{
    ccu_rep::ccu_instr_info input1;
    input1.instr_vec = {make_set_cke(5, 1), make_clear_cke(5)};
    input1.instr_count = 2;
    (void)sched_.schedule(input1);
    EXPECT_GT(sched_.stats().nop_inserted, 0u);

    ccu_rep::ccu_instr_info input2;
    input2.instr_vec = {make_load_imd(1)};
    input2.instr_count = 1;
    auto out2 = sched_.schedule(input2);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
    EXPECT_EQ(out2.instr_vec.size(), 1u);
}

TEST_F(InstructionSchedulerTest, MultipleCkeReaders_EachGetsLatency)
{
    // 同一个 cke 写者后跟多个读者: 后面的读者被前面的 nop 推进, 不再重复补
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_set_cke(2), make_clear_cke(2), make_clear_cke(2)};
    input.instr_count = 3;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), static_cast<size_t>(ccu_rep::ccu_cke_raw_latency) + 2);
}

ccu_instr make_load_imd_value(uint16_t xn_id, uint64_t immediate)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, code::loadimdtox_code);
    instr.v2.load_imd_to_x.xn_id = xn_id;
    instr.v2.load_imd_to_x.immediate = immediate;
    return instr;
}

ccu_instr make_jmp(
    uint16_t condition_type, uint16_t expected_xn, uint16_t rel_tar_xn, uint16_t cond_xn, uint16_t jump_mode = 0)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::ctrl_type, code::jmp_code);
    instr.v2.jmp.expected_xn_id = expected_xn;
    instr.v2.jmp.condition_xn_id = cond_xn;
    instr.v2.jmp.rel_tar_instr_xn_id = rel_tar_xn;
    instr.v2.jmp.condition_type = condition_type & 0xF;
    instr.v2.jmp.jump_mode = jump_mode & 0x1;
    return instr;
}

ccu_instr make_arith(uint16_t op_code, uint16_t xd_id, uint16_t xn_id, uint16_t xm_id)
{
    ccu_instr instr{};
    instr.header = ccu_rep::instr_header(code::load_type, op_code);
    instr.v2.operate.xd_id = xd_id;
    instr.v2.operate.xn_id = xn_id;
    instr.v2.operate.xm_id = xm_id;
    return instr;
}

TEST_F(InstructionSchedulerTest, PlainJumpOffset_UpdatedAfterNopInsertion)
{
    // setcke(5) 写 cke, load 装载跳转 offset, jmp 相对跳转, clearcke(5) 读 cke 触发补 nop,
    // nop 落在 jmp 与目标之间, 目标(最后一条 load)被平移, offset 立即数应被改写
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {
        make_set_cke(5),      make_load_imd_value(9, 2), // offset: jmp@2 -> target@4
        make_jmp(1, 3, 9, 4), make_clear_cke(5),
        make_load_imd(1), // 跳转目标 (orig idx 4)
    };
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    // set 后读者(orig 3)需补 (latency-3) 条 nop, 新 offset = (4 + latency - 3) - 2 = latency - 1
    const uint64_t expected = static_cast<uint64_t>(latency - 1);
    EXPECT_EQ(out.instr_vec[1].v2.load_imd_to_x.immediate, expected);
}

TEST_F(InstructionSchedulerTest, PlainJumpOffset_NoNopInserted_Unchanged)
{
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {
        make_load_imd_value(9, 2),
        make_jmp(1, 3, 9, 4),
        make_load_imd(1),
        make_load_imd(2),
    };
    input.instr_count = 4;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec[0].v2.load_imd_to_x.immediate, 2u);
}

TEST_F(InstructionSchedulerTest, PlainJumpOffset_NoLoaderFound_Kept)
{
    // jmp 引用的 rel_tar 寄存器之前无任何写入者: 保守不动
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {
        make_load_imd(1),
        make_jmp(1, 3, 9, 4),
        make_load_imd(2),
    };
    input.instr_count = 3;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), 3u);
}

TEST_F(InstructionSchedulerTest, PlainJumpOffset_TargetRegOverwrittenByArith_Skipped)
{
    // rel_tar 寄存器在 jmp 之前被算术指令覆盖: 告警并放弃修正
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {
        make_load_imd_value(9, 2),
        make_arith(code::add_code, 9, 9, 1),
        make_jmp(1, 3, 9, 4),
        make_load_imd(1),
    };
    input.instr_count = 4;

    auto out = sched_.schedule(input);
    // 未修正, loader 立即数保持原值
    EXPECT_EQ(out.instr_vec[0].v2.load_imd_to_x.immediate, 2u);
}

TEST_F(InstructionSchedulerTest, PlainJumpOffset_LoaderImmediateOutOfRange_Skipped)
{
    // offset 立即数 >= 0x10000, 疑似误命中 64bit 数据装载: 放弃修正避免截断
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {
        make_load_imd_value(9, 0x20000),
        make_jmp(1, 3, 9, 4),
        make_load_imd(1),
    };
    input.instr_count = 3;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec[0].v2.load_imd_to_x.immediate, 0x20000u);
}

TEST_F(InstructionSchedulerTest, PlainJumpOffset_OldOffsetOutsideSequence_Skipped)
{
    // 旧 offset 指向序列之外: 放弃修正
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {
        make_load_imd_value(9, 100),
        make_jmp(1, 3, 9, 4),
        make_load_imd(1),
    };
    input.instr_count = 3;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec[0].v2.load_imd_to_x.immediate, 100u);
}

TEST_F(InstructionSchedulerTest, AbsoluteJumpMode_UnsupportedKept)
{
    // jump_mode=1 绝对跳转: 生成端不产生, 调度器仅告警不修改
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec = {
        make_load_imd_value(9, 2),
        make_jmp(1, 3, 9, 4, /*jump_mode=*/1),
        make_load_imd(1),
        make_load_imd(2),
    };
    input.instr_count = 4;

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), 4u);
    EXPECT_EQ(out.instr_vec[1].v2.jmp.jump_mode, 1u);
}

// 构造完整 rel_jmp 9 条模板 (func-call/func-ret 运行期地址跳转):
// P+0 load(xn0, jmp_id) / P+1 load(xn1, 5) / P+2 IF-jmp / P+3 load(xn0, -jmp_id) /
// P+4 add / P+5 load(xn1, 3) / P+6 UNCOND-jmp / P+7 sub / P+8 nop
std::vector<ccu_instr> make_rel_jmp_template(uint16_t xn0, uint16_t xn1, uint16_t target_xn, uint16_t jmp_id)
{
    constexpr uint64_t kSpace = 0x10000ULL;
    return {
        make_load_imd_value(xn0, jmp_id),                      // P+0
        make_load_imd_value(xn1, 5),                           // P+1
        make_jmp(2, xn0, xn1, target_xn),                      // P+2 (IF)
        make_load_imd_value(xn0, kSpace - jmp_id),             // P+3
        make_arith(code::add_code, target_xn, target_xn, xn0), // P+4
        make_load_imd_value(xn1, 3),                           // P+5
        make_jmp(6, 0, xn1, 0),                                // P+6 (UNCOND)
        make_arith(code::sub_code, target_xn, target_xn, xn0), // P+7
        make_nop(),                                            // P+8
    };
}

TEST_F(InstructionSchedulerTest, RelJmpTemplate_BaseAndTargetRemapped)
{
    // [0] setcke(5) / [1] clearcke(5) 读者紧邻 -> 补 (latency-1) 条 nop /
    // [2] load(target) / [3..11] rel_jmp 模板, 模板与目标整体后移
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec.push_back(make_set_cke(5));
    input.instr_vec.push_back(make_clear_cke(5));
    input.instr_vec.push_back(make_load_imd_value(22, 6)); // 目标绝对 id -> orig idx 6
    auto tmpl = make_rel_jmp_template(20, 21, 22, 11);
    input.instr_vec.insert(input.instr_vec.end(), tmpl.begin(), tmpl.end());
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    const int64_t shift = latency - 1;
    const auto& ov = out.instr_vec;
    // 目标绝对 id (orig 2, 输出位置 2+shift): 6 -> remap(6) = 6+shift
    EXPECT_EQ(ov[2 + shift].v2.load_imd_to_x.immediate, static_cast<uint64_t>(6 + shift));
    // P+0 (orig 3) 基准 jmp_instr_id: 11 -> 11+shift
    EXPECT_EQ(ov[3 + shift].v2.load_imd_to_x.immediate, static_cast<uint64_t>(11 + shift));
    // P+3 (orig 6): 0x10000 - 新基准
    EXPECT_EQ(ov[6 + shift].v2.load_imd_to_x.immediate, 0x10000ULL - static_cast<uint64_t>(11 + shift));
    // 模板内 9 条连续 (块内无 nop 插入)
    for (int64_t k = 0; k < 9; ++k) {
        EXPECT_EQ(sched_.stats().origin_index[static_cast<size_t>(3 + shift + k)], static_cast<int32_t>(3 + k));
    }
}

TEST_F(InstructionSchedulerTest, RelJmpTemplate_RuntimeTargetByArith_NotRemapped)
{
    // 目标寄存器由 add 提供运行期变量 (外部绝对地址): 不改写
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec.push_back(make_arith(code::add_code, 22, 22, 1));
    auto tmpl = make_rel_jmp_template(20, 21, 22, 9);
    input.instr_vec.insert(input.instr_vec.end(), tmpl.begin(), tmpl.end());
    input.instr_vec.push_back(make_load_imd(1));
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec.size(), input.instr_vec.size());
    // P+0 基准未被平移 (无 nop), 保持原值
    EXPECT_EQ(out.instr_vec[1].v2.load_imd_to_x.immediate, 9u);
}

TEST_F(InstructionSchedulerTest, RelJmpTemplate_BaseOutOfRange_Skipped)
{
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec.push_back(make_load_imd_value(22, 6));
    auto tmpl = make_rel_jmp_template(20, 21, 22, 11);
    // 注入越界基准: P+0 立即数 >= 0x10000
    tmpl[0].v2.load_imd_to_x.immediate = 0x20000;
    input.instr_vec.insert(input.instr_vec.end(), tmpl.begin(), tmpl.end());
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec[1].v2.load_imd_to_x.immediate, 0x20000u);
}

TEST_F(InstructionSchedulerTest, RelJmpTemplate_TargetOutOfRange_Skipped)
{
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec.push_back(make_load_imd_value(22, 0x20000)); // 目标绝对 id 越界
    auto tmpl = make_rel_jmp_template(20, 21, 22, 11);
    input.instr_vec.insert(input.instr_vec.end(), tmpl.begin(), tmpl.end());
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    EXPECT_EQ(out.instr_vec[0].v2.load_imd_to_x.immediate, 0x20000u);
}

TEST_F(InstructionSchedulerTest, RelJmpTemplate_NotTornByCkeNopInsertion)
{
    // setcke + clearcke 紧邻强制补 nop, 模板整体后移但块内 9 条保持连续不被撕裂
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec.push_back(make_set_cke(5));
    input.instr_vec.push_back(make_clear_cke(5));
    input.instr_vec.push_back(make_load_imd_value(22, 6));
    auto tmpl = make_rel_jmp_template(20, 21, 22, 11);
    input.instr_vec.insert(input.instr_vec.end(), tmpl.begin(), tmpl.end());
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));

    const auto& origin = sched_.stats().origin_index;
    int64_t blockStart = -1;
    for (size_t i = 0; i < origin.size(); ++i) {
        if (origin[i] == 2) { // 模板 P+0 (orig idx 2)
            blockStart = static_cast<int64_t>(i);
            break;
        }
    }
    ASSERT_GE(blockStart, 0);
    for (int64_t k = 0; k < 9; ++k) {
        EXPECT_EQ(origin[static_cast<size_t>(blockStart + k)], static_cast<int32_t>(2 + k));
    }
}

TEST_F(InstructionSchedulerTest, LoadXWriterToReader_InsertsXnNops)
{
    constexpr int64_t latency = ccu_rep::ccu_xn_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_loadx(7), make_trans_mem_reader(7)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(out.instr_vec.front().header.code, code::loadstorex_code);
    EXPECT_EQ(out.instr_vec.back().header.code, code::transmem_code);
    for (size_t i = 1; i + 1 < out.instr_vec.size(); ++i) {
        EXPECT_TRUE(is_nop(out.instr_vec[i])) << "i=" << i;
    }
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

TEST_F(InstructionSchedulerTest, XnWriterToLoadXReader_InsertsXnNops)
{
    constexpr int64_t latency = ccu_rep::ccu_xn_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_load_imd(7), make_loadx_reader(7)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(out.instr_vec.front().header.code, code::loadimdtox_code);
    EXPECT_EQ(out.instr_vec.back().header.code, code::loadstorex_code);
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

TEST_F(InstructionSchedulerTest, PinnedGroupMembersShareDependency)
{
    constexpr int64_t latency = ccu_rep::ccu_xn_raw_latency;
    std::vector<pinned_group> groups{{10, 4}};
    instruction_scheduler_options opts;
    opts.pinned_groups = &groups;
    instruction_scheduler sched(opts);
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_storex(10), make_trans_mem_reader(12)};
    input.instr_count = 2;

    auto out = sched.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(sched.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

TEST_F(InstructionSchedulerTest, ClearXSameRange_InsertsXnNops)
{
    constexpr int64_t latency = ccu_rep::ccu_xn_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_clearx(300, 310), make_clearx(300, 310)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

TEST_F(InstructionSchedulerTest, ClearXDifferentRange_NoNop)
{
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_clearx(300, 310), make_clearx(320, 330)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
}

// ==================== ClearX -> 普通读者（区间展开登记）====================
// 缺口修复：ClearX 写者原先只登记规范化区间 key，普通读者（trans_mem 等）按单 Xn key
// 查表永远命中不了（key 域互不碰撞的另一面）。FS 1.5.5.1 要求 ClearX 与后续任意 Xn
// 消费者间隔 >= latency。修复后区间逐 Xn 展开进 last_cleared_xn_cycle，普通读者查单
// Xn key 命中。
TEST_F(InstructionSchedulerTest, ClearXWriterToTransMemReaderInsideRange_InsertsXnNops)
{
    constexpr int64_t latency = ccu_rep::ccu_xn_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_clearx(300, 310), make_trans_mem_reader(305)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(out.instr_vec.front().header.code, code::clearx_code);
    EXPECT_EQ(out.instr_vec.back().header.code, code::transmem_code);
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

// ClearX 端点 Xn 被普通读者读：端点在区间闭包内，同样补 NOP。
TEST_F(InstructionSchedulerTest, ClearXWriterToTransMemReaderAtEndpoint_InsertsXnNops)
{
    constexpr int64_t latency = ccu_rep::ccu_xn_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_clearx(300, 310), make_trans_mem_reader(300)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 1));
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

// 区间外 Xn 不受 ClearX 影响，不补 NOP。
TEST_F(InstructionSchedulerTest, ClearXWriterToTransMemReaderOutsideRange_NoNop)
{
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_clearx(300, 310), make_trans_mem_reader(299)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u);
}

// 多个读者各自独立补 NOP：读者条数决定插入量，预留公式按读者计数。
TEST_F(InstructionSchedulerTest, ClearXWriterMultipleReaders_EachGetsLatency)
{
    constexpr int64_t latency = ccu_rep::ccu_xn_raw_latency;
    ccu_rep::ccu_instr_info input;
    // 两个读者分别读区间内 305/306：第一读者被垫 (latency-1)，第二读者在其后
    // 距 ClearX 已 >= latency，不再补。
    input.instr_vec = {make_clearx(300, 310), make_trans_mem_reader(305), make_trans_mem_reader(306)};
    input.instr_count = 3;

    auto out = sched_.schedule(input);
    // 第一读者前补 (latency-1) 条；第二读者距 ClearX = latency + 1 > latency，无需再补。
    ASSERT_EQ(out.instr_vec.size(), static_cast<size_t>(latency + 2));
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

// 以下三条钉住当前语义的边界（非 lsx 装载者 -> 非普通消费者方向不插 NOP）。
// 若后续确认 LoadSqeArgs/LoadImd 写 Xn 后 trans_mem/sync_wt_x 同样无硬件互锁，
// 需要扩展调度器；届时这三条断言应反转为期待插入 (latency-1) 条 NOP。
// 注意：与 ClearX 不同，LoadImd/LoadSqeArgs 的"硬件保序"已经硬件团队确认（2026-12-23），
// 三条断言语义已核实正确，维持不反转。
TEST_F(InstructionSchedulerTest, LoadImdWriterToTransMemReader_NoNop_CurrentSemantics)
{
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_load_imd(7), make_trans_mem_reader(7)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(out.instr_vec[0].header.code, code::loadimdtox_code);
    EXPECT_EQ(out.instr_vec[1].header.code, code::transmem_code);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u) << "当前语义: 非 lsx 装载者交硬件 interlock";
}

TEST_F(InstructionSchedulerTest, LoadSqeArgsWriterToTransMemReader_NoNop_CurrentSemantics)
{
    ccu_instr writer{};
    writer.header = ccu_rep::instr_header(code::load_type, code::loadsqeargstox_code);
    writer.v2.load_sqe_args_to_x.xn_id = 7;
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {writer, make_trans_mem_reader(7)};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u) << "当前语义: LoadSqeArgs 同样不在 Xn 写者表";
}

TEST_F(InstructionSchedulerTest, LoadImdWriterToSyncWtXReader_NoNop_CurrentSemantics)
{
    ccu_instr reader{};
    reader.header = ccu_rep::instr_header(code::trans_type, code::syncwtx_code);
    reader.v2.sync_wt_x.xc_id = 7; // channel 常量 Xn 被 sync_wt_x 消费
    ccu_rep::ccu_instr_info input;
    input.instr_vec = {make_load_imd(7), reader};
    input.instr_count = 2;

    auto out = sched_.schedule(input);
    ASSERT_EQ(out.instr_vec.size(), 2u);
    EXPECT_EQ(sched_.stats().nop_inserted, 0u) << "当前语义: sync_wt_x 读交硬件 interlock";
}

// func-call 调用点完整序列: [load(func_call, 入口id)] + [load(func_ret, 返回PC)] +
// [rel_jmp 9条(target=func_call)] + [jump(func_call, 无条件)] + [nop].
std::vector<ccu_instr> make_func_call_sequence(
    uint16_t xn0, uint16_t xn1, uint16_t func_call_xn, uint16_t func_ret_xn, uint16_t jmp_id, uint64_t ret_pc)
{
    std::vector<ccu_instr> seq;
    // P-2: load(func_call, 函数入口绝对 id)
    seq.push_back(make_load_imd_value(func_call_xn, 20));
    // P-1: load(func_ret, 返回落点绝对 PC)   ←←← 修正目标
    seq.push_back(make_load_imd_value(func_ret_xn, ret_pc));
    // P+0..P+8: rel_jmp 模板 (target_xn = func_call_xn, 基准 jmp_id)
    auto tmpl = make_rel_jmp_template(xn0, xn1, func_call_xn, jmp_id);
    seq.insert(seq.end(), tmpl.begin(), tmpl.end());
    // P+9: 无条件 jump(func_call)
    ccu_instr tail_jmp = make_jmp(6, 0, func_call_xn, 0);
    seq.push_back(tail_jmp);
    // P+10: nop
    seq.push_back(make_nop());
    return seq;
}

TEST_F(InstructionSchedulerTest, FuncCallSite_RetPcRemappedAfterNopInsertion)
{
    // setcke + clearcke 紧邻强制补 nop → func_call 调用点整体后移,
    // 返回地址 load 的绝对 PC 立即数须同步平移.
    // ret_pc 指向调用块之后的首条指令 (orig idx 15 = nop 之后加一条占位).
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    constexpr uint16_t kRetPc = 15; // 返回落点: 调用块(orig 2..14)后的下一条指令
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec.push_back(make_set_cke(5));   // orig 0
    input.instr_vec.push_back(make_clear_cke(5)); // orig 1
    // orig 2..14: func_call 调用序列 (P-2/P-1/9条/尾jump/nop)
    auto call_seq = make_func_call_sequence(20, 21, 22, 23, 5, kRetPc);
    input.instr_vec.insert(input.instr_vec.end(), call_seq.begin(), call_seq.end());
    // orig 15: 返回落点 (调用方继续执行处)
    input.instr_vec.push_back(make_load_imd(1)); // 占位
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    const int64_t shift = latency - 1;
    const auto& ov = out.instr_vec;

    // func_ret load (orig idx 3, 输出位置 3+shift): ret_pc 15 -> 15+shift
    EXPECT_EQ(ov[static_cast<size_t>(3 + shift)].v2.load_imd_to_x.immediate, static_cast<uint64_t>(kRetPc + shift));
    // 块内 9 条连续 (模板 P+0 orig 4 起)
    const auto& origin = sched_.stats().origin_index;
    for (int64_t k = 0; k < 9; ++k) {
        EXPECT_EQ(origin[static_cast<size_t>(4 + shift + k)], static_cast<int32_t>(4 + k));
    }
    // nop 插入数
    EXPECT_EQ(sched_.stats().nop_inserted, static_cast<uint32_t>(latency - 1));
}

TEST_F(InstructionSchedulerTest, FuncCallSite_RetPcOutOfRange_Skipped)
{
    // 返回地址立即数越界 (>= 0x10000): mark_func_call_sites 过滤, 不注册修正点.
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    auto call_seq = make_func_call_sequence(20, 21, 22, 23, 5, 0x20000);
    input.instr_vec.insert(input.instr_vec.end(), call_seq.begin(), call_seq.end());
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    // 无 nop 插入, 原值保留
    EXPECT_EQ(out.instr_vec[1].v2.load_imd_to_x.immediate, 0x20000u);
    EXPECT_EQ(out.instr_vec.size(), input.instr_vec.size());
}

TEST_F(InstructionSchedulerTest, FuncRetSite_NoTrailingJumpNop_NotTreatedAsCallSite)
{
    // 函数体末尾的 func-ret (只有 rel_jmp + 单条 jump, 无尾随 nop) 不构成调用点,
    // 其前方的 func_ret load 不应被调用点扫描误命中 (此时 func_ret load 是调用侧的, 应由
    // 调用点用例覆盖; 本用例验证结构排除正确性 — 无尾随 nop 时不注册).
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;
    input.instr_vec.push_back(make_load_imd_value(23, 100)); // 调用侧已写 func_ret=100
    auto tmpl = make_rel_jmp_template(20, 21, 23, 8);        // func-ret: target = func_ret
    input.instr_vec.insert(input.instr_vec.end(), tmpl.begin(), tmpl.end());
    // 尾随只有一条 jump, 没有 nop
    input.instr_vec.push_back(make_jmp(0, 1, 1, 0));
    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    // 无 nop 插入; func_ret load 原值保留 (未被误修)
    EXPECT_EQ(out.instr_vec[0].v2.load_imd_to_x.immediate, 100u);
    EXPECT_EQ(out.instr_vec.size(), input.instr_vec.size());
}

TEST_F(InstructionSchedulerTest, FuncRetFollowedByNextFuncBlock_BodyConstNotCorrupted)
{
    // 回归: 两个连续 func_block, F1 尾声 (rel_jmp + jump + F2 入口 nop) 会被 P+9/P+10
    // 初步匹配为调用点模式; 但 F1 的 P-2 是函数体末尾的业务指令 (非 func_call 寄存器 load/add),
    // 必须被 P-2 校验排除, 其立即数不被误改写为绝对 PC.
    constexpr int64_t latency = ccu_rep::ccu_cke_raw_latency;
    ccu_rep::ccu_instr_info input;
    input.start_instr_id = 0;

    // F1 函数体: CKE 依赖触发 NOP 插入 + 体末一条业务常量 load (寄存器 30, 值 4096)
    input.instr_vec.push_back(make_set_cke(5));               // orig 0: CKE 写
    input.instr_vec.push_back(make_load_imd_value(30, 4096)); // orig 1: 业务常量 (P-2)
    input.instr_vec.push_back(make_load_imd_value(31, 2048)); // orig 2: 业务常量 (P-1, 小立即数)
    // orig 3..11: F1 func-ret rel_jmp 模板 (target_xn = 23 = func_ret)
    auto ret_tmpl = make_rel_jmp_template(20, 21, 23, 8);
    input.instr_vec.insert(input.instr_vec.end(), ret_tmpl.begin(), ret_tmpl.end());
    // orig 12: F1 func-ret 尾随 jump(func_ret)
    ccu_instr ret_jmp = make_jmp(0, 1, 23, 0);
    input.instr_vec.push_back(ret_jmp);
    // orig 13: F2 入口 nop (满足 P+10 nop 条件!)
    input.instr_vec.push_back(make_nop());
    // orig 14: F1 func-ret 的 CKE 读者 (触发 NOP 插入)
    input.instr_vec.push_back(make_clear_cke(5));

    input.instr_count = static_cast<uint16_t>(input.instr_vec.size());

    auto out = sched_.schedule(input);
    const auto& ov = out.instr_vec;

    // F1 体末业务常量 (orig 2, 即 func-ret rel_jmp 的 P-1) 的 2048 不被改写.
    // 如果 mark_func_call_sites 误把 F1 尾声当调用点, 这条 load 的立即数会被 remap_global 改写.
    // 注意: P-2 (orig 1) 是 load(30, 4096), 不是写 target_xn=23 的 load/add → P-2 校验排除.
    int64_t shift = 0; // orig 2 前无 CKE 读者 → 无 NOP 插入
    EXPECT_EQ(ov[static_cast<size_t>(2 + shift)].v2.load_imd_to_x.immediate, 2048u);
    // orig 1 的 4096 也不变
    EXPECT_EQ(ov[static_cast<size_t>(1 + shift)].v2.load_imd_to_x.immediate, 4096u);
}

} // namespace
} // namespace ccu_opt
} // namespace asc
