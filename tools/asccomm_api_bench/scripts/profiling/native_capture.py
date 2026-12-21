# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

"""Bind native submission facts to one collector, never by call order or time."""

import copy
from decimal import Decimal
import math
from pathlib import Path

from . import api_core as api
from . import inlier_statistics


def require(condition, message):
    if not condition:
        raise ValueError(message)


def uint(value, field):
    require(type(value) is int and value >= 0, field + " must be uint")
    return value


def collector(profiling_root, manifest):
    """Find a collector from process/device metadata, not a PROF name pattern."""
    matches = []
    for metadata in sorted(profiling_root.rglob("host/info.json")):
        profile = metadata.parent.parent
        require(
            profiling_root in profile.resolve().parents,
            "native PROF metadata escapes collected profiling directory",
        )
        pid, _ = api.raw_profile_process_info(profile)
        if pid != manifest["backend_pid"]:
            continue
        _, device = api.raw_profile_device_dir(profile)
        matches.append((profile, device))
    require(
        len(matches) == 1,
        "native capture requires exactly one single-device PROF matching collector PID; found "
        + str(len(matches)),
    )
    return matches[0]


def as_index(capture, profiling_root, manifest):
    """Bind raw submissions and the bench column to one collector; validate before reporting."""
    require(
        capture.get("kind") == "native_profile_capture",
        "native capture kind is invalid",
    )
    require(
        capture.get("measurement_mode") in {"full", "comm_only"},
        "native profiling requires full or comm_only measurement mode",
    )
    require(
        uint(capture.get("logical_device"), "capture.logical_device")
        == manifest["logical_device"],
        "native capture logical device differs from rank manifest",
    )
    engine = capture.get("engine")
    if engine != "aicpu_ts":
        require(
            capture["measurement_mode"] == "full",
            "native CCU profiling requires full measurement mode",
        )
        require(
            isinstance(capture.get("soc_name"), str)
            and capture["soc_name"].startswith(("Ascend950", "Ascend960"))
            and type(capture.get("cycles_per_us")) in {int, float}
            and capture["cycles_per_us"] == 1000,
            "native CCU Wait clock requires Ascend950/Ascend960 and cycles_per_us=1000",
        )
    index = copy.deepcopy(capture)
    per_entry = capture.get("schema_version") == 2
    require(
        capture.get("schema_version") in {1, 2}
        and (
            not per_entry
            or capture.get("collection_scope") == "entry"
            and engine != "aicpu_ts"
        ),
        "native capture has an unsupported collection schema/scope",
    )
    require(isinstance(index.get("entries"), list), "capture.entries must be an array")
    profiles, devices, identities = [], set(), set()
    shared_collector = None if per_entry else collector(profiling_root, manifest)
    for entry in index["entries"]:
        if per_entry:
            relative = entry.get("collector_root")
            require(
                isinstance(relative, str)
                and relative
                and not Path(relative).is_absolute()
                and ".." not in Path(relative).parts,
                "entry has an unsafe collector root",
            )
            scope = profiling_root / relative
            require(
                profiling_root.resolve() in scope.resolve().parents,
                "entry collector root escapes profiling directory",
            )
            try:
                profile, device = collector(scope, manifest)
            except (OSError, ValueError, api.AnalysisError) as error:
                # One missing session must not invalidate other points from
                # the same long-lived rank process.
                entry["collector_error"] = str(error)
                entry["samples"] = []
                continue
            require(
                profile.resolve() not in identities,
                "multiple entries reuse one collector",
            )
            identities.add(profile.resolve())
        else:
            profile, device = shared_collector
        profile_name = str(profile.relative_to(profiling_root))
        if profile_name not in profiles:
            profiles.append(profile_name)
        devices.add(device)
        entry["collector_profile"] = profile_name
        submissions = entry.pop("submissions", None)
        require(isinstance(submissions, list), "entry.submissions must be an array")
        entry["samples"] = [
            {
                "phase": submission.get("phase"),
                "iteration": submission.get("iteration"),
                "profile": profile_name,
                "selector": {
                    "stream_id": submission.get("stream_id"),
                    "task_id": submission.get("task_id"),
                },
                "native_submission": submission,
            }
            for submission in submissions
        ]
    require(
        len(devices) == 1,
        "native collectors must identify one consistent physical device",
    )
    index["collector_device_id"] = next(iter(devices))
    index["collector_profiles"] = profiles
    if len(profiles) == 1:
        index["collector_profile"] = profiles[0]
    return index


def wait_duration_ns(submission):
    """Read the legacy duration, or a previously archived raw-cycle report."""
    if "wait_duration_ns" in submission:
        require(
            "wait_begin_cycle" not in submission and "wait_end_cycle" not in submission,
            "native CCU Wait report mixes duration and raw-cycle layouts",
        )
        duration = uint(submission["wait_duration_ns"], "wait_duration_ns")
        require(duration > 0, "native CCU Wait duration must be positive")
        return duration
    begin = uint(submission.get("wait_begin_cycle"), "wait_begin_cycle")
    end = uint(submission.get("wait_end_cycle"), "wait_end_cycle")
    require(end > begin, "native CCU Wait interval must be positive and ordered")
    # Archived captures require the same validated 1 ns/cycle clock below.
    return end - begin


