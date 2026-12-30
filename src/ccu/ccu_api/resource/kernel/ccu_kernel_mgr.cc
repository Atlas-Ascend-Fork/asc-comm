/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_api/resource/kernel/ccu_kernel_mgr.h"
#include "ccu_api/resource/kernel/ccu_kernel_res_allocator.h"

#include <cstddef>
#include <limits>

#include "acl/acl_rt.h"
#include "ccu_api/common/ccu_device_context.h"
#include "ccu_api/resource/microcode/ccu_assist_v1.h"
#include "ccu_api/common/ccu_dev_mem.h"
#include "ccu_api/resource/representation/reps/translator/ccu_ins_generater_v1.h"
#include "ccu_api/resource/representation/reps/translator/ccu_ins_generater_v2.h"

#include "ccu_api/resource/representation/reps/common/ccu_rep_base_v1.h"
#include "ccu_api/resource/representation/reps/common/ccu_rep_block_v1.h"
#include "ccu_api/resource/representation/reps/common/ccu_rep_type_v1.h"

#include "hcomm/ccu/hcomm_res_ccu_entity_defs.h"

#include "ccu_api/common/ccu_log.h"
#include "ccu_api/resource/common/ccu_kernel_func.h"

namespace asc {

namespace {

ccu_result clear_kernel_instruction_resource(ccu_kernel& kernel)
{
    asc_ccu_res_range range{};
    if (!kernel.get_instruction_resource(range)) {
        return ccu_result::CCU_SUCCESS;
    }
    kernel.clear_instruction_resource();
    return ccu_result::CCU_SUCCESS;
}

} // namespace

static size_t compute_kernel_instr_region_size(ccu_kernel& kernel); // 定义位于本文件下方

// 依据实例 die 元数据构造 trans_dep（含环回 channel、资源空间 token、内存 token 与 XN 基址），
// 供翻译器常量统计使用。与 instantiation_translator 中的构造逻辑保持一致，便于查询路径在未
// configure（尚未实例化 translator）时独立复用。
static HcclResult build_trans_dep(
    const int32_t dev_logic_id, const uint16_t die_id, asc_ccu_res_snapshot& res_pack, ccu_rep::trans_dep& trans_dep)
{
    const HcommCcuDieMetadata* metadata = res_pack.get_die_metadata(die_id);
    CHK_PTR_NULL(metadata);
    // 临时申请device hbm内存用于查询token信息，由本地 RAII 对象管理生命周期
    ccu_dev_mem tmp_dev_mem{1};
    if (!tmp_dev_mem.valid()) {
        HCCL_ERROR("[build_trans_dep] alloc temp device memory for token query failed.");
        return HcclResult::HCCL_E_MEMORY;
    }
    auto hbm_token_info = asc::ccu_rep::get_token_info(tmp_dev_mem.get_addr(), tmp_dev_mem.get_size());
    trans_dep.logical_id = dev_logic_id; // 仅用于日志
    trans_dep.die_id = die_id;
    // 环回 channel 每 die 唯一（die 内/间访问共用），两个槽位填同一条
    trans_dep.reserve_channal_id[0] = static_cast<uint16_t>(metadata->loopChannelId);
    trans_dep.reserve_channal_id[1] = static_cast<uint16_t>(metadata->loopChannelId);
    // 禁用 die 的 metadata 为占位值，地址为 0；只收集已启用 die 的 XN 基址。
    CHK_RET(static_cast<HcclResult>(res_pack.get_xn_base_addrs(trans_dep.xn_base_addr)));
    trans_dep.ccu_res_space_token_info = ccu_rep::get_token(
        metadata->ccuResBuffer.bufferInfo.rma.protectionInfo.memInfo.ub.tokenId,
        metadata->ccuResBuffer.bufferInfo.rma.protectionInfo.memInfo.ub.tokenValue, 1);
    trans_dep.mem_token_info = hbm_token_info;

    return HcclResult::HCCL_SUCCESS;
}

ccu_kernel_mgr::~ccu_kernel_mgr()
{
    if (!initialized_flag_) {
        return;
    }

    (void)deinit();
}

ccu_kernel_mgr& ccu_kernel_mgr::get_instance(const int32_t device_logic_id)
{
    static ccu_kernel_mgr kernel_manager[ccu_max_device_num + 1];

    int32_t dev_logic_id = device_logic_id;
    if (dev_logic_id < 0 || static_cast<uint32_t>(dev_logic_id) >= ccu_max_device_num) {
        HCCL_WARNING(
            "[ccu_kernel_mgr][%s] use the backup device, dev_logic_id[%d] "
            "validRange[0, %u).",
            __func__, dev_logic_id, ccu_max_device_num);
        dev_logic_id = ccu_max_device_num; // 使用备份设备
    }

    kernel_manager[dev_logic_id].dev_logic_id_ = dev_logic_id;
    return kernel_manager[dev_logic_id];
}

HcclResult ccu_kernel_mgr::init()
{
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);
    initialized_flag_ = true;
    kernel_map_.clear();
    return HcclResult::HCCL_SUCCESS;
}

