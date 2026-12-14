# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------

"""Recollect low-coverage CCU probe entries through the existing native launcher.

Each attempt is a separate single-size, single-request MPI job. Selection uses
complete sample counts, never timing. Original captures/audits stay immutable; the
final report selects a complete result record and records its source job.
"""

import copy
import hashlib
import json
import time
from pathlib import Path

from report import SUCCESS, build_report, read_records, write_report
from profiling import ccu_probe_policy as policy

MAX_ATTEMPTS = 3
MIN_COMPLETE_PCT = policy.MIN_COMPLETE_PCT
PROBE_FIELDS = policy.PROBE_FIELDS


def _hash(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def _write(path, value):
    path = Path(path)
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(
        json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )
    temporary.replace(path)


def _key(record):
    return record["entry"]["id"], record["batch"]


def _coverage(audit):
    return {
        (item["entry_id"], item["batch"]): item
        for item in audit.get("ccu_probes", {}).get("entries", [])
    }


def _has_probes(record, coverage):
    return (
        record.get("status") in SUCCESS
        and record.get("ret") == 0
        and policy.assess(record.get("metrics", {}), coverage)["stages_valid"]
    )


def _enough_probes(record, coverage):
    return (
        _has_probes(record, coverage)
        and policy.assess(record.get("metrics", {}), coverage)["accepted"]
    )


def _legacy_coverage_issue(issue):
    """Recognize only coverage failures emitted before probe/base separation."""
    return issue.get("stage") == "ccu_probes" and (
        issue.get("error") == "CCU profiling has no complete five-stage samples"
        or issue.get("error")
        == "CCU probe coverage below 50% or five-stage metrics invalid after retries"
    )


def single_entry_arguments(arguments, entry):
    """Keep runtime/query settings, replacing only size/step/algorithm options."""
    result, index = [], 0
    while index < len(arguments):
        argument = arguments[index]
        key, separator, _value = argument.partition("=")
        if key in {"-b", "-e", "-f", "-i", "--alg"}:
            index += 1 if separator else 2
        else:
            result.append(argument)
            index += 1
    return result + [
        "-b",
        str(entry["requested_bytes"]),
        "-e",
        str(entry["requested_bytes"]),
        "--alg",
        entry["algorithm"],
    ]


def _source(run_dir):
    records_path = run_dir / "profile_analysis/enriched_records.jsonl"
    audit_path = run_dir / "profile_analysis/profiling_audit.json"
    audit = _json(audit_path)
    digest = _hash(records_path)
    if digest != audit.get("enriched_records_sha256"):
        raise ValueError("CCU retry source differs from its profiling audit")
    records = read_records(records_path)
    build_report(records)
    return (
        records,
        audit,
        {
            "records": str(records_path),
            "records_sha256": digest,
            "audit": str(audit_path),
            "audit_sha256": _hash(audit_path),
        },
    )


def _replacement(parent_job, target, run_dir, parent_run_id, expected_samples):
    cluster = _json(run_dir / "cluster_summary.json")
    if cluster.get("status") != "PASS" or cluster.get("run_id") == parent_run_id:
        raise ValueError("single-size retry did not complete as a fresh successful job")
    records, audit, source = _source(run_dir)
    if audit.get("profiling_association_verified") is not True:
        raise ValueError("single-size retry has unverified profiling association")
    job = records[0]
    for field in ("op", "engine", "dtype", "reduce", "ranks", "devices_per_node"):
        if job["options"].get(field) != parent_job["options"].get(field):
            raise ValueError("single-size retry changed scenario field: " + field)
    for field in (
        "warmup",
        "iterations",
        "measurement_iterations",
        "measurement_mode",
        "commit_delay_nops",
        "execution_source",
        "timing_source",
        "query_source",
        "query_stub",
    ):
        if job.get("metadata", {}).get(field) != parent_job.get("metadata", {}).get(
            field
        ):
            raise ValueError("single-size retry changed measurement setting: " + field)
    if job["lengths"] != [target["entry"]["requested_bytes"]]:
        raise ValueError("retry must measure exactly the failed byte size")
    results = [value for value in records if value["type"] == "result"]
    if (
        len(results) != 1
        or results[0]["entry"]["algorithm"] != target["entry"]["algorithm"]
    ):
        raise ValueError("retry must measure exactly the failed requested algorithm")
    selected = results[0]
    coverage = _coverage(audit).get(_key(selected), {})
    quality = policy.assess(selected.get("metrics", {}), coverage)
    if (
        selected.get("status") not in SUCCESS
        or selected.get("ret") != 0
        or quality["complete_samples"] > 0
        and not quality["stages_valid"]
    ):
        raise ValueError(
            "single-size retry has invalid execution or five-stage probe metrics"
        )
    if (
        type(expected_samples) is not int
        or coverage["expected_samples"] != expected_samples
    ):
        raise ValueError("single-size retry changed expected probe sample count")
    if selected.get("shape") != target.get("shape"):
        raise ValueError("single-size retry changed actual tensor shape")
    source.update(
        run_id=cluster["run_id"],
        entry_id=selected["entry"]["id"],
        batch=selected["batch"],
        coverage=coverage,
    )
    replacement = copy.deepcopy(selected)
    replacement.update(
        job_id=parent_job["job_id"],
        entry=copy.deepcopy(target["entry"]),
        batch=target["batch"],
    )
    replacement["retry_source"] = source
    return replacement, source


def attempt_timings(run_dir):
    """Keep diagnostics even for failed attempts; never change retry selection."""
    result = {}
    for filename, field in (
        ("phase_timings.json", "launcher"),
        ("profile_analysis/profiling_audit.json", "profiling"),
    ):
        path = run_dir / filename
        if not path.is_file() or path.is_symlink():
            continue
        try:
            value = _json(path)
            result[field] = (
                value
                if field == "launcher"
                else {
                    "timings": value.get("timings", {}),
                    "rank_host_timings": value.get("rank_host_timings", {}),
                    "exports": [
                        {
                            key: item[key]
                            for key in (
                                "source",
                                "status",
                                "copy_seconds",
                                "export_seconds",
                                "elapsed_seconds",
                                "error",
                            )
                            if key in item
                        }
                        for item in value.get("exports", [])
                    ],
                }
            )
        except (OSError, ValueError, TypeError, AttributeError) as exc:
            result[field] = {"diagnostic_error": str(exc)}
    return result


def retry_missing_probes(args, summary, backend_args, run_child):
    """Retry unavailable probes, retaining three attempts and a legacy shadow."""
    run_dir = Path(args.output_dir)
    records_path = run_dir / "profile_analysis/enriched_records.jsonl"
    audit_path = run_dir / "profile_analysis/profiling_audit.json"
    if not records_path.is_file() or not audit_path.is_file():
        return None
    records, audit, initial_source = _source(run_dir)
    coverage = _coverage(audit)
    candidates = [
        value
        for value in records
        if value["type"] == "result"
        and value.get("status") in SUCCESS
        and value.get("ret") == 0
        and _key(value) in coverage
    ]
    if not candidates:
        return None
    decisions = {}
    for value in candidates:
        quality = policy.assess(value.get("metrics", {}), coverage[_key(value)])
        decisions[_key(value)] = dict(
            entry_id=value["entry"]["id"],
            batch=value["batch"],
            requested_bytes=value["entry"]["requested_bytes"],
            algorithm=value["entry"]["algorithm"],
            initial_quality=quality,
            final_quality=quality,
            initial_complete_samples_by_rank=coverage[_key(value)].get(
                "complete_samples_by_rank", {}
            ),
            old_would_retry=quality["legacy_would_retry"],
            new_would_retry=quality["needs_retry"],
            legacy_result="not_observed"
            if quality["legacy_would_retry"]
            else "not_required",
            unobserved_legacy_attempts=list(range(1, MAX_ATTEMPTS + 1))
            if quality["legacy_would_retry"]
            else [],
            shadow_stop_after_two_no_improvement=None,
            stop_reason="accepted_original" if quality["accepted"] else "pending",
        )
    targets = [
        value for value in candidates if decisions[_key(value)]["new_would_retry"]
    ]
    report_dir = run_dir / "report"
    history_path = report_dir / "ccu_probe_retries.json"
    history = {
        "policy": policy.POLICY,
        "max_attempts": MAX_ATTEMPTS,
        "minimum_complete_pct": MIN_COMPLETE_PCT,
        "normal_complete_pct": policy.NORMAL_COMPLETE_PCT,
        "minimum_low_coverage_samples": policy.MIN_LOW_COVERAGE_SAMPLES,
        "early_stop_after_two_no_improvement_enabled": False,
        "startup_warmup_policy": "retry_child_no_wall_clock_floor",
        "initial_source": initial_source,
        "targets": len(targets),
        "recovered": 0,
        "improved": 0,
        "unresolved": len(targets),
        "attempts": [],
        "selections": [],
        "shadow_decisions": list(decisions.values()),
    }
    _write(history_path, history)
    if not targets:
        return None
    print(
        "CCU probe resampling: {} items, stop at 50% or at 25% with at least 10 complete samples; record={}".format(
            len(targets), history_path
        ),
        flush=True,
    )
    replacements = {}
    resolved = set()
    for target in targets:
        entry = target["entry"]
        key = _key(target)
        original_coverage = coverage[key]
        best_count = (
            original_coverage["complete_samples"]
            if _has_probes(target, original_coverage)
            else 0
        )
        best_source = None
        best_attempt = None
        best_quality = decisions[key]["initial_quality"]
        decision = decisions[key]
        consecutive_no_improvement = 0
        for attempt in range(1, MAX_ATTEMPTS + 1):
            started = time.monotonic()
            best_before = best_count
            child = copy.copy(args)
            child.output_dir = (
                run_dir
                / "retries"
                / ("entry_%06d" % entry["id"])
                / ("attempt_%d" % attempt)
            )
            child.skip_build = True
            child.records = None
            child.ccu_probe_retry_child = True
            child.retry_context = dict(
                parent_run_id=summary["run_id"], entry_id=entry["id"], attempt=attempt
            )
            item = dict(
                child.retry_context,
                requested_bytes=entry["requested_bytes"],
                algorithm=entry["algorithm"],
                run_dir=str(child.output_dir),
                status="running",
                startup_warmup_exempt=True,
                best_complete_samples_before=best_before,
            )
            history["attempts"].append(item)
            _write(history_path, history)
            print(
                "CCU probe resampling: bytes={} algorithm={} attempt={}/{}".format(
                    entry["requested_bytes"], entry["algorithm"], attempt, MAX_ATTEMPTS
                ),
                flush=True,
            )
            try:
                if run_child(child, single_entry_arguments(backend_args, entry)) != 0:
                    cluster_path = child.output_dir / "cluster_summary.json"
                    if cluster_path.is_file() and any(
                        "launcher interrupted" in message
                        for message in _json(cluster_path).get("transport_errors", [])
                    ):
                        raise KeyboardInterrupt
                    raise ValueError(
                        "single-size retry failed; see its cluster_summary.json"
                    )
                replacement, source = _replacement(
                    records[0],
                    target,
                    child.output_dir,
                    summary["run_id"],
                    original_coverage.get("expected_samples"),
                )
                candidate_coverage = source["coverage"]
                count = candidate_coverage["complete_samples"]
                item.update(
                    complete_samples=count,
                    expected_samples=candidate_coverage["expected_samples"],
                    complete_pct=100 * count / candidate_coverage["expected_samples"],
                    complete_samples_by_rank=candidate_coverage.get(
                        "complete_samples_by_rank", {}
                    ),
                    status="not_improved",
                )
                if count > best_count:
                    replacements[key] = replacement
                    best_count, best_source, best_attempt = count, source, attempt
                    best_quality = policy.assess(
                        replacement.get("metrics", {}), candidate_coverage
                    )
                    item["status"] = "improved"
                if best_source is not None and _enough_probes(
                    replacements[key], best_source["coverage"]
                ):
                    resolved.add(key)
                    history["recovered"] += 1
                    item["status"] = "recovered"
            except KeyboardInterrupt:
                item.update(
                    status="interrupted",
                    elapsed_seconds=time.monotonic() - started,
                    phase_timings=attempt_timings(child.output_dir),
                )
                decision["stop_reason"] = "interrupted"
                _write(history_path, history)
                raise
            except Exception as error:
                item.update(status="failed", error=str(error))
            consecutive_no_improvement = (
                0 if best_count > best_before else consecutive_no_improvement + 1
            )
            if (
                consecutive_no_improvement >= 2
                and decision["shadow_stop_after_two_no_improvement"] is None
            ):
                decision["shadow_stop_after_two_no_improvement"] = attempt
            item.update(
                elapsed_seconds=time.monotonic() - started,
                phase_timings=attempt_timings(child.output_dir),
                best_complete_samples_after=best_count,
                consecutive_no_improvement=consecutive_no_improvement,
                shadow_early_stop_would_trigger=consecutive_no_improvement >= 2,
                legacy_threshold_met=not best_quality["legacy_would_retry"],
            )
            decision.update(
                final_quality=best_quality,
                legacy_result="observed_attempts",
                legacy_recovery_observed=not best_quality["legacy_would_retry"],
                unobserved_legacy_attempts=list(range(attempt + 1, MAX_ATTEMPTS + 1))
                if best_quality["legacy_would_retry"]
                else [],
                recovered_after_shadow_stop=bool(
                    key in resolved
                    and decision["shadow_stop_after_two_no_improvement"] is not None
                    and attempt > decision["shadow_stop_after_two_no_improvement"]
                ),
                stop_reason="accepted_retry"
                if key in resolved
                else "attempt_limit"
                if attempt == MAX_ATTEMPTS
                else "continuing",
            )
            _write(history_path, history)
            if item["status"] == "recovered":
                print(
                    "CCU probe resampling reached target: bytes={} algorithm={} complete_samples={}/{}".format(
                        entry["requested_bytes"],
                        entry["algorithm"],
                        best_count,
                        original_coverage["expected_samples"],
                    ),
                    flush=True,
                )
                break
        else:
            print(
                "CCU probe resampling coverage still insufficient: bytes={} algorithm={} "
                "complete_samples={}/{}, keep regular performance and the best raw probes ({}), "
                "five stages not shown".format(
                    entry["requested_bytes"],
                    entry["algorithm"],
                    best_count,
                    original_coverage["expected_samples"],
                    best_count,
                ),
                flush=True,
            )
        if best_source is not None:
            history["selections"].append(
                dict(
                    entry_id=entry["id"],
                    batch=target["batch"],
                    attempt=best_attempt,
                    original_complete_samples=original_coverage.get("complete_samples"),
                    complete_samples=best_count,
                    threshold_met=key in resolved,
                    source=best_source,
                )
            )
    history["improved"] = len(replacements)
    history["unresolved"] = len(targets) - len(resolved)
    _write(history_path, history)
    remaining_issues = [
        issue
        for issue in audit.get("issues", [])
        if not (
            _legacy_coverage_issue(issue)
            and (issue.get("entry_id"), issue.get("batch")) in decisions
        )
    ]
    selected = []
    for value in records:
        if value["type"] == "result" and _key(value) in replacements:
            selected.append(replacements[_key(value)])
        elif (
            value["type"] == "failure"
            and value.get("stage") == "profiling"
            and value.get("error")
            == "profiling association or coverage failed; see profiling_audit.json"
            and not remaining_issues
            and audit.get("issues")
            and all(_legacy_coverage_issue(issue) for issue in audit["issues"])
        ):
            # Only remove the parser's generic issue record after all original
            # issues are accounted for. Other failure stages remain failures.
            continue
        else:
            selected.append(value)
    selected[0].setdefault("metadata", {})["ccu_probe_retry_audit"] = str(history_path)
    effective_coverage = copy.deepcopy(audit.get("ccu_probes", {}))
    effective_coverage["entries"] = [
        dict(
            replacements[(item["entry_id"], item["batch"])]["retry_source"]["coverage"],
            entry_id=item["entry_id"],
            batch=item["batch"],
        )
        if (item["entry_id"], item["batch"]) in replacements
        else item
        for item in effective_coverage.get("entries", [])
    ]
    selected_results = {
        _key(value): value for value in selected if value["type"] == "result"
    }
    for item in effective_coverage["entries"]:
        value = selected_results.get((item["entry_id"], item["batch"]))
        if value is not None and value.get("status") in SUCCESS:
            item["quality"] = policy.assess(value.get("metrics", {}), item)
            value["probe_quality"] = item["quality"]
    selected[0]["metadata"]["ccu_probes"] = effective_coverage
    build_report(selected)
    selected_path = report_dir / "selected_records.jsonl"
    selected_path.write_text(
        "".join(
            json.dumps(value, ensure_ascii=False, allow_nan=False) + "\n"
            for value in selected
        ),
        encoding="utf-8",
    )
    verified = not remaining_issues and (
        audit.get("profiling_association_verified") is True
        or bool(audit.get("issues"))
        and all(_legacy_coverage_issue(issue) for issue in audit["issues"])
    )
    composite_path = report_dir / "selected_profiling_audit.json"
    composite = {
        "initial_source": initial_source,
        "selections": history["selections"],
        "issues": remaining_issues,
        "original_issues": audit.get("issues", []),
        "ccu_probes": effective_coverage,
        "profiling_association_verified": verified,
        "enriched_records_sha256": _hash(selected_path),
    }
    _write(composite_path, composite)
    report_summary = write_report(selected, report_dir)
    report_summary.update(
        profiling_association_verified=verified,
        profiling_analysis_requested=True,
        profiling_audit=str(composite_path),
        cluster_status=summary["status"],
        enriched_records_sha256=composite["enriched_records_sha256"],
        ccu_probe_retries=str(history_path),
    )
    report_summary["failed"] = report_summary["failed"] or not verified
    _write(report_dir / "summary.json", report_summary)
    from console_report import print_native_report

    print("final report after CCU probe resampling: ", flush=True)
    print_native_report(report_dir, report_summary)
    print("Report: " + str(report_dir / "report.csv"), flush=True)
    return {
        "audit": str(history_path),
        "recovered": len(resolved),
        "improved": len(replacements),
        "unresolved": history["unresolved"],
        "profiling_association_verified": verified,
        "report": {
            "status": "FAIL" if report_summary["failed"] else "PASS",
            "directory": str(report_dir),
        },
        "analysis": {
            "returncode": 0 if verified else 1,
            "report_failed": report_summary["failed"],
            "audit_path": str(composite_path),
            "enriched_records": str(selected_path),
            "enriched_records_sha256": composite["enriched_records_sha256"],
            "profiling_association_verified": verified,
        },
    }
