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
"""Unified read-only entry point for asc-comm knowledge queries.

Mirrors asc-devkit's `modules/apis/access.py`: one CLI front door over the
scanner, linter, documentation search and retrieval eval, so callers never
need to know the individual script names.

    python3 access.py catalog [--model simd|simt] [--format text|json]
    python3 access.py search "ring doorbell" [--model simd] [--arch 3510] [--k 5]
    python3 access.py lookup wq.simd.write_nbi [--read]
    python3 access.py docs 延迟提交
    python3 access.py rules [--profile jetty_write]
    python3 access.py status
    python3 access.py lint
    python3 access.py eval
    python3 access.py test
    python3 access.py facts specs --component WQE
    python3 access.py facts constraints --api wq.simt.ring_doorbell

Exit codes follow api_scanner.py: 0 success, 1 lint/eval threshold missed,
2 fixture problem, 3 no match, 4 scan error.
"""

from __future__ import annotations

import argparse
import json
import shlex
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import api_scanner  # noqa: E402


def _print_json(payload: object) -> None:
    print(json.dumps(payload, ensure_ascii=False, indent=2))


def cmd_status() -> int:
    """Report layout, coverage and schema version in one call."""
    schema = json.loads(
        (HERE.parent / "schema" / "jetty-api-schema.json").read_text(encoding="utf-8")
    )
    layout = api_scanner.detect_layout()
    decls = api_scanner.scan()
    annotated = sum(1 for d in decls if d.annotated)
    doc_index = api_scanner._doc_index()
    documented = [d for d in decls if doc_index.get(d.override_id)]
    undocumented = sorted(
        d.override_id for d in decls if not doc_index.get(d.override_id)
    )
    profiles: dict[str, int] = {}
    for d in decls:
        if d.ingroup:
            profiles[d.ingroup] = profiles.get(d.ingroup, 0) + 1
    _print_json(
        {
            "ok": True,
            "data": {
                "layout": layout.name if layout else None,
                "schema_version": schema["schema_version"],
                "declarations": len(decls),
                "annotated": annotated,
                "coverage": f"{annotated}/{len(decls)}",
                "documented": len(documented),
                "doc_coverage": f"{len(documented)}/{len(decls)}",
                "undocumented": undocumented,
                "profiles": dict(sorted(profiles.items())),
            },
        }
    )
    return 0


def cmd_rules(profile: str | None) -> int:
    """Print the machine-readable contract: schema fields and profile rules."""
    schema = json.loads(
        (HERE.parent / "schema" / "jetty-api-schema.json").read_text(encoding="utf-8")
    )
    if profile:
        if profile not in schema["profiles"]:
            print(f"ERROR unknown profile '{profile}'", file=sys.stderr)
            return 2
        payload = {"profile": profile, **schema["profiles"][profile]}
    else:
        payload = {
            "schema_version": schema["schema_version"],
            "rule_doc": schema["rule_doc"],
            "fields": schema["fields"],
            "profiles": schema["profiles"],
            "known_archs": schema["known_archs"],
            "publish_mode_values": schema["publish_mode_values"],
            "completion_values": schema["completion_values"],
            "completion_notify_values": schema["completion_notify_values"],
        }
    _print_json({"ok": True, "data": payload})
    return 0