def validate_submission(submission, engine, cycles_per_us=None):
    require(isinstance(submission, dict), "native submission must be an object")
    phase = submission.get("phase")
    require(phase in {"warmup", "measured"}, "unknown native submission phase")
    iteration = uint(submission.get("iteration"), "submission.iteration")
    require(phase != "measured" or iteration > 0, "measured iteration starts at one")
    for field in ("stream_id", "task_id"):
        uint(submission.get(field), "submission." + field)
    require(
        type(submission.get("wait_report_present")) is bool,
        "native submission requires explicit wait_report_present",
    )
    if phase == "measured":
        event = submission.get("acl_event_us")
        require(
            type(event) in {int, float} and math.isfinite(event) and event > 0,
            "native measured submission has no positive ACL Event interval",
        )
        if engine != "aicpu_ts":
            require(submission["wait_report_present"], "native CCU Wait report missing")
            require(
                cycles_per_us == 1000,
                "native CCU submission has no validated cycle conversion",
            )
            duration = wait_duration_ns(submission)
            require(
                Decimal(str(event)) * Decimal(1000) >= duration,
                "native CCU Event-minus-Wait interval is negative",
            )


def wait_and_framework(entry, cycles_per_us, statistics=None):
    """Use the bench's inlier mean; validate its paired Event/Wait against raw facts.

    Older captures have no bench column. Reanalysis applies the identical rule
    to their recorded samples, retaining raw facts and using one common mask.
    """
    measured = [
        value["native_submission"]
        for value in entry["samples"]
        if value["phase"] == "measured"
    ]
    require(
        measured and len(measured) == entry["iterations"],
        "native CCU measured coverage missing",
    )
    waits, events = [], []
    for submission in measured:
        validate_submission(submission, "ccu_sched", cycles_per_us)
        waits.append(Decimal(wait_duration_ns(submission)) / Decimal(1000))
        events.append(Decimal(str(submission["acl_event_us"])))
    summary = inlier_statistics.summarize(waits)
    indices = summary["retained_indices"]
    event_mean = float(sum(events[index] for index in indices) / len(indices))
    framework_mean = float(
        sum(events[index] - waits[index] for index in indices) / len(indices)
    )
    communication = summary["mean_us"]
    bench = entry.get("bench_statistics")
    source = "archived_raw_wait_inlier_mean"
    if bench is not None:
        require(
            isinstance(bench, dict)
            and bench.get("policy") == inlier_statistics.POLICY
            and bench.get("wait_based") is True,
            "invalid bench inlier statistics policy",
        )
        require(
            type(bench.get("sample_count")) is int
            and bench["sample_count"] == len(measured)
            and isinstance(bench.get("retained_indices"), list)
            and all(type(index) is int for index in bench["retained_indices"])
            and bench["retained_indices"] == indices,
            "bench inlier sample selection differs from raw Wait",
        )
        for field, expected in (
            ("raw_mean_us", summary["raw_mean_us"]),
            ("median_us", summary["median_us"]),
            ("inlier_mean_us", communication),
            ("event_mean_us", event_mean),
            ("framework_mean_us", framework_mean),
        ):
            value = bench.get(field)
            require(
                type(value) in (int, float)
                and math.isfinite(value)
                and math.isclose(value, expected, rel_tol=1e-9, abs_tol=1e-9),
                "bench inlier value differs from raw intervals: " + field,
            )
        # The structured value is the same double printed in the bench's
        # 内点均值 column; avoid reintroducing its two-decimal display rounding.
        communication = bench["inlier_mean_us"]
        framework_mean = bench["framework_mean_us"]
        source = "bench_inlier_mean"
    if statistics is not None:
        statistics.update(
            api_comm_us=dict(summary, source=source, sample_scope="rank0_iteration"),
            paired_event_mean_us=event_mean,
            paired_framework_mean_us=framework_mean,
            raw_event_mean_us=float(sum(events) / len(events)),
            raw_framework_mean_us=float(
                sum(event - wait for event, wait in zip(events, waits)) / len(events)
            ),
        )
        statistics["api_framework_us"] = dict(
            policy=inlier_statistics.POLICY,
            sample_count=len(measured),
            retained_count=len(indices),
            excluded_count=len(measured) - len(indices),
            retained_indices=indices,
            raw_mean_us=statistics["raw_framework_mean_us"],
            mean_us=framework_mean,
            selection_metric="api_comm_us",
            source="paired_event_minus_wait",
            sample_scope="rank0_iteration",
        )
    return communication, framework_mean
