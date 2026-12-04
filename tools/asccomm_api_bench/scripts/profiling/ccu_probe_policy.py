# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

"""One CCU probe-quality rule for recollection, audit and presentation."""

import math

from .ccu_core import API_PROBE_COLUMNS

POLICY = "coverage_50_or_25_min10_v1"
NORMAL_COMPLETE_PCT = 50
MIN_COMPLETE_PCT = 25
MIN_LOW_COVERAGE_SAMPLES = 10
PROBE_FIELDS = tuple(field for field, _ in API_PROBE_COLUMNS)


def assess(metrics, coverage):
    """Grade raw complete-window counts; a small fully sampled job is valid."""
    complete = coverage.get("complete_samples")
    expected = coverage.get("expected_samples")
    if not (
        type(complete) is int
        and type(expected) is int
        and 0 <= complete <= expected
        and expected > 0
    ):
        raise ValueError("invalid CCU probe complete/expected sample counts")
    valid = complete > 0 and all(
        type(metrics.get(field)) in (int, float)
        and math.isfinite(metrics[field])
        and metrics[field] >= 0
        for field in PROBE_FIELDS
    )
    normal = valid and complete * 100 >= expected * NORMAL_COMPLETE_PCT
    low = (
        valid
        and complete * 100 >= expected * MIN_COMPLETE_PCT
        and complete >= MIN_LOW_COVERAGE_SAMPLES
    )
    return dict(
        policy=POLICY,
        classification="normal" if normal else "low_coverage" if low else "unavailable",
        complete_samples=complete,
        expected_samples=expected,
        complete_pct=100 * complete / expected,
        stages_valid=valid,
        accepted=normal or low,
        needs_retry=not (normal or low),
        legacy_would_retry=not normal,
        reason="normal_coverage"
        if normal
        else "accepted_low_coverage"
        if low
        else "no_complete_samples"
        if complete == 0
        else "invalid_five_stage_metrics"
        if not valid
        else "below_coverage_or_sample_minimum",
    )
