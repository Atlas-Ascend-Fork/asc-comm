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
"""端到端评测：校验用例结构，并对可执行意图做真实冒烟。

语义断言（expected_output 是自然语言）需要人工或 LLM 判定，本脚本只做两件事：
  1. 结构校验：每条用例必须有 id/title/prompt/expected_output/expectations。
  2. 冒烟：按用例 id 映射到真实命令，确认命令可跑且返回预期退出码。
退出码 0 全部通过，1 有失败，2 用例文件不可用。
"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(HERE)
API = ROOT / ".asc_harness/modules/apis/scripts/access.py"
HW = ROOT / ".asc_harness/modules/facts"

REQUIRED = ("id", "title", "prompt", "expected_output", "expectations")

# 用例 id -> (命令, 期望退出码)。只登记能确定性验证的意图。
SMOKE: dict[int, tuple[list[str], int]] = {
    1: ([str(API), "lookup", "write_nbi"], 0),
    2: ([str(API), "lookup", "wq.simt.ring_doorbell", "--read"], 0),
    3: ([str(API), "catalog", "--profile", "jetty_write"], 0),
    4: ([str(API), "search", "--api", "write_*", "--k", "5"], 0),
    5: ([str(API), "docs", "延迟提交"], 0),
    6: ([str(API), "lookup", "definitely_missing_api"], 3),
    7: ([str(API), "search", "--arch", "2201"], 3),
    8: ([str(API), "lint"], 0),
    9: ([str(API), "lookup", "wq.simt.write_nbi"], 0),
    10: ([str(API), "eval"], 0),
    11: (
        [
            str(ROOT / ".asc_harness/modules/apis/scripts/knowledge.py"),
            "search",
            "--query",
            "任务提交之后怎么等待完成",
            "--k",
            "3",
        ],
        0,
    ),
    12: (
        [str(API), "read", "docs/zh/api/aicore/asccomm_work_queue/simt_urma_jetty.md"],
        0,
    ),
    13: (
        [
            str(API),
            "outline",
            "docs/zh/api/aicore/asccomm_work_queue/simt_urma_jetty.md",
        ],
        0,
    ),
    14: ([str(HW / "query.py"), "features", "--arch", "2201"], 0),
}


def main() -> int:
    path = HERE / "end_to_end.json"
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"ERROR cannot load {path}: {exc}", file=sys.stderr)
        return 2

    cases = payload.get("evals", [])
    errors: list[str] = []
    for case in cases:
        missing = [field for field in REQUIRED if field not in case]
        if missing:
            errors.append(f"case {case.get('id', '?')}: missing fields {missing}")
        if not case.get("expectations"):
            errors.append(f"case {case.get('id', '?')}: expectations must not be empty")

    for case_id, (argv, expected_code) in sorted(SMOKE.items()):
        if not any(case.get("id") == case_id for case in cases):
            errors.append(f"smoke {case_id}: no such case in end_to_end.json")
            continue
        proc = subprocess.run(
            [sys.executable, *argv], cwd=ROOT, capture_output=True, text=True
        )
        if proc.returncode != expected_code:
            errors.append(
                f"smoke {case_id}: exit {proc.returncode}, expected {expected_code}; "
                f"cmd={' '.join(argv[-3:])}"
            )

    print(f"cases={len(cases)} smoke={len(SMOKE)} errors={len(errors)}")
    for error in errors:
        print(f"ERROR {error}")
    print("RESULT PASS" if not errors else "RESULT FAIL")
    return 0 if not errors else 1


if __name__ == "__main__":
    sys.exit(main())
