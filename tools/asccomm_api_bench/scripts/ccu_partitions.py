# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Isolate each CCU entry's capture using the native planner, launcher and analyzers."""

import copy
import hashlib
import json
import time
from pathlib import Path

from ccu_probe_retry import single_entry_arguments
from report import SUCCESS, build_report, read_records, write_report

SMALL_MAX_BYTES = 8 * 1024 * 1024
RECORD_BUDGET = 10000
SMALL_RECORD_BOUND = 5000
REFERENCE_LAUNCHES = 30
POLICY = "single_entry_per_rank_capture_v2"


def read(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def save(path, value):
    path = Path(path)
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(
        json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n",
        encoding="utf-8",
    )
    temporary.replace(path)


def should_partition(args, environment):
    return (
        args.native_backend
        and args.native_profile == "ccu"
        and args.native_profiling
        and args.ccu_probes
        and environment.get("MC2_BENCH_CCU_CAPTURE_MODE", "entry") == "run"
        and not args.query_only
        and not args.dry_run
        and environment.get("MC2_BENCH_CCU_PARTITION_DISABLE", "0") != "1"
        and not any(
            getattr(args, flag, False)
            for flag in (
                "ccu_plan_only",
                "ccu_partition_child",
                "ccu_probe_retry_child",
            )
        )
    )


def make_partitions(records):
    """Give each size/algorithm entry an independent collector on every rank.

    Keep empirical record estimates for diagnostics, never use observed counts
    from a lossy capture. All entries stand alone, including small sizes.
    """
    metadata = records[0]["metadata"]
    launches = int(metadata["warmup"]) + int(metadata["iterations"])
    if launches <= 0:
        raise ValueError("partition plan must have positive launch count")
    entries = sorted(
        (
            r["entry"]
            for r in records
            if r["type"] == "plan" and r["entry"]["kind"] == "supported"
        ),
        key=lambda e: (e["algorithm"], e["requested_bytes"], e["id"]),
    )
    groups = []
    for entry in entries:
        small = entry["requested_bytes"] <= SMALL_MAX_BYTES
        bound = (
            (SMALL_RECORD_BOUND * launches + REFERENCE_LAUNCHES - 1)
            // REFERENCE_LAUNCHES
            if small
            else None
        )
        groups.append(
            {
                "entries": [entry],
                "estimated_records": bound,
                "expected_api_launches_per_rank": launches,
                "reason": "single_entry_capture",
            }
        )
    return groups


def partition_arguments(arguments, group):
    entries = group["entries"]
    if len(entries) != 1:
        raise ValueError(
            "CCU capture partition must contain exactly one size/algorithm entry"
        )
    return single_entry_arguments(arguments, entries[0])


def complete_plan(run_dir, cluster):
    """Validate the real C++ plan without treating planned rows as measurements."""
    records_path = Path(run_dir) / "collected/ranks/rank_000000/records.jsonl"
    if not records_path.is_file():
        return {"status": "FAIL", "error": "planning produced no rank-zero records"}
    records = read_records(records_path)
    summary = build_report(records)[2]
    failed = (
        cluster["status"] != "PASS"
        or records[0].get("metadata", {}).get("plan_only") != "true"
        or summary["incomplete_queries"]
        or summary["query_failed"]
        or summary["missing_plan"]
        or summary["failures"]
    )
    return {
        "status": "FAIL" if failed else "PASS",
        "scope": "cached_query_and_plan"
        if cluster.get("plan_cache", {}).get("status") == "hit"
        else "query_and_plan_only",
        "records": str(records_path),
    }


def effective_source(run_dir):
    report = Path(run_dir) / "report"
    selected = report / "selected_records.jsonl"
    records_path = (
        selected
        if selected.is_file()
        else Path(run_dir) / "profile_analysis/enriched_records.jsonl"
    )
    audit_path = (
        report / "selected_profiling_audit.json"
        if selected.is_file()
        else Path(run_dir) / "profile_analysis/profiling_audit.json"
    )
    audit = read(audit_path)
    sha256 = digest(records_path)
    if audit.get("enriched_records_sha256") != sha256:
        raise ValueError("partition records differ from their profiling audit")
    records = read_records(records_path)
    build_report(records)
    return (
        records,
        audit,
        {
            "run_id": read(Path(run_dir) / "cluster_summary.json")["run_id"],
            "records": str(records_path),
            "records_sha256": sha256,
            "audit": str(audit_path),
            "audit_sha256": digest(audit_path),
        },
    )


def merge_partition(parent, group, run_dir, combined, coverage, sources):
    records, audit, source = effective_source(run_dir)
    for field in ("op", "engine", "dtype", "reduce", "ranks", "devices_per_node"):
        if records[0]["options"].get(field) != parent["options"].get(field):
            raise ValueError("partition changed scenario: " + field)
    for field in (
        "warmup",
        "iterations",
        "measurement_mode",
        "commit_delay_nops",
        "query_source",
        "query_stub",
    ):
        if records[0]["metadata"].get(field) != parent["metadata"].get(field):
            raise ValueError("partition changed measurement setting: " + field)
    expected = {(e["requested_bytes"], e["algorithm"]): e for e in group["entries"]}
    planned = {
        (r["entry"]["requested_bytes"], r["entry"]["algorithm"])
        for r in records
        if r["type"] == "plan"
    }
    if planned != set(expected):
        raise ValueError("partition executed a different plan")
    measured = [r for r in records if r["type"] == "result"]
    if len(measured) != len(expected) or {
        (r["entry"]["requested_bytes"], r["entry"]["algorithm"]) for r in measured
    } != set(expected):
        raise ValueError("partition is missing or duplicates a planned result")
    counts = {
        (e["entry_id"], e["batch"]): e
        for e in audit.get("ccu_probes", {}).get("entries", [])
    }
    updates, new_coverage = [], []
    for result in measured:
        entry = expected[
            (result["entry"]["requested_bytes"], result["entry"]["algorithm"])
        ]
        original_key = result["entry"]["id"], result["batch"]
        if result.get("status") in SUCCESS and (
            original_key not in counts
            or counts[original_key].get("expected_samples")
            != parent["options"]["ranks"] * int(parent["metadata"]["iterations"])
        ):
            raise ValueError("partition changed expected probe sample count")
        value = copy.deepcopy(result)
        value.update(job_id=parent["job_id"], entry=copy.deepcopy(entry))
        value["partition_source"] = dict(
            source, entry_id=original_key[0], batch=original_key[1]
        )
        updates.append(value)
        if original_key in counts:
            new_coverage.append(dict(counts[original_key], entry_id=entry["id"]))
    combined.extend(updates)
    coverage.extend(new_coverage)
    sources.append(source)
    return records[0]["metadata"], audit.get("profiling_association_verified") is True


def launch_partitioned(args, environment, backend_args, run):
    started = time.monotonic()
    preparation = copy.copy(args)
    preparation.ccu_plan_only = True
    if run(preparation, dict(environment), backend_args) != 0:
        return 1
    preparation_seconds = time.monotonic() - started
    root = args.output_dir
    original = read_records(root / "collected/ranks/rank_000000/records.jsonl")
    parent = original[0]
    groups = make_partitions(original)
    cluster = read(root / "cluster_summary.json")
    parent_id = cluster["run_id"]
    path = root / "ccu_partitions.json"
    history = {
        "schema_version": 1,
        "policy": POLICY,
        "capture_scope": "one_size_and_algorithm_per_rank_run",
        "status": "running",
        "run_id": parent_id,
        "preparation_seconds": preparation_seconds,
        "plan_cache": cluster.get("plan_cache", {"status": "not_used"}),
        "record_budget": RECORD_BUDGET,
        "record_budget_scope": "per_rank_capture",
        "record_estimate_source": "user_empirical_small_upper_bound",
        "launch_count_scope": "warmup_plus_measured_API_launches_per_rank_not_mission_count",
        "plan_records_sha256": digest(
            root / "collected/ranks/rank_000000/records.jsonl"
        ),
        "partitions": [],
    }
    save(path, history)
    print(
        "CCU capture partitions: {} measurement runs (one data point and one algorithm per run); "
        "later runs reuse the build. record={}".format(len(groups), path),
        flush=True,
    )
    combined = copy.deepcopy(original)
    metadata = combined[0].setdefault("metadata", {})
    metadata.pop("plan_only", None)
    coverage, sources, errors = [], [], []
    verified = bool(groups)
    for index, group in enumerate(groups):
        child = copy.copy(preparation)
        child.ccu_plan_only = False
        child.ccu_partition_child = True
        child.partition_context = {
            "parent_run_id": parent_id,
            "index": index,
            "entry_ids": [e["id"] for e in group["entries"]],
        }
        child.skip_build = True
        child.records = None
        child.output_dir = root / "partitions" / ("part_%06d" % index)
        item = dict(
            group,
            index=index,
            run_dir=str(child.output_dir),
            skip_build=True,
            status="running",
        )
        history["partitions"].append(item)
        save(path, history)
        tick = time.monotonic()
        print(
            "CCU partition {}/{}: bytes={} algorithm={} estimated_records={}".format(
                index + 1,
                len(groups),
                [e["requested_bytes"] for e in group["entries"]],
                group["entries"][0]["algorithm"],
                group["estimated_records"]
                if group["estimated_records"] is not None
                else "large_singleton",
            ),
            flush=True,
        )
        try:
            status = run(
                child, dict(environment), partition_arguments(backend_args, group)
            )
            child_cluster = read(child.output_dir / "cluster_summary.json")
            if any(
                "launcher interrupted" in s
                for s in child_cluster.get("transport_errors", [])
            ):
                raise KeyboardInterrupt
            child_metadata, associated = merge_partition(
                parent, group, child.output_dir, combined, coverage, sources
            )
            for key, value in child_metadata.items():
                if key not in {"ccu_probes", "ccu_probe_retry_audit", "plan_only"}:
                    metadata[key] = value
            item["source"] = sources[-1]
            item["status"] = (
                "PASS"
                if status == 0 and child_cluster["status"] == "PASS" and associated
                else "FAIL"
            )
            verified = verified and associated
            if item["status"] != "PASS":
                errors.append(
                    "partition %d failed execution or profiling checks" % index
                )
        except KeyboardInterrupt:
            item["status"] = "interrupted"
            errors.append("partition launch interrupted")
            verified = False
            break
        except Exception as exc:
            item.update(status="FAIL", error=str(exc))
            errors.append("partition %d: %s" % (index, exc))
            verified = False
        finally:
            item["elapsed_seconds"] = time.monotonic() - tick
            save(path, history)
    if errors:
        combined.append(
            {
                "schema_version": parent["schema_version"],
                "type": "failure",
                "job_id": parent["job_id"],
                "stage": "ccu_partitions",
                "ret": 1,
                "error": "; ".join(errors),
            }
        )
    metadata.update(execution_layout="ccu_partitioned_runs", partition_audit=str(path))
    configuration = dict(read(root / "launch_manifest.json")["ccu_probes"])
    # The preparation run disables capture at runtime; report the requested
    # measurement configuration here, with each child's actual manifest retained.
    configuration.update(
        profiling_mode=environment.get("PROFILING_MODE", "true"),
        profiling_options=environment.get("PROFILING_OPTIONS", '{"task_time":"l1"}'),
    )
    metadata["ccu_probes"] = {
        "requested": True,
        "configuration": configuration,
        "entries": coverage,
    }
    report_dir = root / "report"
    report_dir.mkdir(exist_ok=True)
    records_path = report_dir / "partitioned_records.jsonl"
    records_path.write_text(
        "".join(
            json.dumps(r, ensure_ascii=False, allow_nan=False) + "\n" for r in combined
        ),
        encoding="utf-8",
    )
    audit_path = report_dir / "partitioned_profiling_audit.json"
    audit = {
        "run_id": parent_id,
        "sources": sources,
        "ccu_probes": metadata["ccu_probes"],
        "issues": errors,
        "profiling_association_verified": verified and not errors,
        "enriched_records_sha256": digest(records_path),
    }
    save(audit_path, audit)
    summary = write_report(combined, report_dir)
    passed = not summary["failed"] and not errors
    summary.update(
        cluster_status="PASS" if passed else "FAIL",
        profiling_association_verified=audit["profiling_association_verified"],
        profiling_audit=str(audit_path),
        enriched_records_sha256=audit["enriched_records_sha256"],
        partition_audit=str(path),
    )
    save(report_dir / "summary.json", summary)
    cluster.update(
        status="PASS" if passed else "FAIL",
        audit_scope="partitioned_native_runs",
        partition_audit=str(path),
        device_execution_verified=bool(groups) and passed,
        profiling_association_verified=audit["profiling_association_verified"],
        report={"status": "PASS" if passed else "FAIL", "directory": str(report_dir)},
    )
    save(root / "cluster_summary.json", cluster)
    history.update(
        status=cluster["status"],
        errors=errors,
        elapsed_seconds=time.monotonic() - started,
    )
    save(path, history)
    from console_report import print_native_report

    phase_path = root / "phase_timings.json"
    if phase_path.is_file():
        phases = read(phase_path)
        phases.update(
            status=cluster["status"],
            elapsed_seconds=history["elapsed_seconds"],
            scope="partitioned_native_runs",
        )
        phases["phases"].append(
            {
                "phase": "partition_execution_and_merge",
                "start_seconds": preparation_seconds,
                "elapsed_seconds": history["elapsed_seconds"] - preparation_seconds,
            }
        )
        save(phase_path, phases)
        cluster["phase_timings"] = phases
        save(root / "cluster_summary.json", cluster)

    print(
        "CCU partition final summary: {}, successful measurement runs={}/{}".format(
            cluster["status"],
            sum(p["status"] == "PASS" for p in history["partitions"]),
            len(groups),
        ),
        flush=True,
    )
    print_native_report(report_dir, summary)
    print("Report: " + str(report_dir / "report.csv"), flush=True)
    return 0 if passed else 1