ccu_result ccu_kernel_mgr::configure(asc_ccu_res_snapshot& res_pack)
{
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);
    dev_logic_id_ = asc::get_current_ccu_device_logic_id(); // Instance 不再携带设备号，定档口径
    translators_.clear();
    reference_mgrs_.clear();
    ccu_version_ = res_pack.get_ccu_version();
    const uint64_t* asc_custom = res_pack.get_control_ops();
    for (uint32_t i = 0; i < 8; ++i) {
        control_ops_[i] = asc_custom[i];
    }
    ccu_rep::ccu_rep_translator::set_ccu_version(ccu_version_);
    for (uint32_t die_id = 0; die_id < HCOMM_CCU_MAX_DIE_NUM; ++die_id) {
        if ((res_pack.get_valid_die_mask() & (1U << die_id)) == 0) {
            continue;
        }
        const HcommCcuDieMetadata* metadata = res_pack.get_die_metadata(die_id);
        CCU_CHK_PTR_NULL(metadata);
        mission_keys_[die_id] = metadata->missionKey;
        HcclResult trans_ret = instantiation_translator(static_cast<uint16_t>(die_id), res_pack);
        if (trans_ret != HcclResult::HCCL_SUCCESS) {
            translators_.clear();
            reference_mgrs_.clear();
            return static_cast<ccu_result>(trans_ret);
        }
    }
    // 按 CCU 版本选定指令生成器：V2 覆写 0.5rtt/相对跳转/变量化装载等翻译；
    // V1 落到基类默认 NOT_SUPPORT。进程内 per-mgr 单例，创建后跨 kernel 复用。
    if (ccu_version_ == HCOMM_CCU_VERSION_V2) {
        ins_gene_ptr_ = std::make_shared<ccu_rep::ccu_ins_generater_v2>();
    } else {
        ins_gene_ptr_ = std::make_shared<ccu_rep::ccu_ins_generater_v1>();
    }
    initialized_flag_ = true;
    return ccu_result::CCU_SUCCESS;
}

const uint64_t* ccu_kernel_mgr::get_control_ops() const { return control_ops_; }

HcclResult ccu_kernel_mgr::deinit()
{
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);
    HcclResult first_error = HcclResult::HCCL_SUCCESS;
    for (auto& item : kernel_map_) {
        if (item.second == nullptr) {
            continue;
        }
        const ccu_result ret = clear_kernel_instruction_resource(*item.second);
        if (first_error == HcclResult::HCCL_SUCCESS && ret != ccu_result::CCU_SUCCESS) {
            first_error = static_cast<HcclResult>(ret);
        }
    }
    initialized_flag_ = false;
    kernel_map_.clear();
    translators_.clear();
    reference_mgrs_.clear();
    return first_error;
}

ccu_result ccu_kernel_mgr::register_kernel(
    asc_ccu_res_snapshot& res_pack, const uint32_t die_id, const char* kernel_func_name, const void* kernel_func,
    const void** kernel_args, const uint32_t arg_num, ccu_kernel_handle& kernel_handle)
{
    // 允许kernelFuncName未空，此时传递默认名称
    (void)kernel_func_name;
    CCU_CHK_PTR_NULL(kernel_func);

    // 当前argNum仅允许 0 或 1
    if (arg_num > 1) {
        HCCL_ERROR("[%s] failed, arg_num[%u] only supports 0 or 1", __func__, arg_num);
        return ccu_result::CCU_E_PARA;
    }

    // 注意处理时序，需要先重置后处理rep
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);
    curr_kernel_ = std::make_unique<ccu_kernel>(); // 重置待注册kernel
    curr_kernel_->set_die_id(0);                   // 资源先记在 die 0，确定实际 die 后再迁移
    CCU_CHK_RET(curr_kernel_->setup_profiling_info(kernel_func_name));

    // 初始化翻译器（需在执行kernel func前设置，因为func执行时会创建rep对象）
    curr_kernel_->set_ins_generater(ins_gene_ptr_.get());
    curr_kernel_->set_ccu_version(ccu_version_);

    if (arg_num == 0) {
        auto ccu_kernel_func = reinterpret_cast<ccu_kernel_func_no_arg>(kernel_func);
        CCU_CHK_RET(ccu_kernel_func()); // 执行算法流程，生成rep和计算资源占用
    } else {
        CCU_CHK_PTR_NULL(kernel_args);
        const void* kernel_arg = kernel_args[0];
        CCU_CHK_PTR_NULL(kernel_arg);
        const auto kernel_arg_value = const_cast<ccu_kernel_arg>(kernel_arg);
        auto ccu_kernel_func = reinterpret_cast<ccu_kernel_func_one_arg>(kernel_func);
        CCU_CHK_RET(ccu_kernel_func(kernel_arg_value)); // 执行算法流程，生成rep和计算资源占用
    }

    curr_kernel_->flush_closable_pending_ifs(); // 处理未闭合的if
    CCU_CHK_RET(curr_kernel_->validate_and_apply_die(die_id, res_pack.get_valid_die_mask()));

    // 记录翻译过程所需常量并申请对应资源。正常流程 translator 已在 configure 中实例化，
    // 以下检查用于防御未 configure / 实例化失败后未回滚干净等异常路径。
    // 使用 find 而非 operator[]：后者对不存在的 key 会默认插入空 shared_ptr 污染容器
    const auto translator_outer_iter = translators_.find(curr_kernel_->get_die_id());
    CHK_PRT_RET(
        translator_outer_iter == translators_.end(),
        HCCL_ERROR(
            "[%s] failed, translator for die_id[%u] is not instantiated, please call configure() first.", __func__,
            curr_kernel_->get_die_id()),
        ccu_result::CCU_E_INTERNAL);
    const auto translator_iter = translator_outer_iter->second.find(0);
    CHK_PRT_RET(
        translator_iter == translator_outer_iter->second.end() || translator_iter->second == nullptr,
        HCCL_ERROR(
            "[%s] failed, translator for die_id[%u] is not instantiated, please call configure() first.", __func__,
            curr_kernel_->get_die_id()),
        ccu_result::CCU_E_INTERNAL);
    const auto& translator = translator_iter->second;
    CCU_CHK_RET(prepare_const_value_resources(translator->get_trans_dep()));

    ccu_result ret = alloc_res(res_pack);
    if (ret != ccu_result::CCU_SUCCESS) {
        HCCL_ERROR("[%s] alloc_res failed, resource not enough, ret[%d]", __func__, ret);
        return ret;
    }

    kernel_id_++;
    kernel_map_[kernel_id_] = std::move(curr_kernel_);

    kernel_handle = kernel_id_;
    return ccu_result::CCU_SUCCESS;
}

