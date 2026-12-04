#!/usr/bin/env python3
# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

"""CCU extraction from hccl_api_test 138ac18b6c496ca3faebab0fa8e8038757ec19a7."""

from __future__ import annotations
import os
import re
import shutil
from bisect import bisect_right
from decimal import Decimal, InvalidOperation
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Mapping, Sequence

from . import api_core as common
from . import ccu_probe_markers as markers


# Owner/window isolation follows hccl_api_test PR46 (c01cbef).
# Pair probes within each mission, then merge complete missions per window.
API_PROBE_COLUMNS = (
    ("api_algorithm_us", "api纯算法耗时(us)"),
    ("api_kfc_head_us", "api KFC head耗时(us)"),
    ("api_kfc_load_us", "api KFC 参数加载及判定耗时(us)"),
    ("api_kfc_signal_us", "api KFC 完成信号段耗时(us)"),
    ("api_kfc_tail_us", "api KFC 队列收尾耗时(us)"),
)
API_PROBE_COVERAGE_HEADERS = (
    "api探针完整样本数(卡×轮)",
    "api探针预期样本数(卡×轮)",
    "api探针完整率(%)",
)
API_PROBE_COVERAGE_FIELDS = (
    "api_probe_complete_samples",
    "api_probe_expected_samples",
    "api_probe_complete_pct",
)

_common_should_retain = common.should_retain_complete_event

CCU_TEXT_RE = re.compile(
    r"(?:CCU|Ccu|ccu)(?=[A-Z0-9_\-\s]|mission\b|task\b|kernel\b|$)"
)


LOOPGROUP_RE = re.compile(r"^LoopGroup$", re.I)


FUSION_TEXT_RE = re.compile(r"fusion", re.I)


HOST_API_EVENT_RE = re.compile(r"^AscendCL@")


CUSTOM_KERNEL_RE = re.compile(
    r"^(AllGather|AllReduce|ReduceScatter|AlltoAllvWrite|AllToAllV|AllToAll)"
    r"CustomV\d+.*$",
    re.I,
)

WRITE_BENCH_KERNEL_RE = re.compile(
    r"^(?:AllToAllVWriteBench(?:Kernel)?|all_to_all_v_write_bench(?:Kernel)?)$", re.I
)

# Native benchmark package names are exact operator identities.  In particular,
# AllToAllV must not be accepted as AllToAll by a prefix comparison.
NATIVE_BENCH_NAMES = {
    "AllReduce": ("AllReduceCcuBench", "all_reduce_ccu_bench"),
    "AllGather": ("AllGatherCcuBench", "all_gather_ccu_bench"),
    "ReduceScatter": ("ReduceScatterCcuBench", "reduce_scatter_ccu_bench"),
    "AllToAll": ("AllToAllCcuBench", "all_to_all_ccu_bench"),
    "AllToAllV": ("AllToAllVCcuBench", "all_to_all_v_ccu_bench"),
}


def native_bench_operator(name: str) -> str | None:
    # The legacy CustomV* matcher covers both op and opKernel spellings.
    # Apply the same device-kernel suffix rule to the isolated package names.
    normalized = name.lower()
    if normalized.endswith("kernel"):
        normalized = normalized[: -len("kernel")]
    for operator, names in NATIVE_BENCH_NAMES.items():
        if normalized in {item.lower() for item in names}:
            return operator
    return None


CUSTOM_KERNEL_TEXT_RE = re.compile(
    r"(?:all[_\s-]?gather|all[_\s-]?reduce|reduce[_\s-]?scatter|"
    r"all[_\s-]?to[_\s-]?all[_\s-]?v?(?:[_\s-]?write)?)"
    r"[_\s-]*custom[_\s-]*v?\d+",
    re.I,
)


MC2_CCU_CLIENT_RE = re.compile(
    r"^mc2_(?:all_gather|all_reduce|reduce_scatter|all_to_all_v_write|all_to_all_v|all_to_all)_client$",
    re.I,
)


API_PRINT_HEADER_RE = re.compile(
    r"=+\s*API\s+(?P<dtype>[A-Za-z0-9_]+)\s*=+",
    re.IGNORECASE,
)


API_PRINT_DIRECT_HEADER_RE = re.compile(
    r"=+\s*mc2_ccu_direct\s+\S+\s+(?P<dtype>[A-Za-z0-9_]+)\s+range=",
    re.IGNORECASE,
)


API_PRINT_OPERATOR_RE = re.compile(
    r"=+\s*(?P<operator>"
    r"AllGather|AllReduce|ReduceScatter|AlltoAllvWrite|AllToAllV|AllToAll"
    r")\s*=+",
    re.IGNORECASE,
)


API_PRINT_DIRECT_OPERATOR_RE = re.compile(
    r"mc2_ccu_direct_bench\s+\((?P<operator>"
    r"AllGather|AllReduce|ReduceScatter|AlltoAllvWrite|AllToAllV|AllToAll"
    r"),\s*direct launch\)",
    re.IGNORECASE,
)


API_PRINT_RESULT_RE = re.compile(
    r"^\s*(?P<size>\d+)\s*\|\s*"
    r"(?P<mean_time>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<p50>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<p95>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<spread>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<bandwidth>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<result>[A-Za-z]+)\s*$"
)