def main(argv: list[str] | None = None) -> int:
    if argv is None:
        argv = sys.argv[1:]
    # `facts` 子命令组把剩余参数原样转发给 modules/facts/query.py，避免在这里重复声明一遍参数。
    if argv and argv[0] == "facts":
        return _facts(argv[1:])
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    sub = parser.add_subparsers(dest="command", required=True)

    st = sub.add_parser("status", help="layout, coverage and schema version")
    st.set_defaults(func=lambda _a: cmd_status())

    ru = sub.add_parser("rules", help="print the machine-readable annotation contract")
    ru.add_argument("--profile", help="restrict output to one profile")
    ru.set_defaults(func=lambda a: cmd_rules(a.profile))

    ca = sub.add_parser("catalog", help="list public declarations")
    ca.add_argument("--model", choices=("simd", "simt"))
    ca.add_argument("--profile", help="filter by profile id")
    ca.add_argument("--format", choices=("text", "json"), default="json")
    ca.set_defaults(
        func=lambda a: _dispatch(
            api_scanner.catalog(a.model, a.profile), a.format, api_scanner.print_catalog
        )
    )

    se = sub.add_parser("search", help="search declarations by name or semantics")
    se.add_argument("query", nargs="?", default="")
    se.add_argument("--model", choices=("simd", "simt"))
    se.add_argument("--arch")
    se.add_argument("--api", help="exact api_name or wildcard, e.g. 'write_*'")
    se.add_argument("--profile", help="filter by profile id, e.g. jetty_write")
    se.add_argument("--header", help="filter by header path substring")
    se.add_argument("--k", type=int, default=10)
    se.add_argument("--format", choices=("text", "json"), default="json")
    se.set_defaults(
        func=lambda a: _dispatch(
            api_scanner.search(
                a.query, a.model, a.arch, a.k, a.api, a.profile, a.header
            ),
            a.format,
            api_scanner.print_search,
            empty_ok=False,
        )
    )

    lp = sub.add_parser("lookup", help="look up an override_id or method")
    lp.add_argument("key")
    lp.add_argument("--read", action="store_true")
    lp.set_defaults(func=lambda a: _lookup(a.key, a.read))

    do = sub.add_parser("docs", help="search module documentation by section")
    do.add_argument("query")
    do.add_argument("--k", type=int, default=10)
    do.set_defaults(func=lambda a: _docs(a.query, a.k))

    rd = sub.add_parser("read", help="read a selected document in consecutive pages")
    rd.add_argument("path")
    rd.add_argument("--start-line", type=int, default=1)
    rd.add_argument(
        "--sha256",
        help="file hash returned by the first page; required for continuation",
    )
    rd.set_defaults(func=lambda a: _read(a.path, a.start_line, a.sha256))

    ol = sub.add_parser("outline", help="list a document's heading skeleton for triage")
    ol.add_argument("path")
    ol.set_defaults(func=lambda a: _outline(a.path))

    li = sub.add_parser("lint", help="validate annotations against the schema")
    li.add_argument("--format", choices=("text", "json"), default="text")
    li.set_defaults(func=lambda a: _lint(a.format))

    ev = sub.add_parser("eval", help="run the retrieval regression suite")
    ev.add_argument("--k", type=int)
    ev.add_argument("--verbose", action="store_true")
    ev.set_defaults(func=lambda a: _eval(a.k, a.verbose))

    te = sub.add_parser("test", help="run the parser and fact-base unit tests")
    te.set_defaults(func=lambda _a: _test())

    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except api_scanner.ScanError as exc:
        print(
            json.dumps({"ok": False, "error": str(exc)}, ensure_ascii=False, indent=2)
        )
        return 4


def _dispatch(payload: dict, fmt: str | None, printer, empty_ok: bool = True) -> int:
    if printer is not None and fmt == "text":
        printer(payload)
    else:
        _print_json(payload)
    data = payload.get("data", {})
    if not empty_ok and not data.get("count"):
        return 3
    return 0


def _docs(query: str, k: int) -> int:
    payload = api_scanner.search_docs(query, k)
    if not payload["data"]["count"]:
        print("No matching documentation sections.")
        return 3
    for hit in payload["data"]["hits"]:
        print(f"{hit['path']}:{hit['line']} | {hit['title']}")
        print(f"   read: python3 {Path(__file__).resolve()} read {hit['path']}")
    return 0


def _read(path: str, start_line: int, sha256: str | None) -> int:
    try:
        payload = api_scanner.read_document_page(path, start_line, sha256)
    except (api_scanner.ScanError, OSError) as exc:
        print(
            json.dumps({"ok": False, "error": str(exc)}, ensure_ascii=False, indent=2)
        )
        return 4
    data = payload["data"]
    print(
        f"CARD_PAGE {json.dumps({k: v for k, v in data.items() if k != 'read'}, ensure_ascii=False)}"
    )
    print(data["read"])
    if data["next_start_line"] is not None:
        continuation = shlex.join(
            [
                "python3",
                str(Path(__file__).resolve()),
                "read",
                data["path"],
                "--start-line",
                str(data["next_start_line"]),
                "--sha256",
                data["file_sha256"],
            ]
        )
        print(f"本页未读完，继续阅读：{continuation}")
    else:
        print("本页已到末尾。")
    return 0


