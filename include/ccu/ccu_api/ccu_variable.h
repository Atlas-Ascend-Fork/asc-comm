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
 * @file ccu_variable.h
 * @brief CCU 变量类型 variable 的声明。
 */

#ifndef CCU_VARIABLE_H
#define CCU_VARIABLE_H

#include <cstdint>
#include <type_traits>

#include "ccu/ccu_api/ccu_types.h"
#include "ccu/ccu_api/ccu_utils.h"

namespace asc {
namespace ccu {

class variable;
class local_addr;
class remote_addr;
template <typename u>
class array;
template <typename t>
t get_res_by_channel(ChannelHandle channel, uint32_t index);

struct cond_expr {
    ccu_variable_handle var_handle{0};
    ccu_variable_handle rhs_var_handle{0};
    uint64_t imm{0};
    ccu_condition_type cond{ccu_condition_eq};
    bool is_var_compare{false};
};

// 运算符面说明：CcuV1 微码通路仅支持赋值、加法与 eq/ne 条件比较；
// sub/mul/位逻辑/移位及立即数算术随 CcuV2 数据面一并移除。
class variable final {
public:
    variable();

    explicit variable(ccu_variable_handle var_handle, uint32_t index = 0);

    variable(const variable& other) { this->handle = other.handle; }

    variable(variable&& other) noexcept { this->handle = other.handle; }

    void operator=(const variable& other) const;

    void operator=(variable&& other) { this->handle = other.handle; }

    void operator=(uint64_t immediate) const;

    void operator=(detail::ccu_arithmetic_operator<variable, variable> op) const;

    void operator+=(const variable& other) const;

    detail::ccu_arithmetic_operator<variable, variable> operator+(const variable& that) const
    {
        return detail::ccu_arithmetic_operator<variable, variable>(
            *this, that, detail::ccu_arithmetic_operator_type::addition);
    }

    cond_expr operator==(uint64_t immediate) const { return cond_expr{handle, 0, immediate, ccu_condition_eq, false}; }

    cond_expr operator!=(uint64_t immediate) const { return cond_expr{handle, 0, immediate, ccu_condition_ne, false}; }

    cond_expr operator==(const variable& other) const
    {
        return cond_expr{handle, other.handle, 0, ccu_condition_eq, true};
    }

    cond_expr operator!=(const variable& other) const
    {
        return cond_expr{handle, other.handle, 0, ccu_condition_ne, true};
    }

    ccu_variable_handle handle{0};

private:
    explicit variable(detail::no_alloc_tag) {}
    template <typename u>
    friend class array;
    friend class local_addr;
    friend class remote_addr;
    template <typename t>
    friend t get_res_by_channel(ChannelHandle channel, uint32_t index);
};

} // namespace ccu
} // namespace asc

template <>
inline void asc::ccu::detail::ccu_arithmetic_operator<asc::ccu::variable, asc::ccu::variable>::check() const
{}

#endif // CCU_VARIABLE_H
