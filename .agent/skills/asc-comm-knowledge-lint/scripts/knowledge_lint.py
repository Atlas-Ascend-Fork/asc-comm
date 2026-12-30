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
"""asc-comm 知识库统一只读门禁。"""

from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path


def _repo_root(marker: Path) -> Path:
    """从脚本位置向上找到含 include/ 与 .asc_harness/ 的仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(Path(__file__))
API = ROOT / ".asc_harness/modules/apis/scripts/access.py"
KNOWLEDGE = ROOT / ".asc_harness/modules/apis/scripts/knowledge.py"
HW = ROOT / ".asc_harness/modules/facts"


def run(label: str, argv: list[str]) -> dict:
    proc = subprocess.run(
        [sys.executable, *argv], cwd=ROOT, capture_output=True, text=True
    )
    return {
        "check": label,
        "command": " ".join(argv),
        "returncode": proc.returncode,
        "passed": proc.returncode == 0,
        "output": (proc.stdout + proc.stderr).strip(),
    }


def check_skills() -> dict:
    """校验 .agent/skills 与 .asc_harness/modules/skills 下每个 SKILL.md 的结构与本地链接。"""
    import re

    roots = [ROOT / ".agent" / "skills", ROOT / ".asc_harness" / "modules" / "skills"]
    errors: list[str] = []
    checked = 0
    for path in sorted(p for root in roots for p in root.rglob("SKILL.md")):
        checked += 1
        text = path.read_text(encoding="utf-8")
        rel_path = path.relative_to(ROOT).as_posix()
        if not text.startswith("---\n"):
            errors.append(f"{rel_path}:1: missing front matter")
            continue
        end = text.find("\n---", 4)
        if end < 0:
            errors.append(f"{rel_path}:1: front matter not terminated")
            continue
        head = text[4:end]
        for field in ("name", "description"):
            if not re.search(rf"^{field}:\s*\S", head, re.MULTILINE):
                errors.append(f"{rel_path}:1: front matter missing {field}")
        expected = path.parent.name
        match = re.search(r"^name:\s*(\S+)", head, re.MULTILINE)
        if match and match.group(1) != expected:
            errors.append(
                f"{rel_path}:1: name {match.group(1)!r} does not match directory {expected!r}"
            )
        for target in re.findall(r"\]\(([^)]+)\)", text[end:]):
            if target.startswith(("http://", "https://", "#")):
                continue
            clean = target.split("#", 1)[0]
            if not clean:
                continue
            resolved = (path.parent / clean).resolve()
            if not resolved.exists():
                errors.append(f"{rel_path}: broken link {target}")
    return {"checked": checked, "errors": errors}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args()

    checks = [
        run("api_contract", [str(API), "lint"]),
        run("doc_okf", [str(KNOWLEDGE), "lint"]),
        run("hw_bundle", [str(HW / "check_bundle.py")]),
        run("hw_checks", [str(HW / "query.py"), "check", "--json"]),
        run("hw_sources", [str(HW / "query.py"), "sources", "--verify-root", "."]),
    ]
    skills = check_skills()
    checks.append(
        {
            "check": "skill_spec",
            "command": "check_skills()",
            "returncode": 0 if not skills["errors"] else 1,
            "passed": not skills["errors"],
            "output": "\n".join(skills["errors"])
            or f"{skills['checked']} skills checked",
        }
    )
    failed = [c for c in checks if not c["passed"]]
    payload = {
        "passed": not failed,
        "checks": checks,
        "failures": [c["check"] for c in checks if not c["passed"]],
    }
    if args.json:
        print(json.dumps(payload, ensure_ascii=False, indent=2))
    else:
        for check in checks:
            status = "PASS" if check["passed"] else "FAIL"
            print(f"{status}  {check['check']}")
            if not check["passed"]:
                print("      " + check["output"].replace("\n", "\n      "))
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
