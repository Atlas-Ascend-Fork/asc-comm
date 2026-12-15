# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Bind standard hccl_test evidence to the copied legacy HCCL parsers."""

from __future__ import annotations

from collections import defaultdict
from dataclasses import asdict
from decimal import Decimal
import hashlib
from itertools import groupby
import json
from pathlib import Path
from typing import Any, Sequence

from collect_hccl_algorithms import (
    NEGOTIATION_COMM_RE,
    SELECTED_ALGORITHM_RE,
    matches_selector_sizes,
)

from .legacy_algorithms import (
    CcuAlgorithmLogRecord,
    ccu_algorithm_record_from_log_line,
    infer_ordered_ccu_algorithms,
)

from . import api_core as api
from . import ccu_core as ccu
from . import hccl_core as old
from .pipeline import DeviceReader

OPERATORS = {
    "allgather": "AllGather",
    "allreduce": "AllReduce",
    "reducescatter": "ReduceScatter",
    "alltoall": "AllToAll",
    "alltoallv": "AllToAllV",
}


def save(path, value):
    Path(path).write_text(
        json.dumps(value, ensure_ascii=False, indent=2, default=str) + "\n",
        encoding="utf-8",
    )


def merged_trace(reader, path):
    traces = reader.exported_traces(path)
    events, identities = [], set()
    for trace in traces:
        for event in trace.events:
            identity = (
                event.name,
                event.pid,
                event.tid,
                event.start,
                event.duration,
                json.dumps(event.args, sort_keys=True, default=str),
            )
            if identity in identities:
                raise api.AnalysisError(
                    "duplicate HCCL event across exported timelines"
                )
            identities.add(identity)
            events.append(event)
    events.sort(key=lambda event: (event.start, event.end))
    names = {}
    for trace in traces:
        names.update(trace.process_names)
    return api.ParsedTrace(
        events,
        [event.start for event in events],
        names,
        set().union(*(trace.hardware_pids for trace in traces)),
        sum(t.complete_event_count for t in traces),
    )


def rank_selections(logs, pid, operator):
    """Read executor and engine evidence from the measured backend only."""
    records, engines = [], []
    for log in sorted(logs.rglob(f"plog-{pid}_*.log")):
        with log.open(encoding="utf-8", errors="replace") as stream:
            for line_number, line in enumerate(stream, 1):
                if NEGOTIATION_COMM_RE.search(line):
                    continue
                match = SELECTED_ALGORITHM_RE.search(line)
                if match and match["operator"] == operator:
                    engines.append(
                        (int(match["data_size"]), (match["engine"] or "").upper())
                    )
                record = ccu_algorithm_record_from_log_line(pid, line_number, line, log)
                if record is not None and record.operator in (None, operator):
                    records.append(record)
    records.sort(
        key=lambda r: (
            r.timestamp is None,
            r.timestamp or Decimal(0),
            r.line_number,
            str(r.log_path),
        )
    )
    return records, engines


def non_ccu_sizes(engines, points, operator, ranks, calls_per_size):
    """Identify fallback points only from a complete, ordered selector plan."""
    ccu_engines = {"CCU", "CCU_SCHED", "CCU_MS", "CCU_SCHED_ONLY", "CCU_MS_ONLY"}
    other_engines = {
        "AICPU_TS",
        "AICPU",
        "HOSTCPU_TS",
        "HOSTCPU",
        "AIV",
        "AIV_ONLY",
        "AIV_URMA",
    }
    if not any(engine in other_engines for _, engine in engines):
        return frozenset()
    observed, selected = [], []
    for size, group in groupby(engines, key=lambda item: item[0]):
        names = [engine for _, engine in group]
        if len(names) not in (1, calls_per_size) or len(set(names)) != 1:
            raise api.AnalysisError(
                f"ambiguous HCCL selector coverage for input size {size}"
            )
        if names[0] not in ccu_engines | other_engines:
            raise api.AnalysisError(f"unknown HCCL execution engine {names[0]!r}")
        observed.append(size)
        selected.append(names[0])
    if not matches_selector_sizes(observed, points, operator, ranks):
        raise api.AnalysisError(
            "HCCL selector input sizes differ from the measured plan"
        )
    return frozenset(
        size for size, engine in zip(points, selected) if engine in other_engines
    )


