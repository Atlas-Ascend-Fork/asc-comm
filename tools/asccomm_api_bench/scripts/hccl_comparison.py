# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Join one HCCL baseline to API algorithm rows without changing their metrics."""

import argparse
import csv
import io
import json
from pathlib import Path

from console_report import _format_bytes, _print_table
from hccl_baseline import (
    BASE_LABELS,
    HCCL_METRICS,
    OPERATORS,
    save,
    size as parse_size,
)


def _parse_bytes_cell(value):
    try:
        return parse_size(str(value).strip())
    except argparse.ArgumentTypeError as error:
        raise ValueError("invalid comparison data size: " + str(value)) from error


def metric(case, key):
    return case["metrics"].get(
        key, "NA" if key in case.get("not_applicable_metrics", ()) else ""
    )


def render_comparison(root, result, api_csv=None):
    root = Path(root)
    output = root / "report"
    output.mkdir(exist_ok=True)
    options = result["options"]
    cases = {case["requested_bytes"]: case for case in result["cases"]}
    metrics = dict(HCCL_METRICS)
    if options["engine"] == "aicpu_ts":
        metrics.pop("hccl_loopgroup_us")
    if options["ranks"] == options["devices_per_node"]:
        metrics.pop("hccl_cross_node_p95_us")
        metrics.pop("hccl_cross_node_max_us")
    rows, api_headers, joined, represented = [], [], [], set()
    if api_csv is not None and Path(api_csv).is_file():
        summary_path = Path(api_csv).with_name("summary.json")
        if not summary_path.is_file():
            raise ValueError(
                "API report requires sibling summary.json: " + str(summary_path)
            )
        api_summary = json.loads(summary_path.read_text(encoding="utf-8"))
        api_options = api_summary.get("options")
        if not isinstance(api_options, dict):
            raise ValueError(
                "API summary.json missing options dict: " + str(summary_path)
            )
        for key in ("op", "engine", "dtype", "reduce", "ranks", "devices_per_node"):
            if key not in api_options:
                raise ValueError(
                    "API summary.json missing required option '{}': {}".format(
                        key, summary_path
                    )
                )
            if api_options[key] != options[key]:
                raise ValueError("HCCL/API comparison configuration mismatch: " + key)
        with Path(api_csv).open(encoding="utf-8-sig", newline="") as stream:
            reader = csv.DictReader(stream)
            api_headers = reader.fieldnames or []
            if not (set(BASE_LABELS) - {"执行引擎"}).issubset(api_headers):
                raise ValueError("API report lacks comparison identity columns")
            for index, row in enumerate(reader):
                row["执行引擎"] = api_options["engine"]
                point = _parse_bytes_cell(row["数据量"])
                expected = [
                    options["op"],
                    options["engine"],
                    options["dtype"],
                    str(point),
                    str(options["ranks"]),
                ]
                observed = [row[key] for key in BASE_LABELS]
                observed[3] = str(point)
                # Some historical renderers use the capitalized operator label.
                if observed[0] == OPERATORS.get(options["op"]):
                    observed[0] = options["op"]
                if observed != expected:
                    raise ValueError(
                        "HCCL/API comparison identity mismatch at row " + str(index)
                    )
                row["数据量"] = _format_bytes(point)
                represented.add(point)
                case = cases.get(point)
                if case is None and result["status"] == "PASS":
                    raise ValueError(
                        "API measurement size absent from HCCL plan: " + str(point)
                    )
                if case:
                    row.update(
                        {label: metric(case, key) for key, label in metrics.items()}
                    )
                    joined.append(
                        {
                            "api_row": index,
                            "baseline_case_id": case["baseline_case_id"],
                            "baseline_source": case["source"],
                            "shape_comparison": case["shape_comparison"],
                        }
                    )
                elif result["status"] == "UNSUPPORTED":
                    row.update({label: "NA" for label in metrics.values()})
                rows.append(row)
    for point, case in cases.items():
        if point in represented:
            continue
        row = dict(
            zip(
                BASE_LABELS,
                [
                    options["op"],
                    options["engine"],
                    options["dtype"],
                    _format_bytes(point),
                    options["ranks"],
                ],
            )
        )
        row.update({label: metric(case, key) for key, label in metrics.items()})
        rows.append(row)
    headers = (
        list(BASE_LABELS)
        + list(metrics.values())
        + [h for h in api_headers if h not in BASE_LABELS]
    )
    path = output / "report.csv"
    with path.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=headers)
        writer.writeheader()
        writer.writerows(rows)
    save(
        output / "comparison_audit.json",
        {
            "hccl_summary": str(root / "hccl/summary.json"),
            "api_csv": str(api_csv) if api_csv else None,
            "hccl_status": result["status"],
            "associations": joined,
            "metric_interpretation": "HCCL rank-0 printed time and API communication phase retain their distinct definitions; no speedup inferred",
        },
    )
    buffer = io.StringIO()
    print(
        "HCCL基线：算子={} 引擎={} 类型={} Rank={}".format(
            options["op"], options["engine"], options["dtype"], options["ranks"]
        ),
        file=buffer,
    )
    table_rows = [
        [
            _format_bytes(point),
            metric(case, "hccl_comm_us") or "-",
            metric(case, "hccl_comm_gbps") or "-",
            metric(case, "hccl_algorithm") or "-",
        ]
        for point, case in sorted(cases.items())
    ]
    if table_rows:
        _print_table(
            ["数据量", "hccl通信耗时(us)", "hccl通信带宽(GB/s)", "hccl算法"],
            table_rows,
            buffer,
        )
    else:
        print("状态：{}".format(result.get("status", "-")), file=buffer)
    summary_text = buffer.getvalue()
    (output / "summary.txt").write_text(summary_text, encoding="utf-8")
    print(summary_text, end="", flush=True)
    return path