// 查询 kernel 资源需求：独立回放统计，只统计不注册。
ccu_result ccu_kernel_mgr::query_kernel_res_req(
    asc_ccu_res_snapshot& res_pack, const uint32_t die_id, const void* kernel_func, const void** kernel_args,
    const uint32_t arg_num, asc_ccu_res_request& res_req, uint32_t& instr_count)
{
    CCU_CHK_PTR_NULL(kernel_func);

    // 当前argNum仅允许 0 或 1
    if (arg_num > 1) {
        HCCL_ERROR("[%s] failed, arg_num[%u] only supports 0 or 1", __func__, arg_num);
        return ccu_result::CCU_E_PARA;
    }

    // 注意处理时序，需要先重置后处理rep（与 register_kernel 一致）
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);
    curr_kernel_ = std::make_unique<ccu_kernel>();
    curr_kernel_->set_die_id(0);

    // 初始化 ins 生成器：与 configure 保持一致按版本选择；未 configure 时由查询路径按实例版本兜底创建。
    if (!ins_gene_ptr_) {
        if (res_pack.get_ccu_version() == HCOMM_CCU_VERSION_V2) {
            ins_gene_ptr_ = std::make_shared<ccu_rep::ccu_ins_generater_v2>();
        } else {
            ins_gene_ptr_ = std::make_shared<ccu_rep::ccu_ins_generater_v1>();
        }
    }
    curr_kernel_->set_ins_generater(ins_gene_ptr_.get());
    curr_kernel_->set_ccu_version(res_pack.get_ccu_version());

    if (arg_num == 0) {
        auto ccu_kernel_func = reinterpret_cast<ccu_kernel_func_no_arg>(kernel_func);
        CCU_CHK_RET(ccu_kernel_func()); // 执行算法流程，生成rep和计算资源占用
    } else {
        CCU_CHK_PTR_NULL(kernel_args);
        const void* kernel_arg = kernel_args[0];
        CCU_CHK_PTR_NULL(kernel_arg);
        const auto kernel_arg_value = const_cast<ccu_kernel_arg>(kernel_arg);
        auto ccu_kernel_func = reinterpret_cast<ccu_kernel_func_one_arg>(kernel_func);
        CCU_CHK_RET(ccu_kernel_func(kernel_arg_value)); // 执行算法流程，生成rep和计算资源占用
    }

    curr_kernel_->flush_closable_pending_ifs(); // 处理未闭合的if
    CCU_CHK_RET(curr_kernel_->validate_and_apply_die(die_id, res_pack.get_valid_die_mask()));

    // 常量计入指令空间需求：仅 V2 有常量处理需求（V1 常量表恒为空，无需构造 trans_dep）。
    // 优先复用已实例化 translator 的 trans_dep；未 configure 时按 die 元数据现构一份，避免漏统计常量。
    if (res_pack.get_ccu_version() == HCOMM_CCU_VERSION_V2) {
        ccu_rep::trans_dep trans_dep{};
        const uint16_t kernel_die = static_cast<uint16_t>(curr_kernel_->get_die_id());
        auto translator_iter = translators_.find(kernel_die);
        if (translator_iter != translators_.end() && translator_iter->second[0] != nullptr) {
            trans_dep = translator_iter->second[0]->get_trans_dep();
        } else {
            CCU_CHK_RET(build_trans_dep(asc::get_current_ccu_device_logic_id(), kernel_die, res_pack, trans_dep));
        }
        CCU_CHK_RET(prepare_const_value_resources(trans_dep));
    }

    const uint32_t kernel_die_id = curr_kernel_->get_die_id();
    res_req = curr_kernel_->get_resource_request();
    instr_count = static_cast<uint32_t>(compute_kernel_instr_region_size(*curr_kernel_));

    // 只统计不注册：丢弃 curr_kernel_，不动 kernel_id_/kernel_map_
    curr_kernel_.reset();
    HCCL_INFO("[%s] success, die_id[%u], instr_count[%u].", __func__, kernel_die_id, instr_count);
    return ccu_result::CCU_SUCCESS;
}

static void dump_res_req_info(const asc_ccu_res_request& total_res)
{
    for (uint32_t i = 0; i < CCU_MAX_IODIE_NUM; i++) {
        if (total_res.count[HCOMM_CCU_BATCH_RES_MS][i] != 0 || total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_MS][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_CKE][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_CKE][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_LOOP][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_LOOP][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_GSA][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_GSA][i] != 0 || total_res.count[HCOMM_CCU_BATCH_RES_XN][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_XN][i] != 0 ||
            total_res.count[HCOMM_CCU_BATCH_RES_MISSION][i] != 0) {
            HCCL_DEBUG(
                "dump_res_req_info: die_id[%u], ms_req[%u], block_ms_req[%u], cke_req[%u], block_cke_req[%u], "
                "loop_engine_req[%u], block_loop_engine_req[%u], gsa_req[%u], block_gsa_req[%u], xn_req[%u], "
                "block_xn_req[%u], mission_req[%u]",
                i, total_res.count[HCOMM_CCU_BATCH_RES_MS][i], total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_MS][i],
                total_res.count[HCOMM_CCU_BATCH_RES_CKE][i], total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_CKE][i],
                total_res.count[HCOMM_CCU_BATCH_RES_LOOP][i], total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_LOOP][i],
                total_res.count[HCOMM_CCU_BATCH_RES_GSA][i], total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_GSA][i],
                total_res.count[HCOMM_CCU_BATCH_RES_XN][i], total_res.count[HCOMM_CCU_BATCH_RES_BLOCK_XN][i],
                total_res.count[HCOMM_CCU_BATCH_RES_MISSION][i]);
        }
    }
}

// 汇总某资源区间列表的数量总和（区间 count 求和）
static uint32_t sum_range_count(const std::vector<asc_ccu_res_range>& ranges)
{
    uint32_t total = 0;
    for (const auto& range : ranges) {
        total += range.count;
    }
    return total;
}