def parse_rank(
    profile, options, points, has_check, reader, *, fallback_sizes=frozenset()
):
    """Keep the old raw/CCU timing and measured-call selection unchanged."""
    if options["engine"] == "aicpu_ts":
        task = api.ProfileParseTask(
            profile.device_id,
            profile,
            tuple(points),
            options["warmup"],
            options["iterations"],
            options["ranks"],
            has_check,
        )
        device, _ = api.raw_profile_device_dir(profile.raw_profile_root)
        nodes, operations, flags = api.parse_raw_aicpu_records(device)
        events, count, diagnostics = api.parse_raw_stars_events(device)
        try:
            offset = api.raw_device_time_to_epoch_offset_us(
                profile.raw_profile_root, device
            )
        except api.AnalysisError as error:
            diagnostics.append(str(error))
            offset = None
        result = old.parse_raw_hccl_profile(
            task, nodes, operations, flags, events, count, diagnostics, offset
        )
        return result.samples, asdict(result.audit), result.diagnostics
    trace = merged_trace(reader, profile.raw_profile_root)
    samples, windows, audit = ccu.parse_ccu_profile(
        profile,
        trace,
        profile.operator,
        profile.dtype,
        points,
        options["warmup"],
        options["iterations"],
        options["ranks"],
        has_check,
        hccl_non_ccu_sizes=fallback_sizes,
    )
    details = asdict(audit)
    details["covered_sizes"] = sorted(windows)
    details["non_ccu_sizes"] = sorted(fallback_sizes)
    diagnostics = []
    if audit.status != "PASS":
        diagnostics.append(
            f"rank {profile.device_id}: cannot attribute {audit.kernel_count} CCU "
            f"windows to {audit.expected_kernel_count} expected calls"
        )
    return samples, details, diagnostics


