/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#include "kernels_aiv.h"
#include <initializer_list>

using namespace abw::aiv;

constexpr bool checkCapacity()
{
    for (auto method : {Method::ImmediateTail, Method::Deferred, Method::Batch}) {
        if (!fitsQueue(method, Operation::Write, 8, 16, 8, 1) || fitsQueue(method, Operation::Write, 8, 16, 7, 1) ||
            fitsQueue(method, Operation::Write, 8, 16, 8, 0))
            return false;
    }
    for (auto method : {Method::Immediate, Method::WorkQueue, Method::DeferredQueue}) {
        if (!fitsQueue(method, Operation::Read, 8, 16, 8, 8) || fitsQueue(method, Operation::Read, 8, 16, 8, 7) ||
            !fitsQueue(method, Operation::Read, 8, 3, 3, 3))
            return false;
    }
    return true;
}
static_assert(checkCapacity());
static_assert(fitsQueue(Method::Immediate, Operation::Request, 1, 1, 2, 1));
static_assert(!fitsQueue(Method::Immediate, Operation::Request, 1, 1, 1, 1));
static_assert(fitsQueue(Method::Immediate, Operation::Reply, 1, 1, 1, 1));
static_assert(!fitsQueue(Method::Immediate, Operation::Reply, 1, 1, 1, 0));
static_assert(!fitsQueue(Method::Batch, Operation::Read, 0, 1, 1, 1));
static_assert(!fitsQueue(Method::Batch, Operation::Read, MaxDepth + 1, 1, 1, 1));
