/*
 * Copyright (c) 2026 Huawei Technologies Co., Ltd.
 * This program is free software, you can redistribute it and/or modify it under the terms and conditions of
 * CANN Open Software License Agreement Version 2.0 (the "License").
 * Please refer to the License for details. You may not use this file except in compliance with the License.
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
 * See LICENSE in the root of the software repository for the full text of the License.
 */

#ifndef ASCCOMM_API_BENCH_INLIER_STATISTICS_H
#define ASCCOMM_API_BENCH_INLIER_STATISTICS_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace hccl_api_test {
struct InlierStatistics {
    size_t sample_count = 0;
    double raw_mean = 0;
    double mean = 0;
    double median = 0;
    std::vector<size_t> retained_indices;
};

// Keep the original mean unless at least five samples have a positive median.
inline InlierStatistics SummarizeInliers(const std::vector<double>& values)
{
    InlierStatistics result;
    result.sample_count = values.size();
    if (values.empty())
        return result;
    double total = 0;
    for (double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument("non-finite timing sample");
        total += value;
    }
    result.raw_mean = total / values.size();
    auto sorted = values;
    std::sort(sorted.begin(), sorted.end());
    const size_t middle = sorted.size() / 2;
    result.median = sorted.size() % 2 ? sorted[middle] : sorted[middle - 1] / 2 + sorted[middle] / 2;
    const bool filter = values.size() >= 5 && result.median > 0;
    total = 0;
    for (size_t index = 0; index < values.size(); ++index) {
        if (!filter || values[index] <= result.median * 5) {
            result.retained_indices.push_back(index);
            total += values[index];
        }
    }
    result.mean =
        result.retained_indices.size() == values.size() ? result.raw_mean : total / result.retained_indices.size();
    return result;
}

struct BenchTimingStatistics {
    bool wait_based = false;
    InlierStatistics communication;
    double event_mean = 0;
    double framework_mean = 0;
    double bandwidth_gbps = 0;
};
} // namespace hccl_api_test
#endif
