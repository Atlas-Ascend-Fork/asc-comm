/**
 * Copyright (c) 2026 ascbandwidth contributors.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */
#pragma once
#include "result.h"
#include "scheduler.h"
#include <memory>

namespace abw {
// The immutable plan list outlives the runner and is inherited by its children.
class Runner {
public:
    explicit Runner(const std::vector<Plan>& plans, bool reuse = true, bool reorder = true, bool parallelInit = true);
    ~Runner();
    size_t offset(size_t position) const { return schedule_[position].offset; }
    Result execute(size_t position);

private:
    struct Workers;
    const std::vector<Plan>& plans_;
    Scheduler schedule_;
    bool parallelInit_;
    size_t next_ = 0;
    std::unique_ptr<Workers> workers_;
};
} // namespace abw
