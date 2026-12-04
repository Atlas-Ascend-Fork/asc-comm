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
 * @file ccu_func_detail.h
 * @brief CCU 函数对象 func 的内部 lambda 形参推导与展开 helper。
 */

#ifndef CCU_FUNC_DETAIL_H
#define CCU_FUNC_DETAIL_H

#include <cstddef>
#include <functional>
#include <tuple>
#include <type_traits>
#include <utility>

#include "ccu/ccu_api/ccu_types.h"
#include "ccu/ccu_api/ccu_variable.h"

namespace asc {
namespace ccu {

namespace internal {

template <typename t>
struct functor_traits : functor_traits<decltype(&t::operator())> {};

template <typename C, typename R, typename... A>
struct functor_traits<R (C::*)(A...) const> {
    static constexpr std::size_t arity = sizeof...(A);
    using return_t = R;
    template <std::size_t I>
    struct Arg {
        using type = typename std::tuple_element<I, std::tuple<A...>>::type;
    };
};

template <typename C, typename R, typename... A>
struct functor_traits<R (C::*)(A...)> {
    static constexpr std::size_t arity = sizeof...(A);
    using return_t = R;
};

// ---- 把 lambda 包装成 std::function<void(variable*)>，按 N 展开 ----
template <typename Lambda, std::size_t... Is>
inline std::function<void(variable*)> make_body_impl(Lambda body, std::index_sequence<Is...>)
{
    return [body](variable* formals) { body(formals[Is]...); };
}

template <typename Lambda, std::size_t N>
inline std::function<void(variable*)> make_body(Lambda body)
{
    return make_body_impl(body, std::make_index_sequence<N>{});
}

} // namespace internal

namespace detail {

// func_block / func_call 的构建入口，实现在库内；头文件不暴露数据面内部声明。
ccu_result asc_ccu_func_block_lookup(const void* key, uint64_t* handle);
ccu_result asc_ccu_func_block_begin(const void* key, uint64_t* handle);
ccu_result asc_ccu_func_block_end(uint64_t handle);
ccu_result asc_ccu_func_define_in_arg(uint64_t handle, ccu_variable_handle var);
ccu_result asc_ccu_variable_alloc_handle(ccu_variable_handle* handle);
ccu_result asc_ccu_func_call(uint64_t handle, const ccu_variable_handle* actuals, uint32_t arg_num);

} // namespace detail

} // namespace ccu
} // namespace asc

#endif // CCU_FUNC_DETAIL_H
