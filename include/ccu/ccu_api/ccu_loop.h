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
 * @file ccu_loop.h
 * @brief CCU 循环 loop 与循环组 loop_group 的声明。
 */

#ifndef CCU_LOOP_H
#define CCU_LOOP_H

#include <cstdint>
#include <memory>
#include <vector>

#include "ccu/ccu_api/ccu_types.h"
#include "ccu/ccu_api/ccu_types_detail.h"

namespace asc {
namespace ccu {

class variable;
class func;

class loop {
public:
    loop(variable& loop_cfg, const func& func);

    loop(const ccu_loop_config& loop_cfg, const func& func);

    // 版本化 cfg 构造：header 由封装统一盖版本头，用户无需关心。
    loop(const ccu_loop_cfg& loop_cfg, const func& func);

    // 0.5rtt 专用（V2）：三变量构造，iter_num 与 addr_offset 由调用方持有。
    loop(variable& iter_num, variable& addr_offset, const func& func);

    ccu_loop handle() const { return handle_; }

    bool is_var_based() const { return mode_ == mode::var_based; }

private:
    friend class loop_group;

    enum class mode {
        config_based,
        var_based,
        var_based_v2,
    };

    mode get_mode() const { return mode_; }

    variable* loop_param_var() const { return loop_param_var_; }

    variable* iter_num_var() const { return iter_num_var_; }

    variable* addr_offset_var() const { return addr_offset_var_; }

    variable* ctx_id_var() const { return ctx_id_var_.get(); }

    const ccu_loop_cfg* config() const { return &cfg_; }

    void compose_loop_body(const func& func);

    ccu_loop handle_{0};
    mode mode_{mode::config_based};
    // loop_param_var_/iter_num_var_/addr_offset_var_ 为借用指针，指向调用方持有的 variable，生命周期由调用方
    // 保证，loop 不拥有；ctx_id_var_ 由 loop 内部创建，故用 shared_ptr 拥有其生命周期。
    variable* loop_param_var_{nullptr};
    variable* iter_num_var_{nullptr};
    variable* addr_offset_var_{nullptr};
    std::shared_ptr<variable> ctx_id_var_{nullptr};
    ccu_loop_cfg cfg_{};
};

class loop_group {
public:
    loop_group(variable& parallel_cfg, variable& offset_cfg, uint32_t max_loop_num, const std::vector<loop>& loops);

    // 0.5rtt 专用（V2）：三变量构造，var_offset_cfg 为 XN 变量偏移配置。
    loop_group(
        variable& parallel_cfg_v2, variable& offset_cfg_v2, variable& var_offset_cfg, uint32_t max_loop_num,
        const std::vector<loop>& loops);

    loop_group(const ccu_loop_group_config& loop_group_cfg, uint32_t max_loop_num, const std::vector<loop>& loops);

    // 版本化 cfg 构造：header 由封装统一盖版本头，用户无需关心。
    loop_group(const ccu_loop_group_cfg& loop_group_cfg, uint32_t max_loop_num, const std::vector<loop>& loops);

    ccu_loop_group handle() const { return handle_; }

private:
    static ccu_loop_group_cfg to_cfg(const ccu_loop_group_config& config);

    void add_loops(const std::vector<loop>& loops);

    ccu_loop_group handle_{0};
};

} // namespace ccu
} // namespace asc

#endif // CCU_LOOP_H
