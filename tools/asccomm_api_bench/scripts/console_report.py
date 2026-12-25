#!/usr/bin/env python3
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Display a native run's already validated report without inventing metrics."""

import csv
from collections import defaultdict
from decimal import Decimal
import io
import json
import math
from pathlib import Path
import sys
import unicodedata

from report import CCU_AUDIT_METRICS, COLUMN_LABELS, actual_algorithm_name


# Keep archived and machine-readable CSV headers stable. Early turn-end kernels
# can signal completion inside the algorithm interval, before Probe(1).
CCU_STAGE_LABELS = {
    "api_algorithm_us": "api算法执行段耗时(us)",
    "api_kfc_signal_us": "api KFC 算法后处理段耗时(us)",
}


def _cell(value):
    """Keep errors and CSV values on one terminal line, including control bytes."""
    return "".join(
        "\\x{:02x}".format(ord(character))
        if ord(character) < 32 or ord(character) == 127
        else character
        for character in str(value)
    )


def _display_width(value):
    return sum(
        0
        if unicodedata.combining(character)
        else 2
        if unicodedata.east_asian_width(character) in {"W", "F"}
        else 1
        for character in value
    )


def _csv_value(row, name):
    # Older archived reports use the internal English field names.
    return row.get(COLUMN_LABELS[name], row.get(name, "-"))


def _entry_description(entry):
    return "bytes={} algorithm={}".format(
        entry.get("requested_bytes", "-"), entry.get("algorithm") or "-"
    )


def _print_table(columns, values, output):
    rows = [[_cell(value) for value in row] for row in [columns, *values]]
    widths = [
        max(_display_width(row[index]) for row in rows) for index in range(len(columns))
    ]
    for index, row in enumerate(rows):
        print(
            "  ".join(
                value + " " * (width - _display_width(value))
                for value, width in zip(row, widths)
            ).rstrip(),
            file=output,
        )
        if index == 0:
            print("  ".join("-" * width for width in widths), file=output)


