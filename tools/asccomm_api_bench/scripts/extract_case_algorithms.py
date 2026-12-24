#!/usr/bin/env python3
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

# Copied from hccl_api_test aa635b3; retain the legacy collection/parsing workflow.

"""Extract per-size selected algorithms from one collection-pass case.

The collection pass runs one measured call per size at DEBUG level.  Each rank
emits one non-negotiation selector-engine record per size (some setups emit
two: measured + result-check), so this parser accepts both shapes and maps by
order.  Negotiation-communicator records are filtered by the ``_negotiation``
marker in ``commName``.
"""

from __future__ import annotations

import argparse
import csv
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))

from collect_hccl_algorithms import (  # noqa: E402
    _map_rank_algorithms,
    extract_algorithms,
    extract_rank,
    group_plogs_by_pid,
)


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument("--case-dir", required=True, type=Path)
    parser.add_argument("--operator", required=True)
    parser.add_argument("--dtype", required=True)
    parser.add_argument("--ranks", required=True, type=int)
    parser.add_argument("--sizes", required=True)
    parser.add_argument("--output", required=True, type=Path)
    return parser.parse_args(argv)


def extract_records(
    paths, operator: str, dtype: str | None = None
) -> list[tuple[int | None, str]]:
    return extract_algorithms(paths, operator_name=operator, dtype=dtype)


def map_algorithms(
    records: list[tuple[int | None, str]],
    sizes: list[int],
    operator: str | None = None,
    ranks: int | None = None,
    dtype: str | None = None,
) -> list[str | None]:
    """Validate the selector's input sizes against the collection plan."""
    return _map_rank_algorithms(records, sizes, operator, ranks, dtype=dtype)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    sizes = [int(item) for item in args.sizes.split(",") if item]
    debug_by_pid = group_plogs_by_pid(args.case_dir, "debug")
    run_by_pid = group_plogs_by_pid(args.case_dir, "run")
    by_rank: dict[int, list[tuple[int | None, str]]] = {}
    for process_key in sorted(debug_by_pid.keys() | run_by_pid.keys()):
        paths = sorted(
            debug_by_pid.get(process_key, []) + run_by_pid.get(process_key, []),
            key=lambda path: path.name,
        )
        records = extract_records(paths, args.operator, dtype=args.dtype)
        if not records:
            continue
        try:
            rank = extract_rank(paths, args.ranks)
        except ValueError as exc:
            print(f"[WARNING] {args.operator}/{args.dtype}: {exc}", file=sys.stderr)
            continue
        by_rank.setdefault(rank, []).extend(records)
    resolved = [None] * len(sizes)
    if len(by_rank) == args.ranks:
        per_rank = [
            map_algorithms(records, sizes, args.operator, args.ranks, dtype=args.dtype)
            for records in by_rank.values()
        ]
        for index, data_size in enumerate(sizes):
            values = {mapped[index] for mapped in per_rank}
            if len(values) == 1 and None not in values:
                resolved[index] = next(iter(values))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", encoding="utf-8-sig", newline="") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(["算子类型", "数据类型", "数据量", "卡数", "算法"])
        for size, algorithm in zip(sizes, resolved):
            if algorithm:
                writer.writerow(
                    [args.operator, args.dtype, size, args.ranks, algorithm]
                )
    print(
        f"{args.operator}/{args.dtype}: resolved "
        f"{sum(1 for value in resolved if value)}/{len(sizes)} algorithm(s)",
        file=sys.stderr,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
