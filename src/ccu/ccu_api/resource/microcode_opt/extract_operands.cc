/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "extract_operands.h"

#include "ccu_api/resource/microcode_opt/config/barrier_config.h"

namespace asc {
namespace ccu_opt {

namespace {

// reduce.count 字段以 "实际 ms 数 - 2" 编码, 且仅占低 3 位:
// 实际 ms 数 = (count_field & 0x7) + 2.
constexpr uint16_t ccu_reduce_count_mask = 0x7;
constexpr uint16_t ccu_reduce_count_bias = 2;
// operate.par_mode == 1: 第二操作数为寄存器 (Xd = Xn @ Xm); == 0 时为 imm16.
constexpr uint16_t parmode_register_pair = 1;
// set/clear_cke.clear_type == 1: 命中后自动清零 wait_cke_id, 该 cke 位既读又写.
constexpr uint16_t cleartype_auto = 1;

// CKE operand 提取的"无依赖"判别：mask==0 即不触碰任何位（占位形态 id/mask 同 0，
// 真实访问 mask 恒非 0），故只按 mask 过滤，id 不参与判别。
// 仅 id==0 不是无依赖——CKE id 0 是合法寄存器（translator 首个 event 资源恒映射 CKE0，
// 全部公开 event_wait/notify_wait 都落在它上面），此前按 id==0 过滤会把 CKE0 的
// wait/clear 依赖整条丢弃，调度器对 CKE0 复用零 NOP（docs/report.md 实证缺陷）。
inline void add_read(std::vector<reg_operand>& out, reg_type type, uint16_t reg_id)
{
    out.push_back(reg_operand{type, reg_id, /*is_def=*/false});
}

inline void add_write(std::vector<reg_operand>& out, reg_type type, uint16_t reg_id)
{
    out.push_back(reg_operand{type, reg_id, /*is_def=*/true});
}

// 编码约定绊线已移除：mask==0 ⟺ 不触碰任何位是位掩码自身的语义（占位形态 id/mask
// 同 0 只是其特例），无需外部约定支撑，按空操作跳过即自洽，不必告警。

// CKE 读：wait 语义关心 mask 命中的位。mask==0 即不触碰任何位（空操作），跳过。
inline void add_cke_read(std::vector<reg_operand>& out, uint16_t reg_id, uint16_t mask)
{
    if (mask == 0) {
        return;
    }
    out.push_back(reg_operand{reg_type::cke, reg_id, /*is_def=*/false, mask});
}

// CKE 写：set 语义对 mask 内的位全部置 1（或 clear 全部清 0）。mask==0 即空操作，跳过。
inline void add_cke_write(std::vector<reg_operand>& out, uint16_t reg_id, uint16_t mask)
{
    if (mask == 0) {
        return;
    }
    out.push_back(reg_operand{reg_type::cke, reg_id, /*is_def=*/true, mask});
}

// load 类中的访存 / 清零指令 (非算子). 返回 true 表示已处理该 code.
bool extract_load_mem_ops(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    using namespace instr_code_v2;
    switch (instr.header.code) {
        case loadsqeargstox_code:
            add_write(out, reg_type::xn, instr.v2.load_sqe_args_to_x.xn_id);
            add_cke_write(out, instr.v2.load_sqe_args_to_x.set_cke_id, instr.v2.load_sqe_args_to_x.set_cke_mask);
            return true;
        case loadimdtox_code:
            add_write(out, reg_type::xn, instr.v2.load_imd_to_x.xn_id);
            add_cke_write(out, instr.v2.load_imd_to_x.set_cke_id, instr.v2.load_imd_to_x.set_cke_mask);
            return true;
        case loadstorex_code:
            // LoadX: xd=i(def), xso=array base(read), xs=offset(read), xdo=imm(not extracted).
            add_write(out, reg_type::xn, instr.v2.load_store_x.xd_id);
            add_read(out, reg_type::xn, instr.v2.load_store_x.xso_id);
            add_read(out, reg_type::xn, instr.v2.load_store_x.xs_id);
            add_cke_write(out, instr.v2.load_store_x.set_cke_id, instr.v2.load_store_x.set_cke_mask);
            return true;
        case storex_code:
            // StoreX: xdo=array base(def), xs=i(read), xd=offset(read), xso=imm(not extracted).
            add_write(out, reg_type::xn, instr.v2.load_store_x.xdo_id);
            add_read(out, reg_type::xn, instr.v2.load_store_x.xs_id);
            add_read(out, reg_type::xn, instr.v2.load_store_x.xd_id);
            add_cke_write(out, instr.v2.load_store_x.set_cke_id, instr.v2.load_store_x.set_cke_mask);
            return true;
        case clearx_code:
            // ClearX clears range [xn, xm]; both endpoints are read and write.
            add_read(out, reg_type::xn, instr.v2.clear_x.xn_id);
            add_read(out, reg_type::xn, instr.v2.clear_x.xm_id);
            add_write(out, reg_type::xn, instr.v2.clear_x.xn_id);
            add_write(out, reg_type::xn, instr.v2.clear_x.xm_id);
            add_cke_write(out, instr.v2.clear_x.set_cke_id, instr.v2.clear_x.set_cke_mask);
            return true;
        case nop_code:
            // 无寄存器操作数.（nop 无 set_cke 字段）
            return true;
        case load_code:
            add_read(out, reg_type::xn, instr.v2.load.xs_id);
            add_read(out, reg_type::xn, instr.v2.load.xst_id);
            add_read(out, reg_type::xn, instr.v2.load.xl_id);
            add_write(out, reg_type::xn, instr.v2.load.xd_id);
            add_cke_write(out, instr.v2.load.set_cke_id, instr.v2.load.set_cke_mask);
            return true;
        case store_code:
            add_read(out, reg_type::xn, instr.v2.store.xd_id);
            add_read(out, reg_type::xn, instr.v2.store.xdt_id);
            add_read(out, reg_type::xn, instr.v2.store.xs_id);
            add_read(out, reg_type::xn, instr.v2.store.xl_id);
            add_read(out, reg_type::xn, instr.v2.store.xh_id);
            add_cke_write(out, instr.v2.store.set_cke_id, instr.v2.store.set_cke_mask);
            return true;
        default:
            return false;
    }
}

// load 类中的算子指令 (add / sub / mul / and_op / or_op / xor_op / Shl / Shr / Popcnt / not_op).
// Xd = Xn @ Xm (par_mode == 1) 或 Xd = Xn @ imm16 (par_mode == 0); not_op / Popcnt 仅使用 Xn.
void extract_load_operator(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    using namespace instr_code_v2;
    switch (instr.header.code) {
        case add_code:
        case sub_code:
        case mul_code:
        case and_code:
        case or_code:
        case xor_code:
        case shl_code:
        case shr_code:
        case popcnt_code:
            add_write(out, reg_type::xn, instr.v2.operate.xd_id);
            add_read(out, reg_type::xn, instr.v2.operate.xn_id);
            if (instr.v2.operate.par_mode == parmode_register_pair) {
                add_read(out, reg_type::xn, instr.v2.operate.xm_id);
            }
            add_cke_write(out, instr.v2.operate.set_cke_id, instr.v2.operate.set_cke_mask);
            break;
        case not_code:
            add_write(out, reg_type::xn, instr.v2.operate.xd_id);
            add_read(out, reg_type::xn, instr.v2.operate.xn_id);
            add_cke_write(out, instr.v2.operate.set_cke_id, instr.v2.operate.set_cke_mask);
            break;
        default:
            break;
    }
}

void extract_load_type(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    if (!extract_load_mem_ops(out, instr)) {
        extract_load_operator(out, instr);
    }
}

void extract_ctrl_type(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    using namespace instr_code_v2;
    switch (instr.header.code) {
        case loop_code:
            // xm_id = iter_num, xn_id = Offset, xp_id = context_id; 三者都是 Xn 寄存器.
            add_read(out, reg_type::xn, instr.v2.loop.xm_id);
            add_read(out, reg_type::xn, instr.v2.loop.xn_id);
            add_read(out, reg_type::xn, instr.v2.loop.xp_id);
            break;
        case loopgroup_code:
            add_read(out, reg_type::xn, instr.v2.loop_group.xn_id);
            add_read(out, reg_type::xn, instr.v2.loop_group.xm_id);
            add_read(out, reg_type::xn, instr.v2.loop_group.xp_id);
            break;
        case setckbit_code:
            // set_cke: 完成置位写 set_cke_id:set_cke_mask；wait 部分读 wait_cke_id:wait_cke_mask，
            // clear_type=1 时命中后自动清零 wait 位（wait 位既读又写）。
            // 两个 id 是独立字段（record_event 的 set 形态 wait 恒 0/0，wait 形态 set 恒 0/0）。
            add_cke_read(out, instr.v2.set_cke.wait_cke_id, instr.v2.set_cke.wait_cke_mask);
            add_cke_write(out, instr.v2.set_cke.set_cke_id, instr.v2.set_cke.set_cke_mask);
            if (instr.v2.set_cke.clear_type == cleartype_auto && instr.v2.set_cke.wait_cke_mask != 0) {
                add_cke_write(out, instr.v2.set_cke.wait_cke_id, instr.v2.set_cke.wait_cke_mask);
            }
            break;
        case clearckbit_code:
            // 与 setcke 对称：wait 部分读（clear_type=1 自动清零的 wait 位既读又写）；
            // clear_cke_id 主动清位，作为写者提取（清零也是写——后续 wait 不应依赖清零前的旧值）。
            add_cke_read(out, instr.v2.clear_cke.wait_cke_id, instr.v2.clear_cke.wait_cke_mask);
            if (instr.v2.clear_cke.clear_type == cleartype_auto && instr.v2.clear_cke.wait_cke_mask != 0) {
                add_cke_write(out, instr.v2.clear_cke.wait_cke_id, instr.v2.clear_cke.wait_cke_mask);
            }
            add_cke_write(out, instr.v2.clear_cke.clear_cke_id, instr.v2.clear_cke.clear_mask);
            break;
        case jmp_code:
            add_read(out, reg_type::xn, instr.v2.jmp.rel_tar_instr_xn_id);
            add_read(out, reg_type::xn, instr.v2.jmp.condition_xn_id);
            add_read(out, reg_type::xn, instr.v2.jmp.expected_xn_id);
            break;
        case wait_code:
            add_read(out, reg_type::xn, instr.v2.wait.condition_xn_id);
            add_read(out, reg_type::xn, instr.v2.wait.expected_xn_id);
            break;
        case fence_code:
            break;
        default:
            break;
    }
}

// Trans 类中的纯搬运指令 (Mem<->ms / Mem<->Mem / trans_mem). 返回 true 表示已处理该 code.
bool extract_trans_move_ops(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    using namespace instr_code_v2;
    switch (instr.header.code) {
        case translocmemtolocms_code:
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_ms.xs_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_ms.xst_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_ms.xl_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_ms.xo_id);
            add_write(out, reg_type::ms, instr.v2.trans_loc_mem_to_loc_ms.ms_id);
            add_cke_write(
                out, instr.v2.trans_loc_mem_to_loc_ms.set_cke_id, instr.v2.trans_loc_mem_to_loc_ms.set_cke_mask);
            return true;
        case translocmstolocmem_code:
            add_read(out, reg_type::ms, instr.v2.trans_loc_ms_to_loc_mem.ms_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_ms_to_loc_mem.xd_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_ms_to_loc_mem.xdt_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_ms_to_loc_mem.xl_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_ms_to_loc_mem.xo_id);
            add_cke_write(
                out, instr.v2.trans_loc_ms_to_loc_mem.set_cke_id, instr.v2.trans_loc_ms_to_loc_mem.set_cke_mask);
            return true;
        case translocmstolocms_code:
            add_read(out, reg_type::ms, instr.v2.trans_loc_ms_to_loc_ms.mss_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_ms_to_loc_ms.xl_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_ms_to_loc_ms.xo_id);
            add_write(out, reg_type::ms, instr.v2.trans_loc_ms_to_loc_ms.msd_id);
            add_cke_write(
                out, instr.v2.trans_loc_ms_to_loc_ms.set_cke_id, instr.v2.trans_loc_ms_to_loc_ms.set_cke_mask);
            return true;
        case translocmemtolocmem_code:
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_mem.xd_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_mem.xdt_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_mem.xs_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_mem.xst_id);
            add_read(out, reg_type::xn, instr.v2.trans_loc_mem_to_loc_mem.xl_id);
            // used_ms_id / ms_num 描述临时 ms 区段, 保守视作 read.
            add_read(out, reg_type::ms, instr.v2.trans_loc_mem_to_loc_mem.used_ms_id);
            add_cke_write(
                out, instr.v2.trans_loc_mem_to_loc_mem.set_cke_id, instr.v2.trans_loc_mem_to_loc_mem.set_cke_mask);
            return true;
        case transmem_code:
            add_read(out, reg_type::xn, instr.v2.trans_mem.xd_id);
            add_read(out, reg_type::xn, instr.v2.trans_mem.xdt_id);
            add_read(out, reg_type::xn, instr.v2.trans_mem.xs_id);
            add_read(out, reg_type::xn, instr.v2.trans_mem.xst_id);
            add_read(out, reg_type::xn, instr.v2.trans_mem.xl_id);
            add_read(out, reg_type::xn, instr.v2.trans_mem.xc_id);
            add_read(out, reg_type::xn, instr.v2.trans_mem.xn_id);
            add_read(out, reg_type::xn, instr.v2.trans_mem.xnt_id);
            add_cke_write(out, instr.v2.trans_mem.set_cke_id, instr.v2.trans_mem.set_cke_mask);
            return true;
        default:
            return false;
    }
}

// Trans 类中的同步指令 (sync_wt_x / sync_at_x).
void extract_trans_sync_ops(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    using namespace instr_code_v2;
    switch (instr.header.code) {
        case syncwtx_code:
            add_read(out, reg_type::xn, instr.v2.sync_wt_x.xd_id);
            add_read(out, reg_type::xn, instr.v2.sync_wt_x.xdt_id);
            add_read(out, reg_type::xn, instr.v2.sync_wt_x.xs_id);
            add_read(out, reg_type::xn, instr.v2.sync_wt_x.xc_id);
            if (instr.v2.sync_wt_x.notify_valid != 0) {
                add_read(out, reg_type::xn, instr.v2.sync_wt_x.xn_id);
                add_read(out, reg_type::xn, instr.v2.sync_wt_x.xnt_id);
            }
            add_cke_write(out, instr.v2.sync_wt_x.set_cke_id, instr.v2.sync_wt_x.set_cke_mask);
            break;
        case syncatx_code:
            add_read(out, reg_type::xn, instr.v2.sync_at_x.xd_id);
            add_read(out, reg_type::xn, instr.v2.sync_at_x.xdt_id);
            add_read(out, reg_type::xn, instr.v2.sync_at_x.xs_id);
            add_read(out, reg_type::xn, instr.v2.sync_at_x.xc_id);
            add_cke_write(out, instr.v2.sync_at_x.set_cke_id, instr.v2.sync_at_x.set_cke_mask);
            break;
        default:
            break;
    }
}

void extract_trans_type(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    if (!extract_trans_move_ops(out, instr)) {
        extract_trans_sync_ops(out, instr);
    }
}

void extract_reduce_type(std::vector<reg_operand>& out, const ccu_rep::ccu_instr& instr)
{
    // reduce_add / reduce_max / reduce_min: MSA~MSH reduce to MSA, ms_id[0] 既读又写.
    uint16_t count_in_instr = instr.v2.reduce.count;
    // count_in_instr 是 "count_ - 2" 后存进去的, 实际 ms 数 = count_field + 2.
    uint16_t real_count = (count_in_instr & ccu_reduce_count_mask) + ccu_reduce_count_bias;
    if (real_count > ccu_rep::ccu_reduce_max_ms) {
        real_count = ccu_rep::ccu_reduce_max_ms;
    }

    add_read(out, reg_type::ms, instr.v2.reduce.ms_id[0]);
    add_write(out, reg_type::ms, instr.v2.reduce.ms_id[0]);
    for (uint16_t i = 1; i < real_count; ++i) {
        add_read(out, reg_type::ms, instr.v2.reduce.ms_id[i]);
    }
    add_read(out, reg_type::xn, instr.v2.reduce.xn_id_length);
    add_cke_write(out, instr.v2.reduce.set_cke_id, instr.v2.reduce.set_cke_mask);
}

} // namespace

std::vector<reg_operand> extract_operands_v2(const ccu_rep::ccu_instr& instr)
{
    using namespace instr_code_v2;
    std::vector<reg_operand> out;
    out.reserve(8);
    switch (instr.header.type) {
        case load_type:
            extract_load_type(out, instr);
            break;
        case ctrl_type:
            extract_ctrl_type(out, instr);
            break;
        case trans_type:
            extract_trans_type(out, instr);
            break;
        case reduce_type:
            extract_reduce_type(out, instr);
            break;
        default:
            break;
    }
    return out;
}

} // namespace ccu_opt
} // namespace asc