API_PRINT_FRAMEWORK_RESULT_RE = re.compile(
    r"^\s*(?P<size>\d+)\s*\|\s*"
    r"(?P<mean_time>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<p50>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<p95>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<spread>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<framework>[-+]?[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<bandwidth>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<result>[A-Za-z]+)\s*$"
)


def has_custom_kernel_text(text: str) -> bool:
    """Return whether profiler text identifies one of this suite's custom ops."""
    return CUSTOM_KERNEL_TEXT_RE.search(text) is not None


def has_mc2_ccu_client_text(text: str) -> bool:
    """Identify the direct benchmark's AIV client kernel."""
    return MC2_CCU_CLIENT_RE.search(text) is not None


def has_exported_timeline(profile_root: Path) -> bool:
    return any(profile_root.glob("mindstudio_profiler_output/msprof_*.json")) or any(
        profile_root.glob("device_*/mindstudio_profiler_output/msprof_*.json")
    )


def resolve_msprof() -> str | None:
    configured = os.environ.get("MSPROF_BIN", "").strip()
    if configured:
        path = Path(configured).expanduser()
        if path.is_file() and os.access(path, os.X_OK):
            return str(path.resolve())
        raise common.AnalysisError(
            f"MSPROF_BIN is not an executable file: {configured}"
        )
    discovered = shutil.which("msprof")
    if discovered:
        return discovered
    ascend_home = os.environ.get("ASCEND_HOME_PATH", "").strip()
    if ascend_home:
        candidate = Path(ascend_home) / "tools" / "profiler" / "bin" / "msprof"
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return str(candidate)
    return None


def raw_text(raw: Mapping[str, Any]) -> str:
    parts = [str(raw.get("name", "")), str(raw.get("cat", ""))]
    args = raw.get("args")
    if isinstance(args, Mapping):
        parts.extend(str(value) for value in args.values())
    return " ".join(parts)


def should_retain_ccu_event(raw: Mapping[str, Any]) -> bool:
    text = raw_text(raw)
    name = str(raw.get("name", ""))
    args = raw.get("args")
    return bool(
        _common_should_retain(raw)
        or CUSTOM_KERNEL_RE.fullmatch(name)
        or WRITE_BENCH_KERNEL_RE.fullmatch(name)
        or native_bench_operator(name)
        or MC2_CCU_CLIENT_RE.fullmatch(name)
        or has_custom_kernel_text(text)
        or has_mc2_ccu_client_text(text)
        or CCU_TEXT_RE.search(text)
        or FUSION_TEXT_RE.search(text)
        or LOOPGROUP_RE.fullmatch(name)
        or (
            name == "Wait"
            and isinstance(args, Mapping)
            and "Notify Instruction ID" in args
        )
    )


def is_api_launcher(trace: Any, event: Any, operator: str) -> bool:
    """Identify the device-side custom or direct client kernel."""
    if HOST_API_EVENT_RE.match(event.name):
        return False
    return bool(
        CUSTOM_KERNEL_RE.fullmatch(event.name)
        or WRITE_BENCH_KERNEL_RE.fullmatch(event.name)
        or native_bench_operator(event.name)
        or MC2_CCU_CLIENT_RE.fullmatch(event.name)
    )


def overlap(left: Any, right: Any) -> Decimal:
    return max(Decimal(0), min(left.end, right.end) - max(left.start, right.start))


def deduplicate_launchers(candidates: Sequence[Any]) -> list[Any]:
    """Keep the widest event when Fusion and its AI Core child overlap."""
    retained: list[Any] = []
    for candidate in sorted(
        candidates,
        key=lambda event: (-event.duration, event.start, event.end),
    ):
        if any(
            overlap(candidate, existing)
            >= min(candidate.duration, existing.duration) * Decimal("0.9")
            for existing in retained
        ):
            continue
        retained.append(candidate)
    return sorted(retained, key=lambda event: (event.start, event.end))


def loopgroup_events_in_launcher(trace: Any, launcher: Any) -> list[Any]:
    """Return device-side LoopGroup hardware events inside a launcher window."""
    return sorted(
        (
            event
            for event in common.events_in_window(trace, launcher.start, launcher.end)
            if event.end <= launcher.end and LOOPGROUP_RE.fullmatch(event.name)
        ),
        key=lambda event: (event.start, event.end),
    )


def wall_clock_start(_profile: Any, start: Decimal) -> Decimal:
    """Return the start on msprof's already normalized trace timebase.
    ``raw_device_time_to_epoch_offset_us`` is for raw AICPU/STARS device
    counters.  Applying it to an exported ``msprof_*.json`` timestamp shifts
    each rank by its collection-time offset and creates multi-second false
    start skew.  CCU parses exported timelines only, so use ``ts`` directly.
    """
    return start


