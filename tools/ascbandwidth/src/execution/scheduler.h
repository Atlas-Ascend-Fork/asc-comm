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
#include "plan.h"

namespace abw {
struct Step {
    size_t offset; // Original index in the immutable plan vector.
    bool retainComm;
    bool reserveTsWarmup;
};

// Only the execution order changes. The CLI publishes results by original offset.
class Scheduler {
public:
    Scheduler(const std::vector<Plan>& plans, bool reuse, bool reorder);
    const Step& operator[](size_t position) const { return steps_.at(position); }

private:
    std::vector<Step> steps_;
};
} // namespace abw
