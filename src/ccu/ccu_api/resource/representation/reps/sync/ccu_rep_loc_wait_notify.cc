/**
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#include "ccu_api/resource/representation/ccu_rep_v1.h"
#include "ccu_api/resource/representation/reps/sync/ccu_rep_loc_wait_notify.h"
#include <climits>
#include "ccu_api/common/ccu_exception.h"
#include "ccu_api/resource/representation/reps/translator/ccu_ins_generater_v1.h"
#include "ccu_api/resource/kernel/ccu_kernel.h"
namespace asc {
namespace ccu_rep {

ccu_rep_loc_wait_notify::ccu_rep_loc_wait_notify(
    ccu_ins_generater_base* ins_gen_ptr, const local_notify& notify, const uint32_t mask, bool is_profiling)
    : ins_gen_ptr_(ins_gen_ptr), notify_(notify), mask_(mask), is_profiling_(is_profiling)
{
    type_ = ccu_rep_type::loc_wait_notify;
    instr_count_ = ins_gen_ptr->get_instr_count(type_);
}

bool ccu_rep_loc_wait_notify::translate(
    ccu_kernel* ccu_kernel, ccu_instr*& instr, uint16_t& instr_id, const trans_dep& dep)
{
    this->instr_id_ = instr_id;
    translated_ = true;

    CHK_PRT_THROW(
        ins_gen_ptr_->ccu_rep_loc_wait_notify_translate(ccu_kernel, instr, this) != HCCL_SUCCESS,
        HCCL_ERROR("[CcuRepLocWaitNotify][translate] failed to translate for instrId[%u]", instr_id),
        ccu_result::CCU_E_INTERNAL, "CcuRepLocWaitNotify translate failed");
    CHK_PRT_THROW(
        (instr_id > UINT16_MAX - instr_count_),
        HCCL_ERROR(
            "[CcuRepLocWaitNotify::translate] uint16 integer overflow occurs, "
            "instrId = [%hu], instrCount = [%hu], totalInstrId = [%u], validRange = [0, %hu]",
            instr_id, instr_count_, static_cast<uint32_t>(instr_id) + instr_count_, UINT16_MAX),
        ccu_result::CCU_E_INTERNAL, "integer overflow");

    instr_id += instr_count_;
    return translated_;
}

std::string ccu_rep_loc_wait_notify::describe()
{
    return asc::format_ccu_message("CcuRepLocWaitNotify=id[%u], mask[%04x]", notify_.id(), mask_);
}

}; // namespace ccu_rep
}; // namespace asc