def printed_result_rows(text):
    """Read named bench columns; never mistake an inlier column for p50/framework."""
    columns = None
    for number, line in enumerate(text.splitlines()):
        cells = [cell.strip() for cell in line.split("|")]
        if cells[0] == "data_size(Bytes)":
            required = (
                "data_size(Bytes)",
                "mean_time(us)",
                "alg_bandwidth(GB/s)",
                "check_result",
            )
            missing = [field for field in required if field not in cells]
            if missing:
                raise ValueError(
                    f"bench result header at line {number + 1} is missing required columns: "
                    + ", ".join(missing)
                )
            if len(set(cells)) != len(cells):
                raise ValueError(
                    f"bench result header at line {number + 1} contains duplicate columns"
                )
            columns = cells
            continue
        if columns is not None and cells[0].isdigit():
            if len(cells) != len(columns):
                raise ValueError(
                    f"bench result column count differs from header at line {number + 1}"
                )
            values = dict(zip(columns, cells))
            row = dict(
                size=cells[0],
                mean_time=values["mean_time(us)"],
                bandwidth=values["alg_bandwidth(GB/s)"],
                result=values["check_result"],
            )
            if "api_framework_time(us)" in values:
                row["framework"] = values["api_framework_time(us)"]
            inlier = next(
                (
                    field
                    for field in ("内点均值(us)", "inlier_mean_time(us)")
                    if field in values
                ),
                None,
            )
            if inlier is not None:
                if not values[inlier]:
                    raise ValueError("bench inlier mean is missing")
                row["inlier_mean"] = values[inlier]
            for field, value in row.items():
                if field == "result":
                    continue
                try:
                    finite = Decimal(value).is_finite()
                except InvalidOperation as exc:
                    raise ValueError(
                        "bench result contains a nonnumeric value"
                    ) from exc
                if not finite:
                    raise ValueError("bench result contains a non-finite value")
            yield number, row
        elif columns is None:
            match = API_PRINT_FRAMEWORK_RESULT_RE.search(
                line
            ) or API_PRINT_RESULT_RE.search(line)
            if match is not None:
                yield number, match.groupdict()


def parse_api_print_results(
    root: Path,
) -> dict[tuple[str, str, int], tuple[float, float, float | None]]:
    """Parse printed API benchmark results from ``prof_api.txt``.
    Returns a dict mapping ``(operator, dtype, data_size)`` to
    ``(mean_time_us, alg_bandwidth_gbps, api_framework_time_us)``.  When the
    ``内点均值(us)`` takes precedence over the raw ``mean_time(us)``. When the
    printed row carries the ``api_framework_time(us)`` column, ``mean_time_us``
    is the kernel-measured ``hccl.Wait`` duration (the new API communication
    time) and ``api_framework_time_us`` is the original ACL-Event time minus
    that Wait-based time.  Legacy seven-column rows keep ACL-Event timing and
    report ``api_framework_time_us`` as ``None``.
    """
    prof_api_path = root / "prof_api.txt"
    if not prof_api_path.is_file():
        return {}
    results: dict[tuple[str, str, int], tuple[float, float, float | None]] = {}
    current_dtype: str | None = None
    current_operator: str | None = None
    try:
        text = prof_api_path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return {}
    rows = dict(printed_result_rows(text))
    for number, line in enumerate(text.splitlines()):
        header_match = API_PRINT_HEADER_RE.search(line)
        if header_match is None:
            header_match = API_PRINT_DIRECT_HEADER_RE.search(line)
        if header_match is not None:
            dtype = common.normalize_dtype(header_match.group("dtype"))
            current_dtype = dtype if dtype is not None else current_dtype
            current_operator = None
            continue
        op_match = API_PRINT_OPERATOR_RE.search(line)
        direct_op_match = API_PRINT_DIRECT_OPERATOR_RE.search(line)
        if direct_op_match is not None:
            op_match = direct_op_match
        if op_match is not None:
            op = common.canonical_operator(op_match.group("operator"))
            current_operator = op if op is not None else current_operator
            continue
        row = rows.get(number)
        if row is not None and current_dtype and current_operator:
            size = int(row["size"])
            mean_time = float(row.get("inlier_mean", row["mean_time"]))
            bandwidth = float(row["bandwidth"])
            framework = (
                float(row["framework"]) if row.get("framework") is not None else None
            )
            results[(current_operator, current_dtype, size)] = (
                mean_time,
                bandwidth,
                framework,
            )
    return results


# Copied from hccl_api_test 138ac18b6c496ca3faebab0fa8e8038757ec19a7.
resolved_sync_mode = common.resolved_sync_mode
_drop_align_entries = common._drop_align_entries
CCU_LAUNCH_RE = re.compile(r"^CCU_LAUNCH$", re.I)


def is_hccl_launcher(trace: Any, event: Any, operator: str) -> bool:
    """Identify the device-side CCU_LAUNCH task as the launch window."""
    if HOST_API_EVENT_RE.match(event.name):
        return False
    return bool(CCU_LAUNCH_RE.fullmatch(event.name))


class _ProbeWindowIndex:
    """Find one containing execution, retaining ambiguity for overlapping windows."""

    def __init__(self, windows: Sequence[Any]):
        self.windows = sorted(
            enumerate(windows), key=lambda item: (item[1].start, item[1].end)
        )
        self.starts = [window.start for _, window in self.windows]
        self.max_ends: list[Decimal] = []
        for _, window in self.windows:
            self.max_ends.append(
                max(self.max_ends[-1], window.end) if self.max_ends else window.end
            )

    def containing(self, start: Decimal, end: Decimal) -> tuple[int, Any] | None:
        if end < start:
            return None
        index = bisect_right(self.starts, start) - 1
        match = None
        while index >= 0 and self.max_ends[index] >= end:
            candidate = self.windows[index]
            if candidate[1].end >= end:
                if match is not None:
                    return None
                match = candidate
            index -= 1
        return match


