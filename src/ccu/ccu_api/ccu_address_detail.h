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
 * @file ccu_address_detail.h
 * @brief address 相关的算子 check() 显式特化。
 */

#ifndef CCU_ADDRESS_DETAIL_H
#define CCU_ADDRESS_DETAIL_H

#include "ccu/ccu_api/ccu_utils.h"
#include "ccu/ccu_api/ccu_address.h"

template <>
inline void asc::ccu::detail::ccu_arithmetic_operator<asc::ccu::address, asc::ccu::address>::check() const
{}

template <>
inline void asc::ccu::detail::ccu_arithmetic_operator<asc::ccu::address, asc::ccu::variable>::check() const
{}

template <>
inline void asc::ccu::detail::ccu_arithmetic_operator<asc::ccu::variable, asc::ccu::address>::check() const
{}

template <>
inline void asc::ccu::detail::ccu_arithmetic_operator<asc::ccu::address, uint16_t>::check() const
{}

#endif // CCU_ADDRESS_DETAIL_H
