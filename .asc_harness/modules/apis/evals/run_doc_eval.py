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
"""文档层检索评测：中文语义查询能否把目标页排到前面。"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
KNOWLEDGE = HERE.parent / "scripts" / "knowledge.py"


def main() -> int:
    spec = json.loads((HERE / "doc_retrieval.json").read_text(encoding="utf-8"))
    k = spec.get("k", 3)
    min_mrr = spec.get("min_mrr", 0.85)

    build = subprocess.run(
        [sys.executable, str(KNOWLEDGE), "build"], capture_output=True, text=True
    )
    if build.returncode != 0:
        print(build.stdout + build.stderr, file=sys.stderr)
        return 2

    reciprocal = []
    failures = []
    for question in spec["questions"]:
        proc = subprocess.run(
            [
                sys.executable,
                str(KNOWLEDGE),
                "search",
                "--query",
                question["query"],
                "--match",
                question.get("match", "text"),
                "--k",
                str(k),
                "--json",
            ],
            capture_output=True,
            text=True,
        )
        if proc.returncode not in (0, 3):
            failures.append(f"{question['id']}: search exited {proc.returncode}")
            reciprocal.append(0.0)
            continue
        payload = json.loads(proc.stdout) if proc.stdout.strip() else {"hits": []}
        hits = payload.get("hits", [])
        expect = set(question["expect"])
        rank = 0
        for index, hit in enumerate(hits, 1):
            stem = Path(hit["path"]).stem
            if stem in expect:
                rank = index
                break
        rr = 1.0 / rank if rank else 0.0
        reciprocal.append(rr)
        status = "PASS" if rank == 1 else ("PASS" if rank else "FAIL")
        top = hits[0]["title"] if hits else "-"
        print(
            f"  {status}  {question['id']:<16} rr={rr:.2f}  first={top}"
            + ("" if rank else f"  expected one of {sorted(expect)}")
        )

    mrr = sum(reciprocal) / len(reciprocal) if reciprocal else 0.0
    print(
        f"MRR={mrr:.4f} (min {min_mrr})  cases={len(reciprocal)}  misses={len(failures)}"
    )
    print("RESULT PASS" if mrr >= min_mrr and not failures else "RESULT FAIL")
    return 0 if mrr >= min_mrr and not failures else 1


if __name__ == "__main__":
    sys.exit(main())