PROBE_AGGREGATION_RULE = "per_stage_interval_union_of_complete_missions"


def _merge_probe_intervals(intervals):
    """Count overlapping/adjacent intervals once; gaps contribute no time."""
    merged = []
    for start, end in sorted(intervals):
        if end < start:
            raise ValueError("probe interval ends before it starts")
        if merged and start <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], end))
        else:
            merged.append((start, end))
    return merged


def _probe_mission_audit(intervals, owner_lane, owners_by_identity):
    identity, owner_index, lane = owner_lane
    owner = owners_by_identity[identity][owner_index]
    return dict(
        zip(
            ("pid", "tid", "stream_id", "task_id", "die_id", "mission_id"),
            map(str, lane),
        ),
        owner_start_us=float(owner.start),
        owner_end_us=float(owner.end),
        stage_sum_us=float(sum(end - start for start, end in intervals.values())),
        stages={
            field: dict(
                start_us=float(start), end_us=float(end), duration_us=float(end - start)
            )
            for field, (start, end) in intervals.items()
        },
        missing_stages=[
            field for field, _ in API_PROBE_COLUMNS if field not in intervals
        ],
    )


def _probe_window_audit(options, complete, merged_by_stage, owners_by_identity):
    """Keep the old selection as a diagnostic comparison, never as the output."""
    legacy = max(
        complete,
        key=lambda candidate: sum(end - start for start, end in candidate[0].values()),
        default=None,
    )
    stages = {}
    warnings = []
    for field, merged in merged_by_stage.items():
        union = sum(end - start for start, end in merged)
        span = merged[-1][1] - merged[0][0]
        maximum = max(
            intervals[field][1] - intervals[field][0] for intervals, _ in complete
        )
        old_start, old_end = legacy[0][field]
        old_duration = old_end - old_start
        stages[field] = dict(
            merged_intervals_us=[[float(start), float(end)] for start, end in merged],
            union_us=float(union),
            span_us=float(span),
            gap_us=float(span - union),
            max_mission_us=float(maximum),
            legacy_selected_us=float(old_duration),
            union_to_max_ratio=float(union / maximum) if maximum > 0 else None,
            span_to_max_ratio=float(span / maximum) if maximum > 0 else None,
            union_to_legacy_selected_ratio=float(union / old_duration)
            if old_duration > 0
            else None,
        )
        if field == "api_algorithm_us":
            for kind, numerator, denominator in (
                ("algorithm_union_exceeds_single_mission", union, maximum),
                ("algorithm_span_exceeds_single_mission", span, maximum),
                (
                    "legacy_selection_underestimates_algorithm_union",
                    union,
                    old_duration,
                ),
            ):
                if numerator > denominator * Decimal("1.05"):
                    warnings.append(
                        dict(
                            kind=kind,
                            numerator_us=float(numerator),
                            denominator_us=float(denominator),
                        )
                    )
    missions = [
        _probe_mission_audit(intervals, lane, owners_by_identity)
        for intervals, lane in options
    ]
    missions.sort(
        key=lambda value: tuple(
            value[key]
            for key in (
                "pid",
                "tid",
                "stream_id",
                "task_id",
                "die_id",
                "mission_id",
                "owner_start_us",
            )
        )
    )
    incomplete = sum(bool(value["missing_stages"]) for value in missions)
    if incomplete:
        warnings.append(
            dict(kind="incomplete_probe_missions_excluded", mission_count=incomplete)
        )
    return dict(
        rule=PROBE_AGGREGATION_RULE,
        complete_mission_count=len(complete),
        excluded_incomplete_mission_count=incomplete,
        missions=missions,
        stages=stages,
        warnings=warnings,
        legacy_selected_mission=_probe_mission_audit(*legacy, owners_by_identity)
        if legacy
        else None,
    )


