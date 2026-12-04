# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

"""Shared inlier rule for communication and complete CCU probe samples."""

from decimal import Decimal
import math

POLICY = "median_5x_min5_v1"


def summarize(values):
    values = list(values)
    if any(
        isinstance(value, bool) or not isinstance(value, (int, float, Decimal))
        for value in values
    ):
        raise ValueError("timing samples must be numeric")
    numbers = [Decimal(str(value)) for value in values]
    if any(not value.is_finite() for value in numbers):
        raise ValueError("timing samples must be finite")
    count = len(numbers)
    if not count:
        return dict(
            policy=POLICY,
            sample_count=0,
            retained_count=0,
            excluded_count=0,
            raw_mean_us=None,
            mean_us=None,
            median_us=None,
            threshold_us=None,
            retained_indices=[],
            reason="no_samples",
        )
    ordered = sorted(numbers)
    middle = count // 2
    median = (
        ordered[middle] if count % 2 else (ordered[middle - 1] + ordered[middle]) / 2
    )
    enabled = count >= 5 and median > 0
    indices = [
        index
        for index, value in enumerate(numbers)
        if not enabled or value <= median * 5
    ]
    raw = sum(numbers) / count
    mean = (
        raw
        if len(indices) == count
        else sum(numbers[index] for index in indices) / len(indices)
    )
    if not math.isfinite(float(mean)) or not math.isfinite(float(raw)):
        raise ValueError("timing mean is not finite")
    threshold = float(median * 5) if enabled else None
    return dict(
        policy=POLICY,
        sample_count=count,
        retained_count=len(indices),
        excluded_count=count - len(indices),
        raw_mean_us=float(raw),
        mean_us=float(mean),
        median_us=float(median),
        threshold_us=threshold
        if threshold is None or math.isfinite(threshold)
        else None,
        retained_indices=indices,
        reason="fewer_than_five"
        if count < 5
        else "nonpositive_median"
        if median <= 0
        else "median_5x",
    )
