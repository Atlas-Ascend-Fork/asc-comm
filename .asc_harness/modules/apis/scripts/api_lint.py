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
"""Validate Jetty / work-queue API annotations against the declared schema.

The schema is the contract: it defines which profile each declaration belongs
to and which fields that profile requires or forbids. Nothing about parameter
semantics is hardcoded here, so a signature change only requires updating the
Doxygen comment next to it -- never this file.

    python3 api_lint.py [--format text|json]

Exit codes: 0 no errors, 1 errors found, 2 schema/fixture problem.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(HERE)
SCHEMA_PATH = HERE.parent / "schema" / "jetty-api-schema.json"

sys.path.insert(0, str(HERE))
import api_scanner  # noqa: E402


FORBIDDEN_INTERNAL_SYMBOLS = (
    "JettyImpl",
    "HcommJettyImpl",
    "_impl.h",
    "platform_v310/",
    "urma_jetty_impl",
)


def load_schema() -> dict[str, Any]:
    if not SCHEMA_PATH.is_file():
        raise FileNotFoundError(f"missing schema: {SCHEMA_PATH}")
    return json.loads(SCHEMA_PATH.read_text(encoding="utf-8"))


def lint() -> dict[str, Any]:
    schema = load_schema()
    profiles = schema["profiles"]
    known_archs = set(schema["known_archs"])
    field_names = {f["name"] for f in schema["fields"]}
    enum_fields = {
        "publish_mode": set(schema["publish_mode_values"]),
    }

    errors: list[str] = []
    warnings: list[str] = []
    decls = api_scanner.scan()

    # Cross-check against the raw annotations: if the scanner drops a declaration,
    # the per-declaration checks below still pass and coverage silently becomes
    # "100%". Comparing against the raw tag count catches that.
    raw_ids = api_scanner.raw_override_ids()
    scanned_ids = {d.override_id for d in decls if d.override_id}
    for missing in sorted(raw_ids - scanned_ids):
        errors.append(f"@override_id '{missing}' is annotated but not scanned")

    seen: dict[str, str] = {}
    for d in decls:
        where = f"{d.path}:{d.start_line} ({d.method})"
        tags = d.tags

        if not d.annotated:
            warnings.append(f"unannotated declaration: {where}")
            continue

        # 1. Universal required fields.
        for req in ("override_id", "archs", "ingroup"):
            if req not in tags:
                errors.append(f"missing @{req}: {where}")

        # 2. Profile must exist.
        group = tags.get("ingroup", "")
        if group and group not in profiles:
            errors.append(f"unknown @ingroup '{group}': {where}")
            continue
        prof = profiles.get(group, {})
        if prof:
            for req in prof.get("required_fields", []):
                if req not in tags:
                    errors.append(f"profile '{group}' requires @{req}: {where}")
            for forb in prof.get("forbidden_fields", []):
                if forb in tags:
                    errors.append(f"profile '{group}' forbids @{forb}: {where}")
            allowed = (
                set(prof.get("required_fields", []))
                | set(prof.get("allowed_extra_fields", []))
                | {"override_id", "archs", "ingroup", "paired_api", "precondition"}
            )
            for tag in tags:
                # `forbidden_fields` is already reported above; only flag tags
                # that are neither required, allowed nor explicitly forbidden.
                if (
                    tag in field_names
                    and tag not in allowed
                    and tag not in prof.get("forbidden_fields", [])
                ):
                    errors.append(f"profile '{group}' does not allow @{tag}: {where}")

        # 3. Unknown tags are a schema drift signal.
        for tag in tags:
            if tag not in field_names:
                errors.append(f"unknown tag @{tag} (not in schema.fields): {where}")

        # 4. ID uniqueness.
        if d.override_id in seen:
            errors.append(
                f"duplicate @override_id '{d.override_id}': {where} and {seen[d.override_id]}"
            )
        seen[d.override_id] = where

        # 5. Arch values.
        for a in d.archs:
            if a != "all" and a not in known_archs:
                errors.append(f"unknown arch '{a}' in @archs: {where}")

        # 6. Enum values.
        for tag, values in enum_fields.items():
            if tag in tags and tags[tag] not in values:
                errors.append(
                    f"@{tag} must be one of {sorted(values)}, got '{tags[tag]}': {where}"
                )

        # 7. wqe_cost must be a positive integer or an inclusive range such as 1..4.
        if "wqe_cost" in tags:
            cost = tags["wqe_cost"]
            if not re.fullmatch(r"[1-9][0-9]*(?:\.\.[1-9][0-9]*)?", cost):
                errors.append(
                    f"@wqe_cost must be a positive integer or an inclusive range: {where}"
                )
            elif ".." in cost:
                lo, hi = (int(v) for v in cost.split(".."))
                if lo > hi:
                    errors.append(f"@wqe_cost range must satisfy low <= high: {where}")

        # 7b. completion is "main[:notify]", both parts must be enumerated.
        if "completion" in tags:
            main, _, sub = tags["completion"].partition(":")
            if main not in set(schema["completion_values"]):
                errors.append(
                    f"@completion main value must be one of "
                    f"{schema['completion_values']}, got '{main}': {where}"
                )
            if sub and sub not in set(schema["completion_notify_values"]):
                errors.append(
                    f"@completion notify value must be one of "
                    f"{schema['completion_notify_values']}, got '{sub}': {where}"
                )

        # 8. Internal symbols must not leak into public comments.
        blob = " ".join([d.brief, d.notes, *tags.values()])
        blob += " " + " ".join(p["description"] for p in d.params)
        blob += " " + " ".join(t["description"] for t in d.tparams)
        for sym in FORBIDDEN_INTERNAL_SYMBOLS:
            if sym in blob:
                errors.append(
                    f"internal symbol '{sym}' leaks into public comment: {where}"
                )

    # 9. paired_api references must resolve.
    if not errors:
        for d in decls:
            ref = d.tags.get("paired_api", "")
            if not ref:
                continue
            for target in ref.split():
                if target not in seen:
                    errors.append(
                        f"@paired_api references unknown id '{target}': "
                        f"{d.path}:{d.start_line}"
                    )

    return {
        "ok": not errors,
        "data": {
            "layout": api_scanner.detect_layout().name
            if api_scanner.detect_layout()
            else None,
            "declarations": len(decls),
            "raw_annotations": len(raw_ids),
            "annotated": sum(1 for d in decls if d.annotated),
            "errors": errors,
            "warnings": warnings,
            "error_count": len(errors),
            "warning_count": len(warnings),
        },
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--format", choices=("text", "json"), default="json")
    args = ap.parse_args(argv)
    try:
        result = lint()
    except (OSError, ValueError) as exc:
        print(f"ERROR {exc}", file=sys.stderr)
        return 2
    if args.format == "json":
        print(json.dumps(result, ensure_ascii=False, indent=2))
    else:
        d = result["data"]
        print(
            f"layout={d['layout']} declarations={d['declarations']} "
            f"annotated={d['annotated']} errors={d['error_count']} warnings={d['warning_count']}"
        )
        for e in d["errors"]:
            print(f"  ERROR   {e}")
        for w in d["warnings"][:10]:
            print(f"  WARN    {w}")
        if len(d["warnings"]) > 10:
            print(f"  ... {len(d['warnings']) - 10} more warnings")
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