def probe_times_by_launcher(
    trace: Any,
    launchers: Sequence[Any],
    *,
    selected_missions: dict[int, dict[str, Any]] | None = None,
    window_aggregations: dict[int, dict[str, Any]] | None = None,
) -> dict[int, dict[str, Decimal]]:
    """Union each stage after pairing one complete set on each contributing lane.

    A complete mission is still required; complementary partial missions cannot
    make a complete sample. The legacy selected_missions output identifies a
    contributor only when exactly one complete mission supplies the window.
    """
    if selected_missions is not None:
        selected_missions.clear()
    if window_aggregations is not None:
        window_aggregations.clear()
    windows = _ProbeWindowIndex(launchers)
    owners_by_identity: dict[tuple[str, str], list[Any]] = {}
    for event in trace.events:
        if CCU_LAUNCH_RE.fullmatch(event.name):
            for identity in launch_task_ids([event]):
                owners_by_identity.setdefault(identity, []).append(event)
    owners = {
        identity: _ProbeWindowIndex(events)
        for identity, events in owners_by_identity.items()
    }
    waits_by_lane: dict[tuple[Any, ...], list[tuple[int, Decimal, Decimal]]] = {}
    for event in trace.events:
        if event.name != "Wait":
            continue
        args = event.args
        instruction = args.get("Notify Instruction ID")
        stream = args.get("Physic Stream Id", args.get("Stream Id"))
        task = args.get("Task Id")
        if (
            not str(instruction).isdecimal()
            or stream is None
            or task is None
            or str(args.get("Mask", 2)) != "2"
        ):
            continue
        identity = (str(stream), str(task))
        owner_index = owners.get(identity)
        owner = owner_index.containing(event.start, event.end) if owner_index else None
        if owner is None:
            continue
        lane = (
            event.pid,
            event.tid,
            stream,
            task,
            args.get("Die Id"),
            args.get("Mission Id"),
        )
        # First isolate physical CCU executions: a cached task can reuse all IDs.
        waits_by_lane.setdefault((identity, owner[0], lane), []).append(
            (int(instruction), event.start, event.end)
        )

    matches: dict[int, dict[str, Decimal]] = {}
    candidates: dict[
        int, list[tuple[dict[str, tuple[Decimal, Decimal]], tuple[Any, ...]]]
    ] = {}
    for owner_lane, waits in waits_by_lane.items():
        groups: dict[int, list[tuple[Decimal, Decimal]]] = {}
        scoped: dict[int, dict[int, list[tuple[Decimal, Decimal]]]] = {}
        for kind, start, end in markers.find_probes(waits):
            groups.setdefault(kind, []).append((start, end))
            execution = windows.containing(start, end)
            if execution is not None:
                scoped.setdefault(execution[0], {}).setdefault(kind, []).append(
                    (start, end)
                )
        if len(groups.get(0, [])) == len(groups.get(1, [])) == 1:
            begin, finish = groups[0][0], groups[1][0]
            execution = windows.containing(begin[0], finish[1])
            if execution is not None:
                # A physical task with one algorithm turn owns its head/tail even
                # if initialization/finalization extends beyond the client window.
                scoped = {execution[0]: groups}
        # A persistent CCU task may serve multiple API calls. Uniqueness then
        # applies within each client execution, never across the whole trace.
        for index, groups in scoped.items():
            intervals = {}
            if len(groups.get(0, [])) != 1 or len(groups.get(1, [])) != 1:
                candidates.setdefault(index, []).append((intervals, owner_lane))
                continue
            begin, finish = groups[0][0], groups[1][0]
            if not begin[0] <= begin[1] <= finish[0] <= finish[1]:
                candidates.setdefault(index, []).append((intervals, owner_lane))
                continue
            intervals["api_algorithm_us"] = (begin[1], finish[0])
            # Finalize also loads parameters. Use the preceding load from this turn.
            load = [mark for mark in groups.get(4, []) if mark[1] <= begin[0]]
            if load:
                intervals["api_kfc_load_us"] = (load[-1][1], begin[0])
            head_start, head_end = groups.get(2, []), groups.get(3, [])
            if (
                len(head_start) == len(head_end) == 1
                and head_start[0][1] <= head_end[0][0] <= begin[0]
            ):
                intervals["api_kfc_head_us"] = (head_start[0][1], head_end[0][0])
            signal, tail = groups.get(5, []), groups.get(6, [])
            if len(signal) == 1 and finish[1] <= signal[0][0]:
                intervals["api_kfc_signal_us"] = (finish[1], signal[0][0])
                if len(tail) == 1 and signal[0][1] <= tail[0][0]:
                    intervals["api_kfc_tail_us"] = (signal[0][1], tail[0][0])
            # Keep all stages on their original mission, including incomplete
            # candidates. Missing stages must never be supplied by another lane.
            candidates.setdefault(index, []).append((intervals, owner_lane))
    for index, options in candidates.items():
        complete = [
            candidate
            for candidate in options
            if all(field in candidate[0] for field, _ in API_PROBE_COLUMNS)
        ]
        merged = (
            {
                field: _merge_probe_intervals(
                    intervals[field] for intervals, _ in complete
                )
                for field, _ in API_PROBE_COLUMNS
            }
            if complete
            else {}
        )
        if window_aggregations is not None:
            window_aggregations[index] = _probe_window_audit(
                options, complete, merged, owners_by_identity
            )
        if complete:
            matches[index] = {
                field: sum(end - start for start, end in intervals)
                for field, intervals in merged.items()
            }
        if selected_missions is not None and len(complete) == 1:
            selected_missions[index] = _probe_mission_audit(
                *complete[0], owners_by_identity
            )
    return matches


@dataclass(frozen=True)
class CcuLaunchWindow:
    """A single measured collective's device launch window."""

    start: Decimal
    end: Decimal
    source: str
    task_ids: frozenset[tuple[str, str]] = frozenset()

    @property
    def duration(self) -> Decimal:
        return self.end - self.start


def launch_task_ids(events: Sequence[Any]) -> frozenset[tuple[str, str]]:
    identities = set()
    for event in events:
        args = event.args
        stream = args.get("Physic Stream Id", args.get("Stream Id"))
        task = args.get("Task Id")
        if stream is not None and task is not None:
            identities.add((str(stream), str(task)))
    return frozenset(identities)


