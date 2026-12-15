# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Expand the legacy operator/dtype matrix around the existing single-case flow."""

import csv
import json
from pathlib import Path
import subprocess
import time


ENGINE_OPERATORS = {
    "aicpu_ts": ("allgather", "allreduce", "reducescatter", "alltoall", "alltoallv"),
    "ccu_sched": (
        "allgather",
        "allreduce",
        "reducescatter",
        "alltoall",
        "alltoallv",
        "alltoallvwrite",
    ),
}
ENGINE_DTYPES = {
    "aicpu_ts": ("int8", "int64", "uint64", "fp16", "fp32", "fp64", "bf16"),
    "ccu_sched": ("int8", "fp16", "fp32", "bf16"),
}


def _selected_engine(arguments):
    engine = "aicpu_ts"
    index = 0
    while index < len(arguments):
        item = arguments[index]
        if item == "-a" and index + 1 < len(arguments):
            engine = arguments[index + 1]
            index += 2
            continue
        if item.startswith("-a="):
            engine = item.split("=", 1)[1]
        index += 1
    return engine


def expand_scenarios(arguments):
    selectors = {"--op": "op", "--ops": "op", "-d": "dtype", "--dtypes": "dtype"}
    values, remaining, expanded = {}, [], False
    index = 0
    while index < len(arguments):
        item = arguments[index]
        name, equal, value = item.partition("=")
        if name not in selectors:
            remaining.append(item)
            index += 1
            continue
        key = selectors[name]
        if key in values:
            raise ValueError("duplicate operator/dtype selector: " + name)
        if not equal:
            index += 1
            if index >= len(arguments):
                raise ValueError("missing value for " + name)
            value = arguments[index]
        entries = [entry.strip().lower() for entry in value.split(",")]
        if not all(entries):
            raise ValueError("empty entry in " + name)
        expanded |= name in {"--ops", "--dtypes"} or "," in value or "all" in entries
        if key == "dtype":
            entries = ["bf16" if entry == "bfp16" else entry for entry in entries]
        values[key] = list(dict.fromkeys(entries))
        index += 1
    if not expanded:
        return []
    from hccl_baseline import OPERATORS

    engine = _selected_engine(remaining)
    ops = values.get("op", [])
    if "all" in ops:
        if len(ops) > 1:
            raise ValueError("--ops all cannot be combined with explicit operators")
        if engine not in ENGINE_OPERATORS:
            raise ValueError("--ops all requires -a aicpu_ts|ccu_sched")
        ops = list(ENGINE_OPERATORS[engine])
    dtypes = values.get("dtype", ["fp16"])
    if "all" in dtypes:
        if len(dtypes) > 1:
            raise ValueError("-d all cannot be combined with explicit dtypes")
        if engine not in ENGINE_DTYPES:
            raise ValueError("-d all requires -a aicpu_ts|ccu_sched")
        dtypes = list(ENGINE_DTYPES[engine])
    supported_ops = set(OPERATORS) | {"alltoallvwrite"}
    if not ops or any(op not in supported_ops for op in ops):
        raise ValueError("--ops requires supported operators")
    if len(ops) > 1 and any(
        arg == "--alg" or arg.startswith("--alg=") for arg in remaining
    ):
        raise ValueError("--alg requires exactly one operator")
    return [remaining + ["--op", op, "-d", dtype] for dtype in dtypes for op in ops]


