# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.

"""Bind copied legacy algorithm parsers to one verified rank's live logs."""

from collect_hccl_algorithms import (
    extract_rank,
    group_plogs_by_pid,
    wait_for_operator_algorithms,
)
from extract_case_algorithms import extract_records, map_algorithms


def parse_collection_logs(
    root,
    sizes,
    ranks,
    required_rank_ids=None,
    operator_name=None,
    *,
    backend_pid=None,
    dtype=None,
):
    required = set(range(ranks) if required_rank_ids is None else required_rank_ids)
    if not required or not required.issubset(range(ranks)):
        raise ValueError("invalid required HCCL rank set")
    debug, run = group_plogs_by_pid(root, "debug"), group_plogs_by_pid(root, "run")
    by_rank, issues = {}, []
    for key in sorted(debug.keys() | run.keys()):
        if backend_pid is not None and key[1] != backend_pid:
            continue
        paths = sorted(debug.get(key, []) + run.get(key, []), key=lambda p: p.name)
        records = extract_records(paths, operator_name, dtype=dtype)
        if not records:
            continue
        try:
            rank = extract_rank(paths, ranks)
        except ValueError as error:
            issues.append(str(error))
            continue
        if rank not in required:
            continue
        if rank in by_rank:
            issues.append("multiple algorithm-producing PIDs for rank " + str(rank))
            continue
        by_rank[rank] = map_algorithms(
            records, sizes, operator_name, ranks, dtype=dtype
        )
    if set(by_rank) != required:
        issues.append(
            "algorithm rank set {} != {}".format(sorted(by_rank), sorted(required))
        )
    valid_ranks = not issues
    resolved = []
    for index, size in enumerate(sizes):
        names = {values[index] for values in by_rank.values()}
        if valid_ranks and len(names) == 1 and None not in names:
            resolved.append(next(iter(names)))
        else:
            resolved.append(None)
            issues.append(
                "missing or conflicting HCCL algorithm for bytes=" + str(size)
            )
    return resolved, issues


def wait_for_rank_algorithms(
    root, sizes, ranks, rank, pid, operator, timeout, *, dtype=None
):
    # Wait on live node-local logs before the launcher archives them. Waiting
    # on an already copied archive would never see delayed logger writes.
    def parser(root, sizes, ranks, required, operator):
        return parse_collection_logs(
            root, sizes, ranks, required, operator, backend_pid=pid, dtype=dtype
        )

    return wait_for_operator_algorithms(
        root, sizes, ranks, [rank], operator, timeout=timeout, parser=parser
    )
