/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_CCU_KERNEL_MGR_H
#define ASCCOMM_CCU_KERNEL_MGR_H

#include <array>
#include <mutex>
#include <unordered_map>

#include "ccu_api/resource/kernel/ccu_kernel.h"
#include "ccu_api/resource/common/asc_ccu_res_snapshot.h"

#include "ccu_api/resource/representation/reps/translator/ccu_rep_translator_v1.h"

#include "ccu_api/resource/representation/reps/translator/ccu_ins_generater_base.h"

namespace asc {

using namespace ccu_rep;

class ccu_kernel_mgr {
public:
    static ccu_kernel_mgr& get_instance(int32_t device_logic_id);

    HcclResult init();
    HcclResult deinit();
    ccu_result configure(asc_ccu_res_snapshot& res_pack);

    ccu_result register_kernel(
        asc_ccu_res_snapshot& res_pack, uint32_t die_id, const char* kernel_func_name, const void* kernel_func,
        const void** kernel_args, const uint32_t arg_num, ccu_kernel_handle& kernel_handle);

    // 查询 kernel 资源需求，出参按 kernel 所属 die 汇总
    ccu_result query_kernel_res_req(
        asc_ccu_res_snapshot& res_pack, uint32_t die_id, const void* kernel_func, const void** kernel_args,
        const uint32_t arg_num, asc_ccu_res_request& res_req, uint32_t& instr_count);

    ccu_result translate(const std::vector<ccu_kernel_handle>& kernel_handles);

    ccu_kernel* get_kernel(ccu_kernel_handle kernel_handle);
    ccu_result get_ccu_kernel_info(ccu_kernel_handle kernel_handle, ccu_kernel_info& info);
    ccu_result un_register(ccu_kernel_handle kernel_handle);

    ccu_kernel* get_current_kernel();
    const uint64_t* get_control_ops() const; // 控制操作槽位数组

private:
    explicit ccu_kernel_mgr() = default;
    ~ccu_kernel_mgr();

    ccu_kernel_mgr(const ccu_kernel_mgr& that) = delete;
    ccu_kernel_mgr& operator=(const ccu_kernel_mgr& that) = delete;

private:
    ccu_result prepare_const_value_resources(const ccu_rep::trans_dep& trans_dep);
    ccu_result alloc_res(asc_ccu_res_snapshot& res_pack);

    HcclResult instantiation_translator(uint16_t die_id, asc_ccu_res_snapshot& res_pack);
    HcclResult trans_rep_sequence_to_microcode(const std::vector<ccu_kernel*>& kernels, bool is_func_block);
    HcclResult load_instruction(const ccu_rep::ccu_instr_info& instr_info, const uint32_t die_id);

private:
    bool initialized_flag_{false};
    int32_t dev_logic_id_{-1};
    std::mutex kernel_map_mutex_{};
    std::mutex translate_mutex_{};
    ccu_kernel_handle kernel_id_ = 0;
    std::unordered_map<ccu_kernel_handle, std::unique_ptr<ccu_kernel>> kernel_map_{};

    std::unordered_map<uint16_t, std::unordered_map<uint16_t, std::shared_ptr<ccu_rep::ccu_rep_translator>>>
        translators_;
    std::unordered_map<uint16_t, std::unordered_map<uint16_t, std::shared_ptr<ccu_rep::ccu_rep_reference_manager>>>
        reference_mgrs_;
    std::unique_ptr<ccu_kernel> curr_kernel_{nullptr};
    std::shared_ptr<ccu_ins_generater_base> ins_gene_ptr_;
    uint32_t ccu_version_{static_cast<uint32_t>(HCOMM_CCU_VERSION_INVALID)};
    std::array<uint32_t, HCOMM_CCU_MAX_DIE_NUM> mission_keys_{};
    uint64_t control_ops_[8]{};
};
}; // namespace asc
#endif // HCOMM_CCU_KERNEL_MGR_IMP_H