def _format_bytes(length):
    if isinstance(length, int) and length > 0:
        for unit, factor in (("G", 1024**3), ("M", 1024**2), ("K", 1024)):
            if length >= factor and length % factor == 0:
                return "{}{}".format(length // factor, unit)
        return "{}B".format(length)
    return str(length)


def _valid_comparison_value(record, metric_key):
    value = record.get("metrics", {}).get(metric_key)
    actual = record.get("actual_algorithm")
    public_name = actual_algorithm_name(record)
    confirmed = (
        record.get("status") in {"hit", "fallback"}
        or record.get("algorithm_observation", {}).get("confirmed") is True
    )
    if (
        record.get("status") not in {"hit", "fallback", "algorithm_unconfirmed"}
        or record.get("ret") != 0
        or not actual
        or not public_name
        or not confirmed
        or type(value) not in {int, float}
        or not math.isfinite(value)
        or value <= 0
    ):
        return None
    return actual, public_name, Decimal(str(value))


def _select_comparison_metric(groups, options):
    """Choose one consistent timing metric for the whole comparison table.

    CCU runs prefer api_algorithm_us (pure algorithm / execution-stage time
    from CCU probes) whenever it can compare at least two algorithms on some
    data size, falling back to api_comm_us when CCU probes are unavailable.
    """
    engine = (options or {}).get("engine")
    if engine in {"ccu_sched", "ccu_ms"}:
        for records in groups.values():
            requests = {
                record["entry"]["algorithm"]
                for record in records
                if record["entry"]["algorithm"]
            }
            if len(requests) < 2:
                continue
            valid_actuals = set()
            for record in records:
                parsed = _valid_comparison_value(record, "api_algorithm_us")
                if parsed is not None:
                    valid_actuals.add(parsed[0])
            if len(valid_actuals) >= 2:
                return "api_algorithm_us", "api纯算法耗时"
    return "api_comm_us", "api通信耗时"


def _print_algorithm_comparison(diagnostics, output, options=None):
    # One report already has a single op/engine/dtype/reduce/rank context.
    # Compare its final timing values, without deriving new timings.
    groups = defaultdict(list)
    for record in diagnostics:
        groups[record["entry"]["requested_bytes"]].append(record)
    metric_key, metric_label = _select_comparison_metric(groups, options)
    rows, notes = [], []
    has_partial = False
    has_duplicate_merged = False
    skipped_single = 0
    for length, records in sorted(groups.items()):
        requests = {
            record["entry"]["algorithm"]
            for record in records
            if record["entry"]["algorithm"]
        }
        if len(requests) < 2:
            continue
        measured = defaultdict(list)
        public_names = {}
        valid = 0
        for record in records:
            parsed = _valid_comparison_value(record, metric_key)
            if parsed is None:
                continue
            actual, public_name, value = parsed
            measured[actual].append((value, record["entry"]["algorithm"]))
            public_names[actual] = public_name
            valid += 1
        size_label = _format_bytes(length)
        coverage = str(valid) + "/" + str(len(records))
        duplicates = {name for name, values in measured.items() if len(values) > 1}
        conflicting = {
            name
            for name in duplicates
            if len({value for value, _ in measured[name]}) > 1
        }
        if conflicting:
            notes.append(
                "{}：重复实际算法 {} 耗时不同，请人工核对（未形成对比，覆盖 {}）".format(
                    size_label,
                    ", ".join(sorted({public_names[name] for name in conflicting})),
                    coverage,
                )
            )
            continue
        if len(measured) < 2:
            skipped_single += 1
            if duplicates:
                notes.append(
                    "{}：重复实际算法 {} 按同一算法处理，仅{}种有效算法（未形成对比，覆盖 {}）".format(
                        size_label,
                        ", ".join(sorted({public_names[name] for name in duplicates})),
                        len(measured),
                        coverage,
                    )
                )
            continue
        ranked = sorted(
            (values[0][0], public_names[name]) for name, values in measured.items()
        )
        best_time = ranked[0][0]
        best_names = [name for value, name in ranked if value == best_time]
        slower = [(value, name) for value, name in ranked if value > best_time]
        if slower:
            second_time = slower[0][0]
            second_names = [name for value, name in slower if value == second_time]
            gap = "-{:.1f}%".format(
                float((second_time - best_time) / second_time * Decimal(100))
            )
            second_label = ", ".join(second_names)
            second_time_str = str(second_time)
        else:
            second_label = "并列"
            second_time_str = str(best_time)
            gap = "0.0%"
        if valid < len(records):
            has_partial = True
            coverage += "*"
        if duplicates:
            has_duplicate_merged = True
        rows.append(
            (
                size_label,
                ", ".join(best_names),
                str(best_time),
                second_label,
                second_time_str,
                gap,
                coverage,
            )
        )
    if not rows and not notes and not skipped_single:
        return
    context_parts = [
        str(value)
        for value in (
            (options or {}).get("op"),
            (options or {}).get("dtype"),
        )
        if value
    ]
    prefix = " / ".join(context_parts) + "，" if context_parts else ""
    print(
        "\n同数据量算法对比（{}按 {} 升序）".format(prefix, metric_label),
        file=output,
    )
    if rows:
        _print_table(
            (
                "数据量",
                "最优算法",
                "最优耗时(us)",
                "次优算法",
                "次优耗时(us)",
                "领先幅度",
                "覆盖",
            ),
            rows,
            output,
        )
    if has_partial:
        print(
            "  * 部分数据量未覆盖全部候选，结论仅限已完成项（详见 diagnostics.json）。",
            file=output,
        )
    if has_duplicate_merged:
        print(
            "  注：部分数据量存在重复实际算法，已按同一算法合并参与对比。", file=output
        )
    if skipped_single:
        print(
            "  注：{} {} 个数据量有效算法不足 2 种，未形成对比。".format(
                "另有" if rows else "共", skipped_single
            ),
            file=output,
        )
    for note in notes:
        print("  " + _cell(note), file=output)


def _reasons(summary, diagnostics):
    reasons = []
    if summary.get("profiling_analysis_error"):
        reasons.append(
            "Profiling analysis failed: " + summary["profiling_analysis_error"]
        )
    for failure in summary.get("failures", []):
        reasons.append(
            "{} failed (ret={}): {}".format(
                failure.get("stage", "operation"),
                failure.get("ret", "-"),
                failure.get("error", "no detail"),
            )
        )
    if summary.get("query_failed"):
        failed_queries = [
            query
            for query in summary.get("queries", [])
            if query.get("ret") or query.get("release_ret") or query.get("error_stage")
        ]
        for query in failed_queries:
            reasons.append(
                "Query failed: dataLen={} stage={} ret={} release_ret={}".format(
                    query.get("data_len", "-"),
                    query.get("error_stage") or "query",
                    query.get("ret", "-"),
                    query.get("release_ret", "-"),
                )
            )
    if summary.get("incomplete_queries"):
        reasons.append(
            "Query records are incomplete; no complete candidate set was confirmed."
        )
    unresolved = summary.get("names_contract_unresolved_points", [])
    if unresolved:
        reasons.append(
            "Query returned unresolved algorithm names; execution cannot be confirmed."
        )
    unsupported = summary.get("requested_algorithms_unsupported", [])
    if unsupported:
        reasons.append(
            "Requested algorithms were unsupported and skipped: "
            + ", ".join(unsupported)
        )
        candidates = summary.get("candidate_algorithms", [])
        if candidates:
            reasons.append("Available candidates: " + ", ".join(candidates))
    elif (
        not summary.get("query_failed")
        and not summary.get("incomplete_queries")
        and not unresolved
        and summary.get("candidate_algorithms") == []
    ):
        reasons.append("Query returned no candidates; operator execution was skipped.")
    for entry in summary.get("missing_performance", []):
        reasons.append(
            "Result has no performance metrics: " + _entry_description(entry)
        )
    if summary.get("missing_plan"):
        reasons.append("The expected measurement plan is incomplete.")
    for record in diagnostics:
        if record.get("error"):
            reasons.append(
                "{} status={}{}: {}".format(
                    _entry_description(record.get("entry", {})),
                    record.get("status", "-"),
                    " stage=" + str(record["failure_stage"])
                    if record.get("failure_stage")
                    else "",
                    record["error"],
                )
            )
    # The summary and a selected result may describe the same failure.
    return list(dict.fromkeys(reasons))


def render_algorithm_comparison_for_dir(report_dir):
    """Render one scenario's algorithm comparison table from its report directory."""
    directory = Path(report_dir)
    diagnostics_path = directory / "diagnostics.json"
    summary_path = directory / "summary.json"
    if not diagnostics_path.is_file():
        return ""
    try:
        diagnostics = json.loads(diagnostics_path.read_text(encoding="utf-8"))
        summary = (
            json.loads(summary_path.read_text(encoding="utf-8"))
            if summary_path.is_file()
            else {}
        )
    except (OSError, ValueError):
        return ""
    if not isinstance(diagnostics, list):
        return ""
    buffer = io.StringIO()
    _print_algorithm_comparison(diagnostics, buffer, options=summary.get("options", {}))
    return buffer.getvalue().strip("\n")


def print_native_report(report_dir, summary, *, stream=None):
    """Print validated metrics and explicit no-measurement/failure conclusions.

    The caller has already validated records with report.write_report and may
    have set failed/cluster_status from the whole-job rank audit. Reading its
    CSV preserves reported values; diagnostics retain per-entry statuses.
    Status columns are hidden, including in older archived CSV reports.
    Metrics are neither substituted nor derived here. Profiling reports show
    every applicable CSV metric; Event-only reports retain the compact view.
    """
    target = sys.stdout if stream is None else stream
    output = io.StringIO()
    directory = Path(report_dir)
    with (directory / "report.csv").open(newline="", encoding="utf-8-sig") as source:
        rows = list(csv.DictReader(source))
    diagnostics = json.loads(
        (directory / "diagnostics.json").read_text(encoding="utf-8")
    )
    if not isinstance(diagnostics, list):
        raise ValueError("native report diagnostics must be a list")
    options = summary.get("options", {})
    failed = bool(summary.get("failed")) or summary.get("cluster_status") not in (
        None,
        "PASS",
    )
    measured = summary.get("measured", 0)
    status = "FAIL" if failed else "PASS" if measured else "SKIPPED"
    print(
        "Native performance: {} | measured={} planned={} skipped={}".format(
            status,
            measured,
            summary.get("planned", 0),
            summary.get("unsupported", 0),
        ),
        file=output,
    )
    metadata = summary.get("metadata", {})
    profiling = metadata.get("timing_source") == "profiling" or bool(
        summary.get("profiling_analysis_requested")
    )
    if metadata.get("query_source"):
        print(
            "Query source: {}{}; execution: {}; timing: {}".format(
                _cell(metadata["query_source"]),
                " (" + _cell(metadata["query_stub"]) + ")"
                if metadata.get("query_stub")
                else "",
                _cell(metadata.get("execution_source", "unknown")),
                _cell(metadata.get("timing_source", "unknown")),
            ),
            file=output,
        )
    if rows:
        hidden_fields = set(CCU_AUDIT_METRICS) | {"status"}
        if options.get("engine") in {"ccu_sched", "ccu_ms"}:
            hidden_fields.add("api_kernel_us")
        if profiling:
            names = {label: name for name, label in COLUMN_LABELS.items()}
            fields = [
                names.get(name, name)
                for name in rows[0]
                if names.get(name, name) not in hidden_fields
            ]
            fields.insert(fields.index("op") + 1, "engine")
        else:
            fields = (
                "op",
                "engine",
                "dtype",
                "requested_bytes",
                "ranks",
                "algorithm",
                "api_kernel_us",
            )
            fields = tuple(field for field in fields if field not in hidden_fields)
        columns = tuple(
            CCU_STAGE_LABELS.get(name, COLUMN_LABELS[name]) for name in fields
        )
        values = [
            [
                options.get("engine", "-")
                if field == "engine"
                else _csv_value(row, field) or "-"
                for field in fields
            ]
            for row in rows
        ]
        _print_table(columns, values, output)
    _print_algorithm_comparison(diagnostics, output, options=options)
    probe_quality = summary.get("ccu_probe_quality", {})
    if probe_quality.get("low_coverage") or probe_quality.get("unavailable"):
        print(
            "CCU探针质量：低覆盖{}项（保留五段），不可用{}项（五段显示-）；"
            "有效常规性能保留，详见diagnostics.json。".format(
                probe_quality.get("low_coverage", 0),
                probe_quality.get("unavailable", 0),
            ),
            file=output,
        )
    if measured:
        if options.get("engine") in {
            "ccu_sched",
            "ccu_ms",
        }:
            if not profiling:
                print(
                    "Raw ACL Event measurements are retained in diagnostics.json.",
                    file=output,
                )
        elif metadata.get("timing_source") == "acl_event":
            print(
                COLUMN_LABELS["api_kernel_us"]
                + ": whole custom-op ACL Event in us, rank 0 iteration mean; "
                "not pure communication or algorithm time.",
                file=output,
            )
        elif profiling:
            print(
                "Profiling metrics: phases and kernel duration come from associated device profiling records.",
                file=output,
            )
        if summary.get("unconfirmed_algorithm_names"):
            print(
                "Algorithm name unavailable: execution evidence or a consistent public-name mapping is missing; "
                "available performance values are retained.",
                file=output,
            )
        elif summary.get("algorithm_unconfirmed"):
            print(
                "algorithm_unconfirmed: performance was measured; "
                + (
                    "unconfirmed actual algorithm names are left blank."
                    if summary.get(
                        "unconfirmed_algorithm_names", summary["algorithm_unconfirmed"]
                    )
                    else "actual executors were observed; their mapping to the requested configuration is unconfirmed."
                ),
                file=output,
            )
    elif profiling and summary.get("native_event_records"):
        print(
            "NO PROFILING METRICS: no valid associated profiling values are available; "
            "raw ACL Event measurements are retained.",
            file=output,
        )
    else:
        print(
            "NO MEASUREMENTS: no measured performance values were produced.",
            file=output,
        )
    if failed:
        print("Run failed; any measured rows are retained for diagnosis.", file=output)
        if summary.get("cluster_status") not in (None, "PASS"):
            print(
                "Cluster status: "
                + _cell(summary["cluster_status"])
                + "; inspect per-rank status and logs.",
                file=output,
            )
    if profiling:
        print(
            "Profiling association: "
            + ("verified" if summary.get("profiling_association_verified") else "FAIL"),
            file=output,
        )
        if summary.get("native_event_records"):
            print(
                "Raw ACL Event records: " + _cell(summary["native_event_records"]),
                file=output,
            )
    reasons = _reasons(summary, diagnostics)
    for reason in reasons[:10]:
        print("Reason: " + _cell(reason), file=output)
    if len(reasons) > 10:
        print("Additional reasons: " + str(len(reasons) - 10), file=output)
    if failed or not measured:
        print("Diagnostics: " + str(directory / "diagnostics.json"), file=output)
    rendered = output.getvalue()
    target.write(rendered)
    target.flush()
    if stream is None:
        try:
            (directory / "summary.txt").write_text(rendered, encoding="utf-8")
        except OSError:
            pass