// 打印资源池每 die 各类型的剩余数量
static void dump_res_pool_info(const char* tag, const asc_ccu_res_repository& res_repo)
{
    for (uint32_t dieId = 0; dieId < HCOMM_CCU_MAX_DIE_NUM; dieId++) {
        const uint32_t loopNum = sum_range_count(res_repo.loop_engine[dieId]);
        const uint32_t blockLoopNum = sum_range_count(res_repo.block_loop_engine[dieId]);
        const uint32_t msNum = sum_range_count(res_repo.ms[dieId]);
        const uint32_t blockMsNum = sum_range_count(res_repo.block_ms[dieId]);
        const uint32_t ckeNum = sum_range_count(res_repo.cke[dieId]);
        const uint32_t blockCkeNum = sum_range_count(res_repo.block_cke[dieId]);
        const uint32_t gsaNum = sum_range_count(res_repo.gsa[dieId]);
        const uint32_t blockGsaNum = sum_range_count(res_repo.block_gsa[dieId]);
        const uint32_t xnNum = sum_range_count(res_repo.xn[dieId]);
        const uint32_t blockXnNum = sum_range_count(res_repo.block_xn[dieId]);
        const uint32_t missionNum = sum_range_count(res_repo.mission[dieId]);
        if (loopNum == 0 && blockLoopNum == 0 && msNum == 0 && blockMsNum == 0 && ckeNum == 0 && blockCkeNum == 0 &&
            gsaNum == 0 && blockGsaNum == 0 && xnNum == 0 && blockXnNum == 0 && missionNum == 0) {
            continue;
        }
        HCCL_DEBUG(
            "dump_res_pool_info[%s]: die_id[%u], loop[%u], block_loop[%u], ms[%u], block_ms[%u], cke[%u], "
            "block_cke[%u], gsa[%u], block_gsa[%u], xn[%u], block_xn[%u], mission[%u]",
            tag, dieId, loopNum, blockLoopNum, msNum, blockMsNum, ckeNum, blockCkeNum, gsaNum, blockGsaNum, xnNum,
            blockXnNum, missionNum);
    }
}

static size_t compute_kernel_instr_region_size(ccu_kernel& kernel)
{
    return static_cast<size_t>(kernel.get_instr_count()) +
           ccu_rep::ccu_rep_translator::get_instr_num(kernel.get_ccu_version()) +
           kernel.get_const_value2_var_map().size() +
           static_cast<size_t>(kernel.get_rep_need_to_add_latency()) * ccu_rep::ccu_cke_raw_latency +
           static_cast<size_t>(kernel.get_lsx_rep_reserve_count()) * 2U * ccu_rep::ccu_xn_raw_latency +
           // ClearX 区间展开登记后，"ClearX 写 -> 任意单 Xn 读者" 的 NOP 由读者条数决定：
           // 每个读者最坏补 (latency-1) 条。与上面 lsx 按写者预留的口径互补，缺一会越界。
           static_cast<size_t>(kernel.get_cleared_xn_reader_reserve_count()) * ccu_rep::ccu_xn_raw_latency;
}

// 指令空间经控制操作槽位向 hcomm 按需申请（不再从本地 range 池切分）
static ccu_result set_kernel_instruction_resource(
    std::unique_ptr<ccu_kernel>& kernel, const asc_ccu_res_repository& allocated)
{
    const uint32_t die_id = kernel->get_die_id();
    const size_t instr_count = compute_kernel_instr_region_size(*kernel);
    if (instr_count == 0 || instr_count > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
        HCCL_ERROR(
            "[ccu_kernel_mgr][%s] invalid instruction count[%zu], die_id[%u], validRange[1, %u].", __func__,
            instr_count, die_id, std::numeric_limits<uint32_t>::max());
        return ccu_result::CCU_E_INTERNAL;
    }

    const auto alloc_inst_space = reinterpret_cast<HcommCcuInstSpaceAllocCallBack>(
        get_current_ccu_control_ops()[HCOMM_CCU_CONTROL_SLOT_ALLOC_INST_SPACE]);
    CHK_PRT_RET(
        alloc_inst_space == nullptr,
        HCCL_ERROR("[ccu_kernel_mgr][%s] asc_custom.alloc_inst_space is nullptr.", __func__),
        ccu_result::CCU_E_INTERNAL);
    uint32_t start_inst_id = 0;
    const int32_t dev_logic_id = asc::get_current_ccu_device_logic_id();
    const int32_t ret = alloc_inst_space(dev_logic_id, die_id, static_cast<uint32_t>(instr_count), &start_inst_id);
    CHK_PRT_RET(
        ret != 0,
        HCCL_ERROR(
            "[ccu_kernel_mgr][%s] alloc_inst_space failed, die_id[%u] instr_num[%zu] ret[%d].", __func__, die_id,
            instr_count, ret),
        static_cast<ccu_result>(ret));

    // 申请到的区间记为本地 instruction range：un_register 时仅需清记录（释放由 hcomm 池整体归还）
    asc_ccu_res_range ins_info{};
    ins_info.resource_type = HCOMM_CCU_BATCH_RES_MISSION; // 类型仅作记录占位，指令不再回池
    ins_info.die_id = die_id;
    ins_info.start_id = start_inst_id;
    ins_info.count = static_cast<uint32_t>(instr_count);
    HCCL_INFO(
        "[ccu_kernel_mgr][%s]: die_id[%u], start_id[%u], count[%u]", __func__, die_id, ins_info.start_id,
        ins_info.count);
    kernel->set_instr_id(ins_info.start_id);
    kernel->set_instruction_resource(ins_info);

    return ccu_result::CCU_SUCCESS;
}