def merge_ccu_launches_by_connection(
    candidates: Sequence[Any],
) -> list[CcuLaunchWindow]:
    """Merge CCU_LAUNCH events that share the same ``connection_id``.

    HCCL may split one collective call into multiple CCU_LAUNCH tasks when
    the kernel's task args exceed the hardware SQE capacity
    (``CCU_SQE_ARGS_LEN = 13`` args per SQE).  For example, the
    ``CcuSchedAllToAllSoleMeshMultiJetty`` algorithm produces
    ``argSize = 11 + 2 * rankSize``, so an 8-rank AllToAll yields 27 args
    and 3 CCU_LAUNCH tasks per call.  All tasks from the same collective
    share the same ``connection_id`` in the profiling args; grouping by
    ``connection_id`` recovers the original call boundary.  The merged
    window spans from the first task's start to the last task's end,
    matching ``op_summary``'s Task Duration.
    """
    groups: dict[Any, list[Any]] = {}
    no_connection: list[Any] = []
    for event in candidates:
        args = getattr(event, "args", None)
        conn_id = args.get("connection_id") if isinstance(args, Mapping) else None
        if conn_id is not None:
            groups.setdefault(conn_id, []).append(event)
        else:
            no_connection.append(event)
    windows: list[CcuLaunchWindow] = []
    for events in groups.values():
        sorted_events = sorted(events, key=lambda e: (e.start, e.end))
        windows.append(
            CcuLaunchWindow(
                start=sorted_events[0].start,
                end=sorted_events[-1].end,
                source="merged-ccu-launch",
                task_ids=launch_task_ids(sorted_events),
            )
        )
    for launcher in deduplicate_launchers(no_connection):
        windows.append(
            CcuLaunchWindow(
                start=launcher.start,
                end=launcher.end,
                source="outer-launcher",
                task_ids=launch_task_ids([launcher]),
            )
        )
    if len(windows) < len(candidates):
        common.print_progress(
            f"merged {len(candidates)} CCU_LAUNCH events into "
            f"{len(windows)} call windows by connection_id "
            f"({len(groups)} grouped, {len(no_connection)} ungrouped)"
        )
    return sorted(windows, key=lambda w: (w.start, w.end))


def explicit_ccu_launch_windows(
    trace: Any,
    path_type: str,
    operator: str,
) -> list[CcuLaunchWindow]:
    """Return windows from the exported device-side launch events.

    For the HCCL path, CCU_LAUNCH events for one collective may be split
    into multiple tasks when kernel args exceed ``CCU_SQE_ARGS_LEN`` (13).
    They are grouped by ``connection_id`` to recover the original call
    boundary.
    """
    if path_type == "api":
        candidates = [
            event for event in trace.events if is_api_launcher(trace, event, operator)
        ]
        windows: list[CcuLaunchWindow] = []
        for launcher in deduplicate_launchers(candidates):
            windows.append(
                CcuLaunchWindow(
                    start=launcher.start,
                    end=launcher.end,
                    source="outer-launcher",
                    task_ids=launch_task_ids([launcher]),
                )
            )
        return windows
    candidates = [
        event for event in trace.events if is_hccl_launcher(trace, event, operator)
    ]
    return merge_ccu_launches_by_connection(candidates)


