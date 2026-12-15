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

"""HCCL-only functions copied from hccl_api_test aa635b3e6a22321f5c72b4e0e55fc61d515b0d68.

Original: scripts/analyze_hccl_api_profiling.py. Function bodies retain the old
HCCL print, extra validation call and raw boundary matching semantics.
"""

from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass, field
from decimal import Decimal
from pathlib import Path
import re
from typing import Mapping, Sequence

from .api_core import (
    AnalysisError,
    Audit,
    ProfileParseResult,
    ProfileParseTask,
    RawAicpuNode,
    RawHcclOpInfo,
    RawHcclFlagTask,
    RawStarsEvent,
    Sample,
    RAW_DEVICE_TASK_ID_HIGH_BIT,
    RAW_COMMUNICATION_SQE_TYPES,
    RAW_SQE_CONDITION,
    canonical_operator,
    lexical_absolute,
    log_message,
    normalize_dtype,
    print_progress,
    raw_events_in_window,
    relative_display_path,
)

SOURCE_COMMIT = "aa635b3e6a22321f5c72b4e0e55fc61d515b0d68"


HCCL_PRINT_SECTION_RE = re.compile(
    r"^\s*=+\s*HCCL\s+(?P<dtype>[A-Za-z0-9_]+)\s*=+\s*$",
    re.IGNORECASE,
)


HCCL_PRINT_OPERATOR_RE = re.compile(
    r"^\s*=+\s*(?P<operator>"
    r"AllGather|AllReduce|ReduceScatter|AllToAllV|AllToAll"
    r")\s*=+\s*$",
    re.IGNORECASE,
)


HCCL_PRINT_RESULT_RE = re.compile(
    r"^\s*(?P<size>\d+)\s*\|\s*"
    r"(?P<time>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<bandwidth>[0-9]+(?:\.[0-9]+)?)\s*\|\s*"
    r"(?P<result>[A-Za-z]+)\s*$"
)


BENCHMARK_CASE_STATUS_FILENAME = "case_status.txt"


@dataclass(frozen=True)
class BenchmarkCaseStatus:
    status: str
    exit_code: str
    values: Mapping[str, str]
    path: Path


@dataclass
class HcclPrintCatalog:
    values: dict[tuple[str, str, int], tuple[float, float]] = field(
        default_factory=dict
    )
    check_call_by_group: dict[tuple[str, str], bool] = field(default_factory=dict)


def read_benchmark_case_status(path: Path, root: Path) -> BenchmarkCaseStatus | None:
    """Return the nearest benchmark case status, or None for legacy data."""
    root = lexical_absolute(root)
    current = lexical_absolute(path if path.is_dir() else path.parent)
    while True:
        marker = current / BENCHMARK_CASE_STATUS_FILENAME
        if marker.is_file():
            try:
                values: dict[str, str] = {}
                for line in marker.read_text(
                    encoding="utf-8", errors="replace"
                ).splitlines():
                    key, separator, value = line.partition("=")
                    if separator:
                        values[key.strip()] = value.strip()
                status = values.get("status", "").upper() or "INVALID"
                return BenchmarkCaseStatus(
                    status=status,
                    exit_code=values.get("exit_code", ""),
                    values=values,
                    path=marker,
                )
            except OSError:
                return BenchmarkCaseStatus("INVALID", "", {}, marker)
        if current == root or root not in current.parents:
            break
        current = current.parent
    return None


def benchmark_case_status(path: Path, root: Path) -> str | None:
    record = read_benchmark_case_status(path, root)
    return record.status if record is not None else None