ccu_result ccu_kernel_mgr::prepare_const_value_resources(const ccu_rep::trans_dep& trans_dep)
{
    // insGenerator统计rep中常量，并填写当前kernel的常量表，当前只有V2有对应处理，V1没有常量处理需求
    CCU_CHK_PTR_NULL(curr_kernel_);
    const auto& rep_vec = curr_kernel_->get_rep_sequence();

    CCU_CHK_PTR_NULL(ins_gene_ptr_);
    for (uint32_t index = 0; index < rep_vec.size(); index++) {
        const auto& cur_rep_type = rep_vec[index]->type();
        ccu_rep::ccu_rep_base* cur_rep_ptr = rep_vec[index].get();
        CCU_CHK_PTR_NULL(cur_rep_ptr);

        // 遍历每个rep，包括repBlock中的每个rep，将常量资源需求记录在currkernel中
        ins_gene_ptr_->prepare_const_value(cur_rep_ptr, trans_dep, curr_kernel_.get());
        if (cur_rep_type == ccu_rep::ccu_rep_type::block || cur_rep_type == ccu_rep::ccu_rep_type::func_block ||
            cur_rep_type == ccu_rep::ccu_rep_type::loop_block) {
            ccu_rep::ccu_rep_block* cur_rep_block_ptr = static_cast<ccu_rep::ccu_rep_block*>(cur_rep_ptr);
            CCU_CHK_PTR_NULL(cur_rep_block_ptr);
            for (const auto& rep_in_block : cur_rep_block_ptr->get_reps()) {
                ins_gene_ptr_->prepare_const_value(rep_in_block.get(), trans_dep, curr_kernel_.get());
            }
        }
    }
    return ccu_result::CCU_SUCCESS;
}

ccu_result ccu_kernel_mgr::alloc_res(asc_ccu_res_snapshot& res_pack)
{
    asc_ccu_res_request res_req = curr_kernel_->get_resource_request();
    asc_ccu_res_repository remaining{};
    asc_ccu_res_repository allocated{};
    ccu_result plan_ret = plan_kernel_resources(res_pack.get_ccu_res_repo(), res_req, remaining, allocated);
    if (plan_ret != ccu_result::CCU_SUCCESS) {
        dump_res_req_info(res_req);
        // 失败时 remaining/allocated 未写入，打印分配前的池余量定位缺哪种资源
        dump_res_pool_info("avail_on_alloc_fail", res_pack.get_ccu_res_repo());
        HCCL_ERROR("[ccu_kernel_mgr][%s] resource is not enough.", __func__);
        return plan_ret;
    }

    CCU_CHK_RET(set_kernel_instruction_resource(curr_kernel_, allocated));
    dump_res_pool_info("allocated", allocated);
    dump_res_pool_info("remaining_after_alloc", remaining);

    res_pack.get_ccu_res_repo() = std::move(remaining);
    curr_kernel_->set_res_repository(std::move(allocated));
    const HcommCcuDieMetadata* metadata = res_pack.get_die_metadata(curr_kernel_->get_die_id());
    CCU_CHK_PTR_NULL(metadata);
    curr_kernel_->set_mission_key(metadata->missionKey);

    return ccu_result::CCU_SUCCESS;
}

template <typename t1, typename t2>
HcclResult reset_rep_resource_template(
    std::vector<t1>& resource, const std::vector<t2>& repository, const uint32_t start_index = 0)
{
    // 先判 start_index 再做减法：repository.size() 与 start_index 均为无符号，
    // 直接相减在 start_index > repository.size() 时下溢回绕，越界守卫恒失效
    if (start_index > repository.size() || resource.size() > repository.size() - start_index) {
        HCCL_ERROR(
            "[ccu_kernel_mgr][reset_rep_resource_template] resource size[%zu] bigger than "
            "repository size[%zu] minus start_index[%u], typeid[%s]",
            resource.size(), repository.size(), start_index, typeid(t1).name());
        return HcclResult::HCCL_E_INTERNAL;
    }

    for (uint32_t j = 0; j < resource.size(); j++) {
        resource[j].reset(repository[j + start_index].start_id);
    }

    return HcclResult::HCCL_SUCCESS;
}

static HcclResult reset_rep_resource_to_res_repository(
    ccu_rep_resource& total_rep_res, const asc_ccu_res_repository& total_res_repository)
{
    // 遍历translatorRepRes, 将每个rep的虚拟资源翻译到实际物理资源上
    for (uint32_t i = 0; i < CCU_MAX_IODIE_NUM; i++) {
        CHK_RET(reset_rep_resource_template(total_rep_res.ccubufs[i], total_res_repository.ms[i]));
        CHK_RET(reset_rep_resource_template(total_rep_res.block_ccubufs[i], total_res_repository.block_ms[i]));
        CHK_RET(reset_rep_resource_template(total_rep_res.executor[i], total_res_repository.loop_engine[i]));
        CHK_RET(
            reset_rep_resource_template(total_rep_res.block_executor[i], total_res_repository.block_loop_engine[i]));
        CHK_RET(reset_rep_resource_template(total_rep_res.completed_event[i], total_res_repository.cke[i]));
        CHK_RET(reset_rep_resource_template(total_rep_res.block_completed_event[i], total_res_repository.block_cke[i]));
        CHK_RET(reset_rep_resource_template(
            total_rep_res.local_notify[i], total_res_repository.block_cke[i],
            total_rep_res.block_completed_event[i].size())); // 两类资源都使用block cke，需要调整起始分配位置
        CHK_RET(reset_rep_resource_template(total_rep_res.address[i], total_res_repository.gsa[i]));
        CHK_RET(reset_rep_resource_template(total_rep_res.block_address[i], total_res_repository.block_gsa[i]));
        CHK_RET(reset_rep_resource_template(total_rep_res.variable[i], total_res_repository.xn[i]));
        CHK_RET(reset_rep_resource_template(total_rep_res.continuous_variable[i], total_res_repository.block_xn[i]));
    }
    return HcclResult::HCCL_SUCCESS;
}