def parse_ccu_profile(
    profile: Any,
    trace: Any,
    operator: str,
    dtype: str,
    sizes: Sequence[int],
    warmup_iters: int,
    iters: int,
    ranks: int,
    hccl_has_check_call: bool = True,
    *,
    probe_analysis: dict[str, Any] | None = None,
) -> tuple[list[Any], dict[int, tuple[Decimal, Decimal]], Any]:
    if probe_analysis is not None:
        probe_analysis.clear()
    if profile.path_type == "api":
        calls_per_size = warmup_iters + iters
    else:
        calls_per_size = warmup_iters + iters + (1 if hccl_has_check_call else 0)
    measured_calls_per_size = iters
    measured_call_offset = warmup_iters
    expected_kernel_count = len(sizes) * calls_per_size
    expected_samples = len(sizes) * iters
    launchers = explicit_ccu_launch_windows(trace, profile.path_type, operator)
    samples: list[Any] = []
    kernel_windows: dict[int, tuple[Decimal, Decimal]] = {}
    anomaly_count = 0
    kernel_compute_events = sorted(
        (
            event
            for event in trace.events
            if CUSTOM_KERNEL_RE.fullmatch(event.name)
            or MC2_CCU_CLIENT_RE.fullmatch(event.name)
            or WRITE_BENCH_KERNEL_RE.fullmatch(event.name)
            or native_bench_operator(event.name)
        ),
        key=lambda event: (event.start, event.end),
    )
    align_extra = len(sizes) * iters
    if (
        profile.path_type == "api"
        and resolved_sync_mode(profile) == "device"
        and len(launchers) == expected_kernel_count + align_extra
    ):
        # 对齐轮模式（仅 api 路径 -s device）：每档 warmup 前缀之后为
        # [对齐,被测] 交替，剔除对齐条目后恢复常规配对。非 device 模式的
        # 异常数量保持原有计数失配失败路径，不静默减半。
        launchers = _drop_align_entries(
            launchers, sizes, warmup_iters, iters, calls_per_size
        )
        if len(kernel_compute_events) == expected_kernel_count + align_extra:
            kernel_compute_events = _drop_align_entries(
                kernel_compute_events, sizes, warmup_iters, iters, calls_per_size
            )
        common.log_message(
            "INFO",
            f"api device {profile.device_id}: align-op pairing detected, "
            f"dropped {align_extra} align entries",
        )
    # A mixed-engine run (e.g. ReduceScatter using CCU for small sizes and
    # AICPU for large sizes) produces CCU launch windows for only part of the
    # size list. Map the prefix and mark the remaining CCU-specific columns NA
    # instead of failing the whole case.
    expected_total_kernel_count = expected_kernel_count
    mapped_size_count = len(sizes)
    if (
        profile.path_type == "hccl"
        and len(launchers) > 0
        and len(launchers) % calls_per_size == 0
    ):
        candidate = len(launchers) // calls_per_size
        if 0 < candidate < len(sizes):
            mapped_size_count = candidate
            expected_kernel_count = candidate * calls_per_size
            expected_samples = candidate * iters
            common.log_message(
                "WARNING",
                f"{profile.path_type} device {profile.device_id}: mixed engine "
                f"selection detected; CCU covers {candidate}/{len(sizes)} "
                f"size(s) ({len(launchers)}/{expected_total_kernel_count} "
                "CCU windows). Non-CCU sizes keep printed HCCL time/bandwidth; "
                "CCU-specific columns are marked NA.",
            )
    use_kernel_compute_clock = (
        profile.path_type == "api"
        and len(kernel_compute_events) == expected_kernel_count
    )
    if use_kernel_compute_clock and len(launchers) != expected_kernel_count:
        common.log_message(
            "WARNING",
            f"{profile.path_type} device {profile.device_id}: launcher "
            f"count {len(launchers)} != expected "
            f"{expected_kernel_count}; API kernel-start skew will use the "
            f"{len(kernel_compute_events)} kernel-compute events so that all "
            "ranks are compared on the same device clock",
        )
    if len(launchers) == expected_kernel_count:
        selected_missions = {} if probe_analysis is not None else None
        window_aggregations = {} if probe_analysis is not None else None
        probe_times = (
            probe_times_by_launcher(
                trace,
                launchers,
                selected_missions=selected_missions,
                window_aggregations=window_aggregations,
            )
            if profile.path_type == "api"
            else {}
        )
        if profile.path_type == "api" and probe_analysis is not None:
            # Keep raw completeness evidence before filtering metric samples.
            probe_analysis.update(
                trace=trace,
                windows=tuple(launchers),
                probe_times=probe_times,
                selected_missions=selected_missions,
                window_aggregations=window_aggregations,
            )
        if profile.path_type == "api" and probe_times:
            complete = sum(
                len(values) == len(API_PROBE_COLUMNS) for values in probe_times.values()
            )
            if complete != len(launchers):
                common.log_message(
                    "WARNING",
                    f"api device {profile.device_id}: incomplete KFC probes: "
                    f"{complete}/{len(launchers)} launch windows have all stages; "
                    "missing stages remain blank, not zero",
                )
        # All five means use exactly the same complete rank/iteration samples.
        probe_times = {
            index: values
            for index, values in probe_times.items()
            if all(field in values for field, _ in API_PROBE_COLUMNS)
        }
        for size_index, data_size in enumerate(sizes[:mapped_size_count]):
            base = size_index * calls_per_size
            kernel_windows[data_size] = (
                launchers[base].start,
                launchers[base + calls_per_size - 1].end,
            )
            for measured_index in range(measured_calls_per_size):
                launcher_index = base + measured_call_offset + measured_index
                launcher = launchers[launcher_index]
                loopgroup_events = loopgroup_events_in_launcher(trace, launcher)
                loopgroup_us = sum(
                    (event.end - event.start for event in loopgroup_events),
                    Decimal(0),
                )
                if use_kernel_compute_clock:
                    start_wall = wall_clock_start(
                        profile,
                        kernel_compute_events[
                            base + measured_call_offset + measured_index
                        ].start,
                    )
                else:
                    start_wall = wall_clock_start(profile, launcher.start)
                common_fields = dict(
                    path_type=profile.path_type,
                    profile_path=common.relative_display_path(profile.json_path),
                    operator=operator,
                    dtype=dtype,
                    data_size=data_size,
                    ranks=ranks,
                    device_id=profile.device_id,
                    size_index=size_index,
                    call_index=measured_call_offset + measured_index,
                    measured_iteration=measured_index + 1,
                    kernel_start=launcher.start,
                    first_boundary_start=launcher.start,
                    first_condition_end=None,
                    first_communication_start=launcher.start,
                    last_boundary_end=launcher.end,
                    kernel_or_next_start=launcher.end,
                    communication_task_count=len(loopgroup_events),
                    condition_count=0,
                    kernel_start_wall_us=start_wall,
                )
                if profile.path_type == "hccl":
                    samples.append(
                        common.Sample(
                            **common_fields,
                            hccl_communication_us=launcher.duration,
                            hccl_loopgroup_us=loopgroup_us,
                        )
                    )
                else:
                    samples.append(
                        common.Sample(
                            **common_fields,
                            api_loopgroup_us=loopgroup_us,
                            **probe_times.get(launcher_index, {}),
                        )
                    )
    else:
        anomaly_count = expected_samples
        common.log_message(
            "WARNING",
            f"{profile.path_type} device {profile.device_id}: CCU launch-window "
            f"count {len(launchers)} != expected "
            f"{expected_kernel_count}",
        )
    status = (
        "PASS"
        if len(launchers) == expected_kernel_count
        and len(samples) == expected_samples
        and anomaly_count == 0
        else "FAIL"
    )
    audit = common.Audit(
        path_type=profile.path_type,
        operator=operator,
        dtype=dtype,
        device_id=profile.device_id,
        profile_path=common.relative_display_path(profile.json_path),
        kernel_count=len(launchers),
        expected_kernel_count=expected_kernel_count,
        valid_samples=len(samples),
        expected_samples=expected_samples,
        anomaly_count=anomaly_count,
        status=status,
    )
    return samples, kernel_windows, audit