def analyze(directory, options, points, *, profiling, msprof=None, execution_code=0):
    directory = Path(directory)
    output = directory / "hccl_analysis"
    output.mkdir(exist_ok=True)
    operator, dtype = OPERATORS[options["op"]], options["dtype"]
    audit = {
        "source": "hccl_api_test@" + old.SOURCE_COMMIT,
        "options": options,
        "sizes": points,
        "rank_audits": [],
        "issues": [],
        "inputs": {},
    }
    cases = [
        {
            "baseline_case_id": hashlib.sha256(
                json.dumps([options, point], sort_keys=True).encode()
            ).hexdigest(),
            "requested_bytes": point,
            "options": options,
            "performance_valid": False,
            "profiling_valid": False,
            "metrics": {},
            "source": str(directory),
            "shape_comparison": "standard_hccl_test_shape_not_independently_reported",
        }
        for point in points
    ]
    by_size = {case["requested_bytes"]: case for case in cases}
    cluster = json.loads((directory / "cluster_summary.json").read_text())
    execution_valid = execution_code == 0 and cluster["status"] == "PASS"
    audit["execution"] = {
        "returncode": execution_code,
        "status": cluster["status"],
        "transport_errors": cluster.get("transport_errors", []),
        "failed_ranks": cluster.get("failed_ranks", []),
        "identity_errors": cluster.get("identity_errors", []),
        "summary": str(directory / "cluster_summary.json"),
    }
    root = directory / "collected/ranks"
    rank0 = root / "rank_000000/stdout.log"
    stdout = (
        rank0.read_text(encoding="utf-8", errors="replace") if rank0.is_file() else ""
    )
    if rank0.is_file():
        audit["inputs"][str(rank0)] = hashlib.sha256(rank0.read_bytes()).hexdigest()
    # The old shell contributes these headings before appending rank-0 output.
    printed = output / "prof_hccl.txt"
    printed.write_text(
        "================ HCCL {} ================\n================ {} ================\n".format(
            dtype, operator
        )
        + stdout,
        encoding="utf-8",
    )
    catalog = old.collect_hccl_print_results(output, [operator])
    audit["printed_results"] = [
        {
            "operator": op,
            "dtype": dt,
            "bytes": length,
            "comm_us": values[0],
            "comm_gbps": values[1],
        }
        for (op, dt, length), values in sorted(catalog.values.items())
    ]
    checked = catalog.check_call_by_group.get((operator, dtype), True)
    for point in points:
        values = catalog.values.get((operator, dtype, point))
        if values is not None and execution_valid:
            by_size[point]["metrics"].update(
                hccl_comm_us=values[0], hccl_comm_gbps=values[1]
            )
            by_size[point]["performance_valid"] = True
            by_size[point]["validation_enabled"] = checked
        elif not execution_valid:
            by_size[point]["error"] = "HCCL execution failed; see " + str(
                directory / "cluster_summary.json"
            )
        else:
            by_size[point]["error"] = (
                "no successful HCCL printed row for {} bytes/{}; stdout: {}".format(
                    point, dtype, rank0
                )
            )
            audit["issues"].append(by_size[point]["error"])
    unexpected = sorted(
        key[2]
        for key in catalog.values
        if key[:2] == (operator, dtype) and key[2] not in by_size
    )
    if unexpected:
        audit["issues"].append(
            "printed sizes differ from requested plan: " + str(unexpected)
        )
    if not execution_valid:
        audit["issues"].append("MPI/rank execution did not complete successfully")
    if not profiling:
        save(output / "audit.json", audit)
        return cases
    reader = DeviceReader(
        options["engine"],
        operator,
        dtype,
        options["ranks"],
        msprof,
        output / "export_work",
    )
    profiles = []
    rank_logs = {}
    devices = set()
    for rank in range(options["ranks"]):
        rank_dir = root / ("rank_%06d" % rank)
        try:
            manifest = json.loads((rank_dir / "manifest.json").read_text())
            paths = sorted(
                path
                for path in (rank_dir / "profiling").rglob("PROF_*")
                if path.is_dir()
            )
            if len(paths) != 1:
                raise api.AnalysisError(
                    "HCCL rank must own exactly one PROF collector; found "
                    + str(len(paths))
                )
            path = paths[0]
            pid, _ = api.raw_profile_process_info(path)
            if pid != manifest["backend_pid"]:
                raise api.AnalysisError("HCCL collector PID differs from rank backend")
            _, device = api.raw_profile_device_dir(path)
            identity = (manifest["node_index"], device)
            if identity in devices:
                raise api.AnalysisError(
                    "multiple HCCL ranks claim the same physical device"
                )
            devices.add(identity)
            profiles.append(
                api.ProfileFile(
                    "hccl",
                    rank,
                    path / "host/info.json",
                    None,
                    operator=operator,
                    dtype=dtype,
                    raw_profile_root=path,
                    local_device_id=device,
                    node_key=str(manifest["node_index"]),
                    execution_scope=str(directory),
                    sync_mode="mpi",
                )
            )
            rank_logs[rank] = (rank_dir / "logs", pid)
        except (OSError, ValueError, KeyError, api.AnalysisError) as error:
            audit["issues"].append("rank {}: {}".format(rank, error))
    if options["engine"] != "aicpu_ts":
        reader.prepare_exports([p.raw_profile_root for p in profiles])
    samples = []
    accepted_ranks = set()
    fallback_by_rank = {}
    algorithm_observations = defaultdict(dict)
    calls_per_size = options["warmup"] + options["iterations"] + int(checked)
    for profile in profiles:
        try:
            fallback_sizes = frozenset()
            if options["engine"] != "aicpu_ts":
                logs, pid = rank_logs[profile.device_id]
                records, engines = rank_selections(logs, pid, operator)
                fallback_sizes = non_ccu_sizes(
                    engines, points, operator, options["ranks"], calls_per_size
                )
            found, rank_audit, diagnostics = parse_rank(
                profile, options, points, checked, reader, fallback_sizes=fallback_sizes
            )
            audit["rank_audits"].append(rank_audit)
            audit["issues"].extend(diagnostics)
            if rank_audit["status"] != "PASS":
                continue
            samples.extend(found)
            accepted_ranks.add(profile.device_id)
            if options["engine"] != "aicpu_ts":
                fallback_by_rank[profile.device_id] = fallback_sizes
                inferred = infer_ccu_log_algorithms(
                    profile,
                    [point for point in points if point not in fallback_sizes],
                    records,
                    calls_per_size,
                    ranks=options["ranks"],
                )
                for point in points:
                    algorithm_observations[point][profile.device_id] = inferred.get(
                        point
                    )
        except (OSError, ValueError, KeyError, api.AnalysisError) as error:
            audit["issues"].append("rank {}: {}".format(profile.device_id, error))
    observations = defaultdict(lambda: defaultdict(lambda: defaultdict(dict)))
    groups = defaultdict(list)
    for sample in samples:
        groups[sample.data_size].append(sample)
        if sample.kernel_start_wall_us is not None:
            if sample.first_communication_start is None:
                continue
            key = (
                str(directory),
                operator,
                dtype,
                "hccl",
                sample.data_size,
                options["ranks"],
            )
            observations[key][sample.measured_iteration][
                str(sample.device_id // options["devices_per_node"])
            ][sample.device_id] = sample.kernel_start_wall_us + (
                sample.first_communication_start - sample.kernel_start
            )
    skews = (
        api.build_start_skews(observations, options["ranks"], options["iterations"])
        if len(accepted_ranks) == options["ranks"]
        else {}
    )
    for point, case in by_size.items():
        found = groups[point]
        complete = (
            len(accepted_ranks) == options["ranks"]
            and len(found) == options["ranks"] * options["iterations"]
        )
        case["profiling_valid"] = complete and execution_valid
        non_ccu = (
            options["engine"] != "aicpu_ts"
            and len(fallback_by_rank) == options["ranks"]
            and all(point in excluded for excluded in fallback_by_rank.values())
        )
        if non_ccu and execution_valid:
            # Every rank positively identified the same non-CCU point.
            case["profiling_valid"] = True
            case["not_applicable_metrics"] = [
                "hccl_skew_p95_us",
                "hccl_skew_max_us",
                "hccl_cross_node_p95_us",
                "hccl_cross_node_max_us",
                "hccl_loopgroup_us",
            ]
        skew = skews.get((operator, dtype, "hccl", point, options["ranks"]))
        if skew is not None and case["profiling_valid"]:
            case["metrics"].update(
                hccl_skew_p95_us=skew.node_local_p95_us,
                hccl_skew_max_us=skew.node_local_max_us,
            )
            if skew.cross_node_residual_p95_us is not None:
                case["metrics"].update(
                    hccl_cross_node_p95_us=skew.cross_node_residual_p95_us,
                    hccl_cross_node_max_us=skew.cross_node_residual_max_us,
                )
        elif complete:
            case["profiling_valid"] = False
        loopgroups = [
            s.hccl_loopgroup_us for s in found if s.hccl_loopgroup_us is not None
        ]
        if loopgroups and case["profiling_valid"]:
            case["metrics"]["hccl_loopgroup_us"] = float(
                sum(loopgroups, Decimal(0)) / len(loopgroups)
            )
        algorithms = algorithm_observations.get(point, {})
        names = set(algorithms.values())
        if (
            len(algorithms) == options["ranks"]
            and len(names) == 1
            and None not in names
        ):
            case["metrics"]["hccl_algorithm"] = next(iter(names))
    audit["algorithm_observations"] = dict(algorithm_observations)
    audit["exports"] = reader.exports
    audit["timings"] = reader.timings
    with (output / "samples.jsonl").open("w", encoding="utf-8") as stream:
        for sample in samples:
            stream.write(json.dumps(asdict(sample), default=str) + "\n")
    save(output / "audit.json", audit)
    return cases


# Copied from hccl_api_test aa635b3, infer_ccu_log_algorithms.
# HCCL collectors are whole-process captures, so API entry-sidecar filtering
# is omitted; records are already scoped to one verified rank PID.
def infer_ccu_log_algorithms(
    profile: Any,
    sizes: Sequence[int],
    algorithm_logs: Any,
    calls_per_size: int,
    align_candidates: Sequence[tuple[int, int]] = (),
    *,
    ranks: int | None = None,
) -> dict[int, str | None]:
    """Infer real CCU executors from final KFC/selector PLOG records."""
    inferred = {data_size: None for data_size in sizes}
    records = list(algorithm_logs)
    if not records:
        return inferred
    # Validate the complete key sequence before translating input bytes.
    # A per-rank AllGather size can equal another point's total receive size.
    explicit_records = {}
    for record in records:
        if record.data_size is not None:
            explicit_records.setdefault(record.data_size, []).append(record)
    if not matches_selector_sizes(
        list(explicit_records), sizes, profile.operator, ranks
    ):
        explicit_records.clear()
    blocked_sizes: set[int] = set()
    for data_size, size_records in zip(sizes, explicit_records.values()):
        algorithms = {record.algorithm for record in size_records}
        if len(algorithms) == 1:
            inferred[data_size] = next(iter(algorithms))
            continue
        blocked_sizes.add(data_size)
        api.log_message(
            "WARNING",
            f"{profile.path_type} device {profile.device_id}: CCU selector "
            f"records disagree for data size {data_size}: "
            f"{sorted(algorithms)}; algorithm is left blank",
        )
    # Never reinterpret a mismatching size as an anonymous positional record.
    for source in (
        "mc2-tiling",
        "kfc",
        "base-selector",
        "graph-mode",
        "resource",
        "selector",
        "engine-ctx",
    ):
        source_records = [
            record
            for record in records
            if record.source == source and record.data_size is None
        ]
        if source == "engine-ctx":
            # Each collective produces multiple HcclEngineCtxCreate lines
            # (workspace, scratch, comParam, …) sharing one algorithm.
            # Collapse consecutive identical algorithms into one record per
            # collective so the ordered inference can partition by data size.
            deduped: list[CcuAlgorithmLogRecord] = []
            last_algorithm: str | None = None
            for record in source_records:
                if record.algorithm != last_algorithm:
                    deduped.append(record)
                    last_algorithm = record.algorithm
            source_records = deduped
        # Direct acquisition produces one algorithm-selection record per data
        # size, while aclnn/HCCL select once per collective call.
        ordered = infer_ordered_ccu_algorithms(
            source_records, sizes, calls_per_size, align_candidates
        )
        for data_size, algorithm in ordered.items():
            if data_size not in blocked_sizes and inferred[data_size] is None:
                inferred[data_size] = algorithm
    return inferred