using die_res_infos = std::array<std::vector<asc_ccu_res_range>, CCU_MAX_IODIE_NUM>;
static HcclResult save_kernel_mission_info(ccu_kernel* kernel, const die_res_infos& mission_id)
{
    const uint32_t die_id = kernel->get_die_id();
    if (die_id >= CCU_MAX_IODIE_NUM) {
        HCCL_ERROR("[%s] failed, die_id[%u] is out of range [0, %u).", __func__, die_id, CCU_MAX_IODIE_NUM);
        return HcclResult::HCCL_E_PARA;
    }
    // 从missionId中获取一个元素并从missionId中删除，当前应只有一个元素，且无需删除
    if (mission_id[die_id].empty()) {
        HCCL_ERROR("[%s] failed, die_id[%u] does not have missions.", __func__, die_id);
        return HcclResult::HCCL_E_INTERNAL;
    }

    kernel->set_mission_id(mission_id[die_id].back().start_id);
    return HcclResult::HCCL_SUCCESS;
}

static void dump_res_repository_info(const asc_ccu_res_repository& res_repo)
{
    for (uint32_t i = 0; i < CCU_MAX_IODIE_NUM; i++) {
        if (res_repo.ms[i].size() != 0 || res_repo.block_ms[i].size() != 0 || res_repo.cke[i].size() != 0 ||
            res_repo.block_cke[i].size() != 0 || res_repo.loop_engine[i].size() != 0 ||
            res_repo.block_loop_engine[i].size() != 0 || res_repo.gsa[i].size() != 0 ||
            res_repo.block_gsa[i].size() != 0 || res_repo.xn[i].size() != 0 || res_repo.block_xn[i].size() != 0 ||
            res_repo.mission[i].size() != 0) {
            HCCL_DEBUG(
                "dump_res_repository: die_id[%u], ms_size[%zu], block_ms_size[%zu], cke_size[%zu], "
                "block_cke_size[%zu], loop_engine_size[%zu], block_loop_engine_size[%zu], gsa_size[%zu], "
                "block_gsa_size[%zu], xn_size[%zu], block_xn_size[%zu], mission_size[%zu]",
                i, res_repo.ms[i].size(), res_repo.block_ms[i].size(), res_repo.cke[i].size(),
                res_repo.block_cke[i].size(), res_repo.loop_engine[i].size(), res_repo.block_loop_engine[i].size(),
                res_repo.gsa[i].size(), res_repo.block_gsa[i].size(), res_repo.xn[i].size(),
                res_repo.block_xn[i].size(), res_repo.mission[i].size());
        }
    }
}

inline void expand_res_info(
    std::vector<asc_ccu_res_range>& expend_res_infos, const std::vector<asc_ccu_res_range>& res_infos)
{
    // 将resInfo中的资源信息还原为单个资源粒度
    for (auto& res_info : res_infos) {
        for (uint32_t id = 0; id < res_info.count; id++) {
            expend_res_infos.push_back({res_info.resource_type, res_info.die_id, res_info.start_id + id, 1});
        }
    }
}

static ccu_result expand_res_repo(asc_ccu_res_repository& total_res, const asc_ccu_res_repository& tmp_res_repository)
{
    // 合并获取的所持有的资源信息, 按照类型合并资源总和到totalRes中
    for (uint32_t i = 0; i < CCU_MAX_IODIE_NUM; i++) {
        expand_res_info(total_res.ms[i], tmp_res_repository.ms[i]);
        expand_res_info(total_res.block_ms[i], tmp_res_repository.block_ms[i]);
        expand_res_info(total_res.loop_engine[i], tmp_res_repository.loop_engine[i]);
        expand_res_info(total_res.block_loop_engine[i], tmp_res_repository.block_loop_engine[i]);
        expand_res_info(total_res.cke[i], tmp_res_repository.cke[i]);
        expand_res_info(total_res.block_cke[i], tmp_res_repository.block_cke[i]);
        expand_res_info(total_res.gsa[i], tmp_res_repository.gsa[i]);
        expand_res_info(total_res.block_gsa[i], tmp_res_repository.block_gsa[i]);
        expand_res_info(total_res.xn[i], tmp_res_repository.xn[i]);
        expand_res_info(total_res.block_xn[i], tmp_res_repository.block_xn[i]);
        expand_res_info(total_res.mission[i], tmp_res_repository.mission[i]);
    }
    dump_res_repository_info(total_res);
    return ccu_result::CCU_SUCCESS;
}

template <typename t>
static HcclResult merge_exported_resources(
    const std::unordered_map<std::string, t>& input_res, std::unordered_map<std::string, t>& output_res)
{
    for (const auto& item : input_res) {
        const auto& res_tag = item.first;
        if (output_res.find(res_tag) != output_res.end()) {
            HCCL_ERROR(
                "[ccu_kernel_mgr][%s] failed, exported resource tag[%s] already exists, "
                "please check.",
                __func__, res_tag.c_str());
            return HcclResult::HCCL_E_PARA;
        }

        output_res.insert(item);
    }

    return HcclResult::HCCL_SUCCESS;
}

template <typename t>
static HcclResult reset_imported_resources(
    std::unordered_map<std::string, t>& imported_res, const std::unordered_map<std::string, t>& exported_res)
{
    for (auto& item : imported_res) {
        const auto& res_tag = item.first;
        const auto& iter = exported_res.find(res_tag);
        if (iter == exported_res.end()) {
            HCCL_ERROR("[ccu_kernel_mgr][%s] failed to find exported resources by tag[%s].", __func__, res_tag.c_str());
            return HcclResult::HCCL_E_NOT_FOUND;
        }

        item.second.reset(iter->second.id(), iter->second.die_id());
    }

    return HcclResult::HCCL_SUCCESS;
}

