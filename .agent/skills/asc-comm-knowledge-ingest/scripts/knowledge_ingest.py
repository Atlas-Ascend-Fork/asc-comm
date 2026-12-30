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
"""asc-comm 知识卡入库与导航同步。"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(Path(__file__))
OKFTYPES = {"reference.api", "guide", "practice", "runbook", "example", "concept"}


def render_front_matter(meta: dict) -> str:
    lines = ["---"]
    lines.append(f"okftype: {meta['okftype']}")
    description = meta["description"].replace('"', "'")
    lines.append(f'description: "{description}"')
    lines.append("tag:")
    for item in meta["tag"]:
        for key, values in item.items():
            lines.append(f"  - {key}: [{', '.join(values)}]")
    lines.append("dependencies:")
    for dep in meta.get("dependencies", []):
        lines.append(f"  - path: {dep['path']}")
        lines.append(f"    kind: {dep.get('kind', 'related')}")
        if dep.get("override_id"):
            lines.append(f"    override_id: {dep['override_id']}")
    lines.append(f'version: "{meta["version"]}"')
    lines.append(f"status: {meta.get('status', 'draft')}")
    if meta.get("aliases"):
        lines.append("aliases:")
        for alias in meta["aliases"]:
            lines.append(f"  - {alias}")
    lines.append("---")
    return "\n".join(lines) + "\n"


def fail(message: str) -> int:
    print(f"ERROR {message}", file=sys.stderr)
    return 2


def cmd_create(args: argparse.Namespace) -> int:
    target = ROOT / args.path
    if target.exists():
        return fail(f"refuse to overwrite existing file: {args.path}")
    if not args.path.startswith(("docs/", "examples/")):
        return fail(f"path outside docs/ or examples/: {args.path}")
    if args.okftype not in OKFTYPES:
        return fail(f"unsupported okftype: {args.okftype}")
    tags: dict[str, list[str]] = {}
    for raw in args.tag or []:
        if "." not in raw:
            return fail(f"tag must be namespace.value, got {raw!r}")
        namespace, value = raw.split(".", 1)
        tags.setdefault(namespace, []).append(value)
    if not tags.get("roles"):
        return fail("at least one roles.* tag is required")
    body = Path(args.body_file).read_text(encoding="utf-8") if args.body_file else ""
    if not body.strip():
        return fail("body is empty")
    heading = re.search(r"(?m)^#\s+(.+?)\s*$", body)
    if heading:
        if heading.group(1).strip() != args.title.strip():
            return fail(
                f"body heading {heading.group(1)!r} does not match --title {args.title!r}"
            )
    else:
        body = f"# {args.title.strip()}\n\n{body.lstrip()}"
    meta = {
        "okftype": args.okftype,
        "description": args.description,
        "tag": [tags],
        "version": args.version,
        "status": args.status,
        "dependencies": [{"path": dep, "kind": "related"} for dep in args.dependency],
    }
    if args.alias:
        if len(set(args.alias)) != len(args.alias):
            return fail("aliases contain duplicates")
        meta["aliases"] = args.alias
    content = render_front_matter(meta) + "\n" + body
    if args.dry_run:
        print(content)
        print("---")
        print(f"DRY-RUN would create {args.path}")
        return 0
    target.parent.mkdir(parents=True, exist_ok=True)
    with target.open("x", encoding="utf-8") as handle:
        handle.write(content)
    print(f"created {args.path}")
    return 0


def cmd_sync_indexes(args: argparse.Namespace) -> int:
    base = ROOT / args.path
    if not base.is_dir():
        return fail(f"not a directory: {args.path}")
    changed: list[str] = []
    directories = [base, *sorted(base.rglob("*"))]
    for directory in directories:
        if not directory.is_dir():
            continue
        entries = sorted(
            [
                p
                for p in directory.iterdir()
                if p.is_file()
                and p.suffix == ".md"
                and p.name not in ("index.md", "README.md")
            ],
            key=lambda p: p.name,
        )
        if not entries:
            continue
        lines = [f"# {directory.name or args.path}", ""]
        for entry in entries:
            lines.append(f"- [{entry.stem}]({entry.name})")
        content = "\n".join(lines) + "\n"
        # A directory may already keep its navigation in README.md; that is an
        # intentional layout, so treat it as authoritative instead of proposing
        # a duplicate index.md next to it.
        readme = directory / "README.md"
        if readme.is_file() and not (directory / "index.md").exists():
            continue
        target = directory / "index.md"
        if target.exists() and target.read_text(encoding="utf-8") == content:
            continue
        if not args.dry_run and not args.check:
            target.write_text(content, encoding="utf-8")
        changed.append(str(target.relative_to(ROOT)))
    if args.check:
        if not changed:
            print(f"index pages up to date: {args.path}")
            return 0
        print(
            f"index pages are out of date ({len(changed)}); "
            "run sync-indexes without --check",
            file=sys.stderr,
        )
        for item in changed:
            print(f"  {item}", file=sys.stderr)
        if len(changed) > 50:
            print(
                "more than 50 pages differ; check that --path is scoped to the "
                "intended knowledge tree",
                file=sys.stderr,
            )
        return 1
    print("changed:", len(changed))
    for item in changed:
        print(" ", item)
    return 0


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    create = sub.add_parser("create")
    create.add_argument("--path", required=True)
    create.add_argument("--title", required=True)
    create.add_argument("--description", required=True)
    create.add_argument("--dependency", action="append", default=[])
    create.add_argument("--tag", action="append", default=[])
    create.add_argument(
        "--alias",
        action="append",
        default=[],
        help="stable search name declared on this card",
    )
    create.add_argument("--body-file")
    create.add_argument("--okftype", default="guide")
    create.add_argument("--version", default=">=9.2.0")
    create.add_argument("--status", choices=("draft", "stable"), default="draft")
    create.add_argument("--dry-run", action="store_true")
    sync = sub.add_parser("sync-indexes")
    sync.add_argument("--path", required=True)
    sync.add_argument("--dry-run", action="store_true")
    sync.add_argument("--check", action="store_true")
    return parser


def main() -> int:
    args = make_parser().parse_args()
    if args.command == "create":
        return cmd_create(args)
    if args.command == "sync-indexes":
        return cmd_sync_indexes(args)
    return fail(f"unknown command: {args.command}")


if __name__ == "__main__":
    sys.exit(main())
