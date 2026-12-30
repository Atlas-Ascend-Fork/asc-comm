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
"""Python 3.7 兼容性门禁：拦截 3.8+ 才引入的标准库属性、方法与模块。

`ast.parse(feature_version=(3, 7))` 只能发现语法层面的不兼容（海象运算符、
match 语句等），发现不了 `str.removeprefix` 这类运行时才报 AttributeError 的
方法调用。本脚本遍历 AST 中的属性访问、zip(strict=) 和新模块导入，把这类
调用在提交前拦下来。

    python3 check_py_compat.py [--root <repo>] [--json]

退出码：0 通过；1 发现不兼容调用；2 脚本自身错误。
"""

from __future__ import annotations

import argparse
import ast
import json
import sys
from pathlib import Path

# 属性名 → 引入版本。只列 3.7 之后新增、且在本仓工具链可能用到的项。
POST_37_ATTRS = {
    "removeprefix": "3.9 str",
    "removesuffix": "3.9 str",
    "is_relative_to": "3.9 pathlib",
    "cached_property": "3.8 functools",
    "singledispatchmethod": "3.8 functools",
    "prod": "3.8 math",
    "isqrt": "3.8 math",
    "dist": "3.8 math",
    "bit_count": "3.10 int",
    "from_bytes": "3.11 int",
    "walk_up": "3.12 pathlib",
    "full_match": "3.13 pathlib",
    "isjunction": "3.12 pathlib",
    "isdevdrive": "3.12 pathlib",
    "pairwise": "3.10 itertools",
    "ungroup": "3.12 itertools",
    "batched": "3.12 itertools",
    "get_cache_token": "3.8 importlib",
    "metadata": "3.8 importlib",
    "block_size": "3.9 hashlib",
    "usedforsecurity": "3.9 hashlib",
}
POST_37_MODULES = {"importlib.metadata", "graphlib", "zoneinfo"}
SCAN_DIRS = (".asc_harness", ".agent")


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


def scan(root: Path) -> dict:
    hits = []
    files = sorted(
        p
        for rel in SCAN_DIRS
        for p in (root / rel).rglob("*.py")
        if "__pycache__" not in p.parts
    )
    for path in files:
        rel = path.relative_to(root).as_posix()
        try:
            tree = ast.parse(path.read_text(encoding="utf-8"), feature_version=(3, 7))
        except SyntaxError as error:
            hits.append(
                {
                    "path": rel,
                    "line": error.lineno,
                    "issue": f"语法不兼容 3.7: {error.msg}",
                }
            )
            continue
        for node in ast.walk(tree):
            if isinstance(node, ast.Attribute) and node.attr in POST_37_ATTRS:
                hits.append(
                    {
                        "path": rel,
                        "line": node.lineno,
                        "issue": f".{node.attr} 需 Python {POST_37_ATTRS[node.attr]}",
                    }
                )
            if (
                isinstance(node, ast.Call)
                and isinstance(node.func, ast.Name)
                and node.func.id == "zip"
            ):
                if any(kw.arg == "strict" for kw in node.keywords):
                    hits.append(
                        {
                            "path": rel,
                            "line": node.lineno,
                            "issue": "zip(strict=) 需 Python 3.10",
                        }
                    )
            if isinstance(node, ast.ImportFrom):
                module = node.module or ""
                # 两种写法都要拦：`from importlib.metadata import x` 与 `from importlib import metadata`
                if module in POST_37_MODULES or any(
                    f"{module}.{alias.name}" in POST_37_MODULES for alias in node.names
                ):
                    hits.append(
                        {
                            "path": rel,
                            "line": node.lineno,
                            "issue": f"import {module} 需 Python 3.8+",
                        }
                    )
    return {"ok": not hits, "files": len(files), "hits": hits}


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root", type=Path, default=_repo_root(Path(__file__).resolve())
    )
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)
    report = scan(args.root.resolve())
    if args.json:
        print(json.dumps(report, ensure_ascii=False, indent=2))
    else:
        for hit in report["hits"]:
            print(f"{hit['path']}:{hit['line']}: {hit['issue']}")
        print(
            f"Python 3.7 兼容性: {report['files']} 个文件, "
            + ("通过" if report["ok"] else f"{len(report['hits'])} 处不兼容")
        )
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