static HcclResult process_inter_ctx_res(const std::vector<ccu_kernel*>& kernels)
{
    std::unordered_map<std::string, ccu_rep::local_notify> total_exported_notifies;

    for (const auto kernel : kernels) {
        const auto& exported_res = kernel->get_exported_res();
        CHK_RET(merge_exported_resources(exported_res.shared_notifies, total_exported_notifies));
    }

    for (auto kernel : kernels) {
        auto& imported_res = kernel->get_imported_res();
        CHK_RET(reset_imported_resources(imported_res.shared_notifies, total_exported_notifies));
    }

    return HcclResult::HCCL_SUCCESS;
}

static HcclResult trans_rep_res_to_phy_res(const std::vector<ccu_kernel*>& kernels)
{
    for (auto kernel : kernels) {
        const auto& total_res_repository = kernel->get_res_repository();
        auto& total_rep_res = kernel->get_resource();

        // 将ccu kernel持有的物理资源赋给资源对象
        asc_ccu_res_repository expanded_res_repo{};
        expand_res_repo(expanded_res_repo, total_res_repository);
        CHK_RET(reset_rep_resource_to_res_repository(total_rep_res, expanded_res_repo));

        CHK_RET(save_kernel_mission_info(kernel, total_res_repository.mission));
    }

    CHK_RET(process_inter_ctx_res(kernels));

    return HcclResult::HCCL_SUCCESS;
}

ccu_result ccu_kernel_mgr::translate(const std::vector<ccu_kernel_handle>& kernel_handles)
{
    if (kernel_handles.empty()) {
        HCCL_INFO("[ccu_kernel_mgr][%s] passed, kernel_handles are empty.", __func__);
        return ccu_result::CCU_SUCCESS;
    }

    std::vector<ccu_kernel*> kernels{};
    // kernel_map_ 持有 unique_ptr<ccu_kernel>，un_register/deinit 只持 kernel_map_mutex_
    // 不持 translate_mutex_；提取裸指针后若提前释放本锁，翻译期间并发的 erase/clear
    // 会使 kernels 悬空（UAF）并令 reference_mgrs_ 遍历与 clear 产生数据竞争，
    // 因此两把锁必须同持到翻译结束。
    std::unique_lock<std::mutex> map_lock(kernel_map_mutex_, std::defer_lock);
    std::unique_lock<std::mutex> translate_lock(translate_mutex_, std::defer_lock);
    std::lock(map_lock, translate_lock);
    for (const auto kernel_handle : kernel_handles) {
        const auto& iter = kernel_map_.find(kernel_handle);
        if (iter == kernel_map_.end()) {
            HCCL_ERROR(
                "[ccu_kernel_mgr][%s] failed to find kernel by ccu kernel handle[0x%llx].", __func__, kernel_handle);
            return ccu_result::CCU_E_NOT_FOUND;
        }

        kernels.push_back(iter->second.get());
    }

    constexpr bool is_func_block = false; // 当前不支持MC2

    CCU_CHK_RET(trans_rep_res_to_phy_res(kernels));
    CCU_CHK_RET(trans_rep_sequence_to_microcode(kernels, is_func_block));

    for (auto& reference_mgr_map : reference_mgrs_) {
        for (auto& reference_mgr : reference_mgr_map.second) {
            reference_mgr.second->clear_rep_reference();
        }
    }
    return ccu_result::CCU_SUCCESS;
}

ccu_result ccu_kernel_mgr::un_register(const ccu_kernel_handle kernel_handle)
{
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);

    // 校验kernelMap_中是否存在executorId对应的kernel
    auto it = kernel_map_.find(kernel_handle);
    CHK_PRT_RET(
        it == kernel_map_.end(),
        HCCL_ERROR("[ccu_kernel_mgr][%s] kernel_handle [%llu] does not exist", __func__, kernel_handle),
        ccu_result::CCU_E_NOT_FOUND);

    CCU_CHK_RET(clear_kernel_instruction_resource(*it->second));
    kernel_map_.erase(kernel_handle);
    return ccu_result::CCU_SUCCESS;
}

HcclResult ccu_kernel_mgr::instantiation_translator(const uint16_t die_id, asc_ccu_res_snapshot& res_pack)
{
    ccu_rep::trans_dep trans_dep{};
    CHK_RET(build_trans_dep(dev_logic_id_, die_id, res_pack, trans_dep));

    // 实例化CcuRepReferenceManager和CcuRepTranslator，并为CcuRepReferenceManager绑定物理资源
    for (uint32_t i = 0; i < ccu_rep::ccu_translator_mission_slot_num; i++) {
        reference_mgrs_[die_id][i] = std::make_shared<asc::ccu_rep::ccu_rep_reference_manager>(die_id);
        translators_[die_id][i] =
            std::make_shared<asc::ccu_rep::ccu_rep_translator>(reference_mgrs_[die_id][i], trans_dep);
    }

    ccu_rep_resource translator_rep_res;
    for (uint32_t i = 0; i < ccu_rep::ccu_translator_mission_slot_num; i++) {
        reference_mgrs_[die_id][i]->get_res(translator_rep_res);
        translators_[die_id][i]->get_res(translator_rep_res);
    }

    asc_ccu_res_repository expanded_translator_res_repository;
    ccu_result ccu_ret = expand_res_repo(expanded_translator_res_repository, res_pack.get_translator_res_repo());
    if (ccu_ret != ccu_result::CCU_SUCCESS) {
        return static_cast<HcclResult>(ccu_ret);
    }
    // 将translator中的rep虚拟资源按类型进行和CCU物理资源映射
    HcclResult hccl_ret = reset_rep_resource_to_res_repository(translator_rep_res, expanded_translator_res_repository);
    if (hccl_ret != HcclResult::HCCL_SUCCESS) {
        return hccl_ret;
    }
    dump_res_pool_info("translator_reserved", res_pack.get_translator_res_repo());
    return HcclResult::HCCL_SUCCESS;
}