# Keep the upstream summary builder intact; the adapter below selects API probe fields.
CCU_SUMMARY_HEADERS = [
    "算子类型",
    "数据类型",
    "数据量",
    "卡数",
    "hccl通信耗时(us)",
    "hccl通信带宽(GB/s)",
    "hccl首通信任务启动偏差p95(us)",
    "hccl首通信任务启动偏差max(us)",
    "hccl loopgroup耗时(us)",
    "api通信耗时(us)",
    "api框架耗时(us)",
    "api通信带宽(GB/s)",
    "api loopgroup耗时(us)",
    *(header for _, header in API_PROBE_COLUMNS),
    *API_PROBE_COVERAGE_HEADERS,
    "api kernel启动偏差p95(us)",
    "api kernel启动偏差max(us)",
    "api算法",
    "hccl算法",
]


def ccu_build_summary_rows(
    aggregates: Mapping[tuple[Any, ...], Any],
    algorithms: Mapping[tuple[Any, ...], str],
    hccl_print_results: Mapping[tuple[str, str, int], tuple[float, float]],
    start_skews: Mapping[tuple[str, str, str, int, int], Any],
    sizes: Sequence[int],
    operator: str,
    dtype: str,
    ranks: int,
    iters: int,
    multi_node: bool,
) -> list[list[Any]]:
    expected = ranks * iters
    rows: list[list[Any]] = []
    for data_size in sizes:
        hccl_group = aggregates.get((operator, dtype, "hccl", data_size, ranks))
        api_group = aggregates.get((operator, dtype, "api", data_size, ranks))
        hccl_valid = hccl_group is not None and hccl_group.sample_count == expected
        api_valid = api_group is not None and api_group.sample_count == expected
        hccl_print = hccl_print_results.get((operator, dtype, data_size))
        hccl_communication = hccl_print[0] if hccl_print is not None else None
        hccl_bandwidth = hccl_print[1] if hccl_print is not None else None
        hccl_start_skew = start_skews.get((operator, dtype, "hccl", data_size, ranks))
        api_start_skew = start_skews.get((operator, dtype, "api", data_size, ranks))
        hccl_loopgroup = hccl_group.mean("hccl_loopgroup_us") if hccl_valid else None
        api_communication = (
            api_group.mean("api_communication_us") if api_valid else None
        )
        api_loopgroup = api_group.mean("api_loopgroup_us") if api_valid else None
        probe_means = [
            api_group.mean(field) if api_valid else None
            for field, _ in API_PROBE_COLUMNS
        ]
        probe_count = api_group.counts.get("api_algorithm_us", 0) if api_valid else 0
        row = [
            operator,
            dtype,
            data_size,
            ranks,
            hccl_communication,
            hccl_bandwidth,
            hccl_start_skew.node_local_p95_us if hccl_start_skew is not None else None,
            hccl_start_skew.node_local_max_us if hccl_start_skew is not None else None,
        ]
        if multi_node:
            row.extend(
                [
                    hccl_start_skew.cross_node_residual_p95_us
                    if hccl_start_skew is not None
                    else None,
                    hccl_start_skew.cross_node_residual_max_us
                    if hccl_start_skew is not None
                    else None,
                ]
            )
        row.extend(
            [
                hccl_loopgroup,
                api_communication,
                # api框架耗时(us): patched from the printed api_framework_time
                # column (original ACL-Event time minus hccl.Wait time).
                None,
                data_size / api_communication * 1e-3 if api_communication else None,
                api_loopgroup,
                *probe_means,
                probe_count if api_group is not None else None,
                expected if api_group is not None else None,
                100.0 * probe_count / expected
                if api_group is not None and expected
                else None,
                api_start_skew.node_local_p95_us
                if api_start_skew is not None
                else None,
                api_start_skew.node_local_max_us
                if api_start_skew is not None
                else None,
            ]
        )
        if multi_node:
            row.extend(
                [
                    api_start_skew.cross_node_residual_p95_us
                    if api_start_skew is not None
                    else None,
                    api_start_skew.cross_node_residual_max_us
                    if api_start_skew is not None
                    else None,
                ]
            )
        row.append(algorithms.get((operator, dtype, "api", data_size, ranks)))
        row.append(algorithms.get((operator, dtype, "hccl", data_size, ranks)))
        rows.append(row)
    return rows


def probe_summary_metrics(accumulator, operator, dtype, data_size, ranks, iters):
    """Adapt PR42's summary row to the framework's structured metric keys."""
    rows = ccu_build_summary_rows(
        {(operator, dtype, "api", data_size, ranks): accumulator},
        {},
        {},
        {},
        [data_size],
        operator,
        dtype,
        ranks,
        iters,
        False,
    )
    row = dict(zip(CCU_SUMMARY_HEADERS, rows[0]))
    fields = (
        *API_PROBE_COLUMNS,
        *zip(API_PROBE_COVERAGE_FIELDS, API_PROBE_COVERAGE_HEADERS),
    )
    return {field: row[title] for field, title in fields if row[title] is not None}
