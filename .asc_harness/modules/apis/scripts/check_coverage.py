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
"""Fail when documentation coverage drops below the recorded baseline."""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
BASELINE = HERE.parent / "evals" / "coverage_baseline.json"


def main() -> int:
    try:
        baseline = json.loads(BASELINE.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        print(f"ERROR cannot read baseline {BASELINE}: {exc}", file=sys.stderr)
        return 2

    proc = subprocess.run(
        [sys.executable, str(HERE / "knowledge.py"), "coverage"],
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return 2
    current = json.loads(proc.stdout)

    failures: list[str] = []
    for field, label in (
        ("annotated", "annotated pages"),
        ("documented_declarations", "documented declarations"),
    ):
        want = int(baseline[field])
        got = int(current[field])
        if got < want:
            failures.append(f"{label} dropped: {got} < baseline {want}")
        elif got > want:
            print(f"NOTE {label} improved: {got} > baseline {want}; raise the baseline")

    print(
        "coverage: pages {annotated}/{total}, declarations "
        "{documented_declarations}/{declarations}".format(**current)
    )
    if failures:
        for item in failures:
            print(f"FAIL {item}", file=sys.stderr)
        return 1
    print("RESULT PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