def _outline(path: str) -> int:
    try:
        payload = api_scanner.document_outline(path)
    except (api_scanner.ScanError, OSError) as exc:
        print(
            json.dumps({"ok": False, "error": str(exc)}, ensure_ascii=False, indent=2)
        )
        return 4
    data = payload["data"]
    framing = {k: v for k, v in data.items() if k != "headings"}
    print(f"CARD_OUTLINE {json.dumps(framing, ensure_ascii=False)}")
    for heading in data["headings"]:
        print(f"{heading['line']}\t{'#' * heading['level']} {heading['title']}")
    print(
        "END_CARD_OUTLINE "
        + json.dumps(
            {
                "outline_only": True,
                "read_command": shlex.join(
                    ["python3", str(Path(__file__).resolve()), "read", data["path"]]
                ),
                "adoption_rule": "outline 仅用于判断相关性和定位章节；采用本卡前仍须按 read "
                "在同一指纹下连续读完全部页面。",
            },
            ensure_ascii=False,
        )
    )
    return 0


def _lookup(key: str, read: bool) -> int:
    try:
        payload = api_scanner.lookup(key, read)
    except api_scanner.ScanError:
        print(
            json.dumps(
                {
                    "mode": "not_found",
                    "target": key,
                    "symbol": None,
                    "overloads": [],
                    "hint": "No public declaration matched. Try a shorter name, an override_id, "
                    "or 'search <keyword> --profile <id>'.",
                },
                ensure_ascii=False,
                indent=2,
            )
        )
        return 3
    _print_json(payload)
    return 0


def _lint(fmt: str) -> int:
    import api_lint

    result = api_lint.lint()
    if fmt == "json":
        _print_json(result)
    else:
        d = result["data"]
        print(
            f"layout={d['layout']} declarations={d['declarations']} "
            f"annotated={d['annotated']} errors={d['error_count']} warnings={d['warning_count']}"
        )
        for e in d["errors"]:
            print(f"  ERROR   {e}")
        for w in d["warnings"]:
            print(f"  WARN    {w}")
    return 0 if result["ok"] else 1


def _eval(k: int | None, verbose: bool) -> int:
    import eval_retrieval

    argv = ["--k", str(k)] if k else []
    if verbose:
        argv.append("--verbose")
    return eval_retrieval.main(argv)


def _facts(argv: list[str]) -> int:
    """Delegate to the hardware-facts skill's public CLI, sharing its exit codes."""
    import subprocess  # noqa: PLC0415

    query_cli = HERE.parents[1] / "facts" / "query.py"
    return subprocess.run(
        [sys.executable, str(query_cli), *argv], check=False
    ).returncode


def _test() -> int:
    import unittest

    suite = unittest.defaultTestLoader.discover(str(HERE.parent / "tests"))
    # knowledge.py is the entry point for OKF document queries but is not
    # imported by lint/eval, so run its self-check here too.
    import knowledge  # noqa: PLC0415

    knowledge_ok = knowledge.lint() == 0
    result = unittest.TextTestRunner(verbosity=1).run(suite)

    # 事实库的单元测试与 bundle 契约校验在另一个 Skill 里，通过它的公开入口跑。
    import subprocess  # noqa: PLC0415

    hardware_root = HERE.parents[1] / "facts"
    bundle = subprocess.run(
        [sys.executable, str(hardware_root / "check_bundle.py")],
        capture_output=True,
        text=True,
        check=False,
    )
    hardware_tests = subprocess.run(
        [
            sys.executable,
            "-m",
            "unittest",
            "discover",
            "-s",
            str(hardware_root / "tests"),
            "-v",
        ],
        capture_output=True,
        text=True,
        check=False,
    )
    print(bundle.stdout.strip())
    print(hardware_tests.stderr.strip()[-600:])
    return (
        0
        if result.wasSuccessful()
        and knowledge_ok
        and bundle.returncode == 0
        and hardware_tests.returncode == 0
        else 1
    )


if __name__ == "__main__":
    raise SystemExit(main())