HcclResult ccu_kernel_mgr::load_instruction(const ccu_rep::ccu_instr_info& instr_info, const uint32_t die_id)
{
    const uint32_t instr_num = static_cast<uint32_t>(instr_info.instr_vec.size());

    if (instr_num == 0) {
        return HcclResult::HCCL_E_PARA;
    }

    // 控制操作槽 2：data 为 host 指针，设备内存暂存与驱动交互均由 hcomm 在其 SO 内完成
    const auto submit_insts = reinterpret_cast<HcommCcuInstSpaceSubmitCallBack>(
        get_current_ccu_control_ops()[HCOMM_CCU_CONTROL_SLOT_SUBMIT_INSTS]);
    CHK_PRT_RET(
        submit_insts == nullptr, HCCL_ERROR("[ccu_kernel_mgr][%s] asc_custom.submit_insts is nullptr.", __func__),
        HcclResult::HCCL_E_INTERNAL);
    auto ret = static_cast<HcclResult>(
        submit_insts(dev_logic_id_, die_id, instr_info.start_instr_id, instr_info.instr_vec.data(), instr_num));
    if (ret != HcclResult::HCCL_SUCCESS) {
        HCCL_ERROR(
            "[ccu_kernel_mgr][%s] failed to submit instructions, "
            "dev_logic_id[%d] die_id[%u] start_instr_id[%u] instr_num[%u] ret[%d].",
            __func__, dev_logic_id_, die_id, instr_info.start_instr_id, instr_num, ret);
        return ret;
    }

    return HcclResult::HCCL_SUCCESS;
}

HcclResult ccu_kernel_mgr::trans_rep_sequence_to_microcode(const std::vector<ccu_kernel*>& kernels, bool is_func_block)
{
    for (auto kernel : kernels) {
        const uint32_t die_id = kernel->get_die_id();
        const uint32_t mission_id = kernel->get_mission_id();

        // 使用 find 查找 translator 而非 operator[]：后者对未实例化的槽位会默认插入
        // 空 shared_ptr 并在此处直接解引用崩溃；find 路径可给出明确的错误码
        const auto translator_outer_iter = translators_.find(static_cast<uint16_t>(die_id));
        CHK_PRT_RET(
            translator_outer_iter == translators_.end(),
            HCCL_ERROR(
                "[%s] failed, translator for die_id[%u] is not instantiated, please call configure() first.", __func__,
                die_id),
            HcclResult::HCCL_E_NOT_FOUND);
        const auto translator_iter = translator_outer_iter->second.find(static_cast<uint16_t>(mission_id));
        CHK_PRT_RET(
            mission_id >= ccu_rep::ccu_translator_mission_slot_num ||
                translator_iter == translator_outer_iter->second.end() || translator_iter->second == nullptr,
            HCCL_ERROR(
                "[%s] failed, translator for die_id[%u] mission_id[%u] is not instantiated, "
                "please call configure() first.",
                __func__, die_id, mission_id),
            HcclResult::HCCL_E_NOT_FOUND);
        const auto& translator = translator_iter->second;

        try {
            const auto& instr_info =
                translator->translate(kernel, kernel->get_rep_sequence(), kernel->get_instr_id(), is_func_block);
            const size_t region_size = compute_kernel_instr_region_size(*kernel);
            CHK_PRT_RET(
                instr_info.instr_vec.size() > region_size,
                HCCL_ERROR(
                    "[ccu_kernel_mgr][%s] optimized instruction count[%zu] exceeds reserved region[%zu].", __func__,
                    instr_info.instr_vec.size(), region_size),
                HcclResult::HCCL_E_INTERNAL);
            CHK_RET(load_instruction(instr_info, die_id));
            kernel->set_ccu_instr_info(instr_info); // 指令下发成功后可以对kernel进行launch
        } catch (const ::asc::ccu::detail::ccu_exception& exception) {
            HCCL_ERROR("[%s] exception: %s", __func__, exception.what());
            return static_cast<HcclResult>(exception.code());
        } catch (const std::runtime_error& exception) {
            HCCL_ERROR("[%s] runtime error: %s", __func__, exception.what());
            return HcclResult::HCCL_E_RUNTIME;
        } catch (const std::logic_error& exception) {
            HCCL_ERROR("[%s] logic error: %s", __func__, exception.what());
            return HcclResult::HCCL_E_INTERNAL;
        } catch (const std::exception& exception) {
            HCCL_ERROR("[%s] exception: %s", __func__, exception.what());
            return HcclResult::HCCL_E_INTERNAL;
        } catch (...) {
            HCCL_ERROR(
                "[%s] unknown exception, failed to translate or load kernel instruction, dieId[%u], missionId[%u]",
                __func__, die_id, mission_id);
            return HcclResult::HCCL_E_INTERNAL;
        }
    }

    return HcclResult::HCCL_SUCCESS;
}

ccu_kernel* ccu_kernel_mgr::get_kernel(const ccu_kernel_handle kernel_handle)
{
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);
    auto it = kernel_map_.find(kernel_handle);
    if (it == kernel_map_.end()) {
        HCCL_ERROR("[ccu_kernel_mgr][%s] handle[%llx] does not exist.", __func__, kernel_handle);
        return nullptr;
    }

    return it->second.get();
}

ccu_result ccu_kernel_mgr::get_ccu_kernel_info(const ccu_kernel_handle kernel_handle, ccu_kernel_info& info)
{
    std::unique_lock<std::mutex> lock(kernel_map_mutex_);
    auto it = kernel_map_.find(kernel_handle);
    if (it == kernel_map_.end()) {
        HCCL_ERROR("[ccu_kernel_mgr][%s] handle[%llx] does not exist.", __func__, kernel_handle);
        return ccu_result::CCU_E_NOT_FOUND;
    }
    CCU_CHK_RET(it->second->get_ccu_kernel_info(info));
    return ccu_result::CCU_SUCCESS;
}

ccu_kernel* ccu_kernel_mgr::get_current_kernel() { return curr_kernel_.get(); }

} // namespace asc