def launch_matrix(args, cluster_factory, mpi_runner):
    import launch
    from hccl_baseline import BASE_LABELS, save

    root = args.output_dir
    parsed_cases = []
    prepared = {}
    # Validate every configuration before running the first MPI job.
    for index, arguments in enumerate(args.scenario_arguments):
        parsed = launch.parse_arguments(
            args._argv,
            backend_override=arguments,
            output_override=root / "scenarios" / ("case_%04d" % index),
        )
        parsed[0].hccl_prepared_binaries = prepared
        parsed_cases.append(parsed)
    if args.dry_run:
        print(
            json.dumps(
                {
                    "mode": args.test_mode,
                    "scenarios": args.scenario_arguments,
                    "output_dir": str(root),
                },
                ensure_ascii=False,
                indent=2,
            )
        )
        return 0
    root.mkdir(parents=True, exist_ok=False)
    print("Run directory: " + str(root), flush=True)
    output = root / "report"
    output.mkdir()
    cases, rows, headers = [], [], list(BASE_LABELS)
    batch_start = time.monotonic()
    interrupted = False
    try:
        for index, parsed in enumerate(parsed_cases):
            child = parsed[0]
            case_start = time.monotonic()
            print(
                "测试场景 {}/{}：{}".format(
                    index + 1, len(parsed_cases), " ".join(parsed[3])
                ),
                flush=True,
            )
            error = None
            try:
                code = launch.launch(
                    *parsed, cluster_factory=cluster_factory, mpi_runner=mpi_runner
                )
            except (
                OSError,
                ValueError,
                RuntimeError,
                subprocess.SubprocessError,
            ) as failure:
                code, error = 1, str(failure)
            report = child.output_dir / "report/report.csv"
            summary = child.output_dir / "report/summary.json"
            engine = launch.backend_option(parsed[3], "-a", "aicpu_ts")
            if report.is_file():
                with report.open(encoding="utf-8-sig", newline="") as stream:
                    reader = csv.DictReader(stream)
                    for name in [*(reader.fieldnames or []), "执行引擎"]:
                        if name not in headers:
                            headers.append(name)
                    for row in reader:
                        row.setdefault("执行引擎", engine)
                        rows.append(row)
            else:
                code, error = 1, error or "scenario produced no performance report"
            status = "PASS" if code == 0 else "FAIL"
            baseline_summary = child.output_dir / "hccl/summary.json"
            if args.test_mode == "hccl" and baseline_summary.is_file():
                baseline = json.loads(baseline_summary.read_text(encoding="utf-8"))
                if baseline.get("status") == "UNSUPPORTED":
                    status, error = "SKIPPED", baseline.get("reason")
            case_elapsed = time.monotonic() - case_start
            total_elapsed = time.monotonic() - batch_start
            print(
                "完成场景 {}/{}：{}（耗时 {:.1f}s，累计 {:.1f}s）".format(
                    index + 1, len(parsed_cases), status, case_elapsed, total_elapsed
                ),
                flush=True,
            )
            cases.append(
                {
                    "directory": str(child.output_dir),
                    "arguments": parsed[3],
                    "returncode": code,
                    "status": status,
                    "error": error,
                    "elapsed_seconds": round(case_elapsed, 3),
                    "report": str(report),
                    "summary": str(summary),
                }
            )
            save(output / "scenarios.json", cases)
    except (KeyboardInterrupt, launch.LaunchInterrupted):
        interrupted = True
        raise
    finally:
        total_elapsed = time.monotonic() - batch_start
        path = output / "report.csv"
        with path.open("w", encoding="utf-8-sig", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=headers)
            writer.writeheader()
            writer.writerows(rows)
        executed = any(case["status"] == "PASS" for case in cases)
        passed = (
            not interrupted
            and executed
            and all(case["status"] != "FAIL" for case in cases)
        )
        summary = {
            "mode": args.test_mode,
            "status": "PASS"
            if passed
            else "FAIL"
            if interrupted
            or executed
            or any(case["status"] == "FAIL" for case in cases)
            else "SKIPPED",
            "interrupted": interrupted,
            "elapsed_seconds": round(total_elapsed, 3),
            "scenarios": cases,
            "report": str(path),
        }
        save(root / "summary.json", summary)
        save(output / "summary.json", summary)
        from console_report import render_algorithm_comparison_for_dir

        counts = {
            status: sum(1 for case in cases if case["status"] == status)
            for status in ("PASS", "FAIL", "SKIPPED")
        }
        summary_lines = [
            "批量汇总：PASS={} FAIL={} SKIPPED={}（共 {}/{} 个场景，总耗时 {:.1f}s）".format(
                counts["PASS"],
                counts["FAIL"],
                counts["SKIPPED"],
                len(cases),
                len(parsed_cases),
                total_elapsed,
            )
        ]
        for case in cases:
            if case["status"] != "PASS":
                detail = case["error"] or case["directory"]
                summary_lines.append(
                    "  [{}] {} -> {} (dir: {})".format(
                        case["status"],
                        " ".join(case["arguments"]),
                        detail,
                        case["directory"],
                    )
                )
        comparisons = []
        for case in cases:
            case_dir = Path(case["directory"])
            for candidate_dir in (case_dir / "report", case_dir / "api/report"):
                rendered = render_algorithm_comparison_for_dir(candidate_dir)
                if rendered:
                    comparisons.append(rendered)
                    break
        if comparisons:
            summary_lines.append("")
            summary_lines.append(
                "================ 全场景同数据量算法对比汇总 ================"
            )
            summary_lines.append("\n\n".join(comparisons))
        summary_text = "\n".join(summary_lines) + "\n"
        summary_path = output / "summary.txt"
        summary_path.write_text(summary_text, encoding="utf-8")
        print(summary_text, end="", flush=True)
        print("Summary: " + str(summary_path), flush=True)
        if (root / "console.log").is_file():
            print("Log: " + str(root / "console.log"), flush=True)
        print("Report: " + str(path), flush=True)
    return 0 if passed else 1