def parse_raw_hccl_profile(
    task: ProfileParseTask,
    nodes: Sequence[RawAicpuNode],
    hccl_ops: Sequence[RawHcclOpInfo],
    flags: Sequence[RawHcclFlagTask],
    stars_events: Sequence[RawStarsEvent],
    complete_event_count: int,
    diagnostics: list[str],
    wall_offset_us: Decimal | None,
) -> ProfileParseResult:
    profile = task.profile
    stars_starts = [event.start for event in stars_events]
    event_index: dict[int, list[RawStarsEvent]] = defaultdict(list)
    for event in stars_events:
        event_index[event.task_key].append(event)

    node_index: dict[int, list[RawAicpuNode]] = defaultdict(list)
    for node in nodes:
        node_index[node.task_id].append(node)
    node_offsets: dict[int, int] = defaultdict(int)
    previous_kernel_start: Decimal | None = None

    calls: list[
        tuple[
            RawHcclOpInfo,
            Decimal,
            Decimal,
            int,
            RawAicpuNode,
        ]
    ] = []
    if len(flags) != len(hccl_ops) * 2:
        diagnostics.append(
            f"HCCL flag task count {len(flags)} != 2 * OpInfo count {len(hccl_ops)}"
        )
    pair_count = min(len(hccl_ops), len(flags) // 2)
    for call_index in range(pair_count):
        op_info = hccl_ops[call_index]
        head = flags[call_index * 2]
        tail = flags[call_index * 2 + 1]
        try:
            if head.flag_type != 0 or tail.flag_type != 1:
                raise AnalysisError(
                    f"flag types are {head.flag_type}/{tail.flag_type}, expected 0/1"
                )
            if head.aicpu_task_key != tail.aicpu_task_key:
                raise AnalysisError("HEAD and TAIL refer to different AICPU kernels")
            if op_info.task_id != head.aicpu_task_key:
                raise AnalysisError(
                    f"OpInfo task {op_info.task_id} != flag AICPU task "
                    f"{head.aicpu_task_key}"
                )
            node_task_id = op_info.task_id & 0xFFFF
            candidates = node_index.get(node_task_id, ())
            candidate_offset = node_offsets[node_task_id]
            while (
                candidate_offset < len(candidates)
                and previous_kernel_start is not None
                and candidates[candidate_offset].start < previous_kernel_start
            ):
                candidate_offset += 1
            if candidate_offset >= len(candidates):
                raise AnalysisError(
                    f"missing unused hcom AICPU node for task {op_info.task_id}"
                )
            kernel = candidates[candidate_offset]
            node_offsets[node_task_id] = candidate_offset + 1
            previous_kernel_start = kernel.start
            first_candidates = event_index.get(head.communication_task_key, ())
            last_candidates = event_index.get(tail.communication_task_key, ())
            if not first_candidates or not last_candidates:
                raise AnalysisError(
                    f"missing STARS boundary event for "
                    f"{head.communication_task_key:#x}/"
                    f"{tail.communication_task_key:#x}"
                )
            first = first_candidates[0]
            last = next(
                (
                    candidate
                    for candidate in last_candidates
                    if candidate.end >= first.start
                ),
                None,
            )
            if last is None:
                raise AnalysisError("TAIL event precedes HEAD event")
            communication_task_count = sum(
                1
                for event in raw_events_in_window(
                    stars_events,
                    stars_starts,
                    first.start,
                    last.end,
                )
                if event.task_key & RAW_DEVICE_TASK_ID_HIGH_BIT
                and event.sqe_type in RAW_COMMUNICATION_SQE_TYPES | {RAW_SQE_CONDITION}
            )
            calls.append(
                (
                    op_info,
                    first.start,
                    last.end,
                    communication_task_count,
                    kernel,
                )
            )
        except AnalysisError as exc:
            diagnostics.append(
                f"HCCL device={profile.device_id}, call={call_index}: {exc}"
            )

    calls_per_size = (
        task.warmup_iters + task.iters + (1 if task.hccl_has_check_call else 0)
    )
    expected_kernel_count = len(task.sizes) * calls_per_size
    expected_samples = len(task.sizes) * task.iters
    samples: list[Sample] = []
    kernel_windows: dict[int, tuple[Decimal, Decimal]] = {}
    anomaly_count = 0
    if len(calls) == expected_kernel_count:
        for size_index, data_size in enumerate(task.sizes):
            base = size_index * calls_per_size
            first_call = calls[base]
            last_call = calls[base + calls_per_size - 1]
            if wall_offset_us is not None:
                kernel_windows[data_size] = (
                    first_call[4].start + wall_offset_us,
                    last_call[4].end + wall_offset_us,
                )
            for measured_index in range(task.iters):
                call_index = task.warmup_iters + measured_index
                absolute_index = base + call_index
                op_info, begin, end, task_count, kernel = calls[absolute_index]
                if op_info.dtype != profile.dtype:
                    anomaly_count += 1
                    diagnostics.append(
                        f"HCCL device={profile.device_id}, size={data_size}, "
                        f"iteration={measured_index + 1}: hcom dtype "
                        f"{op_info.dtype} != profile dtype {profile.dtype}"
                    )
                    continue
                next_start = (
                    calls[absolute_index + 1][4].start
                    if absolute_index + 1 < len(calls)
                    else kernel.end
                )
                samples.append(
                    Sample(
                        path_type="hccl",
                        profile_path=relative_display_path(
                            profile.raw_profile_root or profile.json_path
                        ),
                        operator=profile.operator,
                        dtype=profile.dtype,
                        data_size=data_size,
                        ranks=task.ranks,
                        device_id=profile.device_id,
                        size_index=size_index,
                        call_index=call_index,
                        measured_iteration=measured_index + 1,
                        kernel_start=kernel.start,
                        first_boundary_start=begin,
                        first_condition_end=None,
                        first_communication_start=begin,
                        last_boundary_end=end,
                        kernel_or_next_start=next_start,
                        communication_task_count=task_count,
                        condition_count=0,
                        kernel_start_wall_us=(
                            kernel.start + wall_offset_us
                            if wall_offset_us is not None
                            else None
                        ),
                        hccl_communication_us=end - begin,
                    )
                )
    else:
        anomaly_count = expected_samples
        diagnostics.append(
            f"HCCL device={profile.device_id} hcom kernel count {len(calls)} "
            f"!= expected {expected_kernel_count}; all samples from this "
            "profile are skipped"
        )

    status = (
        "PASS"
        if len(calls) == expected_kernel_count
        and len(samples) == expected_samples
        and anomaly_count == 0
        else "FAIL"
    )
    audit = Audit(
        path_type="hccl",
        operator=profile.operator,
        dtype=profile.dtype,
        device_id=profile.device_id,
        profile_path=relative_display_path(
            profile.raw_profile_root or profile.json_path
        ),
        kernel_count=len(calls),
        expected_kernel_count=expected_kernel_count,
        valid_samples=len(samples),
        expected_samples=expected_samples,
        anomaly_count=anomaly_count,
        status=status,
    )
    return ProfileParseResult(
        profile_index=task.profile_index,
        profile=profile,
        samples=samples,
        kernel_windows=kernel_windows,
        audit=audit,
        retained_event_count=len(stars_events),
        complete_event_count=complete_event_count,
        load_seconds=0.0,
        phase_parse_seconds=0.0,
        elapsed_seconds=0.0,
        diagnostics=diagnostics,
    )


def collect_hccl_print_results(
    root: Path,
    operator_order: Sequence[str] | None,
) -> HcclPrintCatalog:
    paths = [
        path
        for path in sorted(root.rglob("prof_hccl.txt"))
        if benchmark_case_status(path, root) in {None, "PASS"}
    ]
    for stdout_path in sorted(root.rglob("stdout.log")):
        if benchmark_case_status(stdout_path, root) not in {None, "PASS"}:
            continue
        try:
            prefix = stdout_path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        if "aveg_time(us)" in prefix and "HCCL" in prefix:
            paths.append(stdout_path)
    paths = sorted(set(paths))
    if not paths:
        return HcclPrintCatalog()
    if not operator_order:
        log_message(
            "ERROR",
            "found HCCL printed results but --ops was not supplied; HCCL "
            "printed "
            "time/bandwidth cannot be mapped to operators and will be left "
            "blank",
        )
        return HcclPrintCatalog()
    catalog: dict[tuple[str, str, int], tuple[float, float]] = {}
    check_call_by_group: dict[tuple[str, str], bool] = {}
    conflicted_check_groups: set[tuple[str, str]] = set()
    conflicted: set[tuple[str, str, int]] = set()
    for path in paths:
        try:
            lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
        except OSError as exc:
            log_message("ERROR", f"failed to read HCCL print file {path}: {exc}")
            continue
        current_dtype: str | None = None
        current_operator: str | None = None
        current_table: list[tuple[int, float, float, str]] | None = None
        tables_by_dtype: dict[
            str,
            list[tuple[str | None, list[tuple[int, float, float, str]]]],
        ] = defaultdict(list)
        for line_number, line in enumerate(lines, 1):
            section_match = HCCL_PRINT_SECTION_RE.match(line)
            if section_match is not None:
                current_dtype = normalize_dtype(section_match.group("dtype"))
                if current_dtype is None:
                    log_message(
                        "ERROR",
                        f"unsupported dtype heading at {path}:{line_number}: "
                        f"{line.strip()}",
                    )
                current_operator = None
                current_table = None
                continue
            operator_match = HCCL_PRINT_OPERATOR_RE.match(line)
            if operator_match is not None:
                current_operator = canonical_operator(operator_match.group("operator"))
                current_table = None
                continue
            if "data_size(Bytes)" in line and "aveg_time(us)" in line:
                if current_dtype is None:
                    log_message(
                        "ERROR",
                        f"HCCL result table at {path}:{line_number} appears "
                        "before an HCCL dtype section",
                    )
                    current_table = None
                    continue
                current_table = []
                tables_by_dtype[current_dtype].append((current_operator, current_table))
                continue
            result_match = HCCL_PRINT_RESULT_RE.match(line)
            if result_match is None or current_table is None:
                continue
            result_status = result_match.group("result").lower()
            if result_status not in {"success", "null"}:
                log_message(
                    "ERROR",
                    f"HCCL result at {path}:{line_number} is not success: "
                    f"{line.strip()}",
                )
                continue
            current_table.append(
                (
                    int(result_match.group("size")),
                    float(result_match.group("time")),
                    float(result_match.group("bandwidth")),
                    result_status,
                )
            )
        for dtype, tables in tables_by_dtype.items():
            has_operator_headings = any(operator is not None for operator, _ in tables)
            if not has_operator_headings and len(tables) != len(operator_order):
                log_message(
                    "ERROR",
                    f"{path} HCCL {dtype} contains {len(tables)} result "
                    f"tables, expected {len(operator_order)} from --ops="
                    f"{','.join(operator_order)}; available tables will still "
                    "be mapped by position",
                )
            for table_index, (heading_operator, rows) in enumerate(tables):
                if has_operator_headings:
                    if heading_operator is None:
                        log_message(
                            "ERROR",
                            f"{path} HCCL {dtype} table {table_index + 1} has "
                            "no operator heading and is skipped because other "
                            "tables use explicit headings",
                        )
                        continue
                    if heading_operator not in operator_order:
                        log_message(
                            "ERROR",
                            f"{path} HCCL {dtype} table {table_index + 1} is "
                            f"headed by {heading_operator}, which is absent "
                            "from --ops; the table is skipped",
                        )
                        continue
                    operator = heading_operator
                else:
                    if table_index >= len(operator_order):
                        break
                    operator = operator_order[table_index]
                if not rows:
                    log_message(
                        "ERROR",
                        f"{path} HCCL {dtype} table {table_index + 1} "
                        f"({operator}) has no successful result rows",
                    )
                    continue
                result_statuses = {row[3] for row in rows}
                group_key = (operator, dtype)
                if len(result_statuses) == 1:
                    has_check_call = result_statuses == {"success"}
                    previous_check = check_call_by_group.get(group_key)
                    if (
                        group_key not in conflicted_check_groups
                        and previous_check is not None
                        and previous_check != has_check_call
                    ):
                        log_message(
                            "ERROR",
                            f"conflicting HCCL check-result policies for "
                            f"{group_key}: checked={previous_check} versus "
                            f"checked={has_check_call} from {path}; the "
                            "conservative extra-check-call policy is used",
                        )
                        check_call_by_group.pop(group_key, None)
                        conflicted_check_groups.add(group_key)
                    elif group_key not in conflicted_check_groups:
                        check_call_by_group[group_key] = has_check_call
                    if not has_check_call:
                        log_message(
                            "WARNING",
                            f"{path} HCCL {operator}/{dtype} reports "
                            "check_result=NULL; timing values are retained "
                            "and no extra per-size validation call is "
                            "expected in Profiling",
                        )
                else:
                    log_message(
                        "ERROR",
                        f"{path} HCCL {operator}/{dtype} mixes check_result "
                        f"values {sorted(result_statuses)}; the conservative "
                        "extra-check-call policy is used",
                    )
                    check_call_by_group.pop(group_key, None)
                    conflicted_check_groups.add(group_key)
                for data_size, mean_time, bandwidth, _result_status in rows:
                    key = (operator, dtype, data_size)
                    value = (mean_time, bandwidth)
                    if key in conflicted:
                        continue
                    previous = catalog.get(key)
                    if previous is not None and previous != value:
                        log_message(
                            "ERROR",
                            f"conflicting HCCL print values for {key}: "
                            f"{previous} versus {value} from {path}; the "
                            "corresponding summary cells are left blank",
                        )
                        catalog.pop(key, None)
                        conflicted.add(key)
                        continue
                    catalog[key] = value
        print_progress(
            f"parsed HCCL print results from {path}: "
            f"entries={sum(len(rows) for tables in tables_by_dtype.values() for _, rows in tables)}"
        )
    return HcclPrintCatalog(
        values=catalog,
        check_call_by_group=check_call_by_group,
    )


def parse_hccl_print_results(
    root: Path,
    operator_order: Sequence[str] | None,
) -> dict[tuple[str, str, int], tuple[float, float]]:
    return collect_hccl_print_results(root, operator_order).values
