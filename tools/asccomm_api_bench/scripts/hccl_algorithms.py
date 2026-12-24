# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Run the legacy DEBUG/no-profiling algorithm pass after HCCL measurement."""

import copy
import csv
import json
import subprocess

from hccl_baseline import OPERATORS, command, save
from collect_hccl_algorithms import SUMMARY_HEADERS


def collect_algorithms(
    args, hosts, environment, result, binary, groups, run, cluster_factory, mpi_runner
):
    root = args.output_dir / "algorithm_collection"
    root.mkdir()
    audit = {
        "source": "hccl_api_test@aa635b3",
        "scope": "separate_debug_run",
        "attempts": [],
        "issues": [],
    }
    cases = {c["requested_bytes"]: c for c in result["cases"] if c["performance_valid"]}
    if not cases:
        audit["issues"].append(
            "no valid HCCL measurements available for algorithm collection"
        )
    spec = copy.copy(args.hccl_spec)
    spec.warmup, spec.iterations = 0, 1
    env = dict(
        environment,
        ASCEND_GLOBAL_LOG_LEVEL="0",
        ASCEND_SLOG_PRINT_TO_STDOUT="0",
        HCCL_DEBUG_CONFIG="ALG",
        HCCL_TEST_PROFILING="0",
        PROFILING_MODE="false",
        PROFILING_OPTIONS="",
    )
    collection_groups = []
    for group in groups:
        valid = [p for p in group if p in cases]
        collection_groups.extend([valid] if valid == group else [[p] for p in valid])
    for index, points in enumerate(collection_groups):
        child = copy.copy(args)
        child.test_mode = "api"
        child.output_dir = root / ("attempt_%04d" % index)
        child.executable = binary
        child.collect_alg = False
        child.hccl_collect_only = True
        child.no_profiling = True
        child.hccl_algorithm_collection = {
            "operator": OPERATORS[spec.op],
            "dtype": spec.d,
            "sizes": points,
            "timeout": args.hccl_log_wait_seconds,
        }
        evidence = {
            "directory": str(child.output_dir),
            "sizes": points,
            "rank_observations": {},
            "issues": [],
        }
        print(
            "采集HCCL实际算法：{} {} bytes={}..{}".format(
                spec.op, spec.d, points[0], points[-1]
            ),
            flush=True,
        )
        try:
            code = run(
                child,
                hosts,
                env,
                command(spec, args.devices_per_node, points) + ["-c", "1"],
                cluster_factory=cluster_factory,
                mpi_runner=mpi_runner,
            )
            cluster = json.loads(
                (child.output_dir / "cluster_summary.json").read_text()
            )
            if code != 0 or cluster["status"] != "PASS":
                raise ValueError("HCCL algorithm collection execution failed")
            for rank in range(args.ranks):
                rank_dir = child.output_dir / "collected/ranks" / ("rank_%06d" % rank)
                manifest = json.loads((rank_dir / "manifest.json").read_text())
                receipt = json.loads((rank_dir / "hccl_algorithms.json").read_text())
                if (
                    receipt["global_rank"] != rank
                    or receipt["backend_pid"] != manifest["backend_pid"]
                    or receipt["sizes"] != points
                    or len(receipt["algorithms"]) != len(points)
                ):
                    raise ValueError(
                        "algorithm receipt differs from rank identity/plan"
                    )
                evidence["rank_observations"][rank] = receipt
            for position, point in enumerate(points):
                names = {
                    r["algorithms"][position]
                    for r in evidence["rank_observations"].values()
                }
                case = cases[point]
                collected = (
                    next(iter(names)) if len(names) == 1 and None not in names else None
                )
                case["algorithm_collection"] = {
                    "source": str(child.output_dir),
                    "scope": "separate_debug_run",
                    "algorithm": collected,
                    "performance_observation": case["metrics"].get("hccl_algorithm"),
                }
                measured = case["algorithm_collection"]["performance_observation"]
                if measured and collected and measured != collected:
                    evidence["issues"].append(
                        "collection algorithm differs from measured-run evidence at bytes="
                        + str(point)
                    )
                elif collected is not None:
                    case["metrics"]["hccl_algorithm"] = collected
                else:
                    evidence["issues"].append(
                        "missing or conflicting HCCL algorithm at bytes=" + str(point)
                    )
        except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
            evidence["issues"].append(str(error))
        audit["attempts"].append(evidence)
        audit["issues"].extend(evidence["issues"])
    audit["status"] = "PASS" if not audit["issues"] else "WARNING"
    path = root / "hccl_algorithms.csv"
    with path.open("w", encoding="utf-8-sig", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(SUMMARY_HEADERS)
        for point, case in sorted(cases.items()):
            writer.writerow(
                [
                    OPERATORS[spec.op],
                    spec.d,
                    point,
                    args.ranks,
                    case.get("algorithm_collection", {}).get("algorithm") or "",
                ]
            )
    save(root / "audit.json", audit)
    if audit["issues"]:
        print(
            "HCCL算法采集证据不完整，保留有效性能；详情：" + str(root / "audit.json"),
            flush=True,
        )
    return {
        "status": audit["status"],
        "directory": str(root),
        "csv": str(path),
        "audit": str(root / "audit.json"),
    }
