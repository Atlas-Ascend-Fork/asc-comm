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
"""Build and query the asc-comm annotated knowledge index."""

from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import math
import os
import re
import sys
from pathlib import Path
from typing import Any


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(Path(__file__))
INDEX_PATH = ROOT / ".cache" / "knowledge-index.json"
ENV_PATH = ROOT / ".asc_harness" / "knowledge.env"
ARCH_ENV_KEY = "ASCCOMM_KNOWLEDGE_ARCH"
SCHEMA_VERSION = 2

ALLOWED_FIELDS = {
    "okftype",
    "description",
    "tag",
    "dependencies",
    "version",
    "status",
    "verified",
    "aliases",
}
STATUSES = {"draft", "stable"}
OKFTYPES = {"reference.api", "guide", "practice", "runbook", "example", "concept"}
TAG_NAMESPACES = {"roles", "operations", "traits"}
DEPENDENCY_KINDS = {"related", "requires", "constrained_by", "example"}
TRUST_TIERS = {"unverified", "machine-confirmed", "human-reviewed"}
TRUST_WEIGHTS = {"unverified": 0.8, "machine-confirmed": 0.9, "human-reviewed": 1.0}
SOURCE_SUFFIXES = {".asc", ".c", ".cc", ".cpp", ".cxx", ".h", ".hpp"}
MARKER_RE = re.compile(r"^[ \t]*//![ \t]*\[(?P<ids>[^\]]+)\][ \t]*$", re.MULTILINE)


class AnnotationError(ValueError):
    pass


def rel(path: Path) -> str:
    return path.relative_to(ROOT).as_posix()


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def clean_scalar(value: str) -> Any:
    value = value.strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in {"'", '"'}:
        return value[1:-1]
    if value == "[]":
        return []
    return value


def parse_inline_list(value: str) -> list[str]:
    value = value.strip()
    if not value:
        return []
    if value.startswith("[") and value.endswith("]"):
        value = value[1:-1]
        return [
            item.strip().strip(chr(39)) for item in value.split(",") if item.strip()
        ]
    return [value]


def split_front_matter(text: str) -> tuple[dict[str, Any], str, int]:
    text = text.replace("\r\n", "\n")
    if not text.startswith("---\n"):
        raise AnnotationError("missing YAML front matter")
    end = text.find("\n---", 4)
    if end < 0:
        raise AnnotationError("front matter is not terminated")
    raw = text[4:end]
    body = text[end + 4 :].lstrip("\n")
    data: dict[str, Any] = {}
    current_top: str | None = None
    current_item: dict[str, Any] | None = None

    for line in raw.splitlines():
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        top = re.match(r"^([A-Za-z_][A-Za-z0-9_]*):(?:\s*(.*))?$", line)
        if top:
            key, value = top.group(1), top.group(2) or ""
            current_top = key
            current_item = None
            if value:
                data[key] = (
                    parse_inline_list(value)
                    if value.strip().startswith("[")
                    else clean_scalar(value)
                )
            else:
                data[key] = []
            continue

        tag_item = re.match(
            r"^[ \t]*-[ \t]+(roles|operations|traits):[ \t]*(.*)$", line
        )
        if tag_item and current_top == "tag":
            data.setdefault("tag", []).append(
                {tag_item.group(1): parse_inline_list(tag_item.group(2))}
            )
            continue

        alias_item = re.match(r"^[ \t]*-[ \t]+(.+)$", line)
        if alias_item and current_top == "aliases":
            data.setdefault("aliases", []).append(clean_scalar(alias_item.group(1)))
            continue

        dep_path = re.match(r"^[ \t]*-[ \t]+path:[ \t]*(.*)$", line)
        if dep_path and current_top == "dependencies":
            current_item = {"path": clean_scalar(dep_path.group(1))}
            data.setdefault("dependencies", []).append(current_item)
            continue

        dep_field = re.match(r"^[ \t]+(kind|condition|override_id):[ \t]*(.*)$", line)
        if dep_field and current_top == "dependencies" and current_item is not None:
            current_item[dep_field.group(1)] = clean_scalar(dep_field.group(2))
            continue

        verified_item = re.match(r"^[ \t]*-[ \t]+by:[ \t]*(.*)$", line)
        if verified_item and current_top == "verified":
            current_item = {"by": clean_scalar(verified_item.group(1))}
            data.setdefault("verified", []).append(current_item)
            continue

        verified_field = re.match(r"^[ \t]+(by|at):[ \t]*(.*)$", line)
        if verified_field and current_top == "verified" and current_item is not None:
            current_item[verified_field.group(1)] = clean_scalar(
                verified_field.group(2)
            )
            continue

        raise AnnotationError(f"unsupported front matter line: {line!r}")

    return data, body, text.count("\n", 0, end) + 1


def verification_events(meta: dict[str, Any]) -> list[dict[str, Any]]:
    """Return OKF verification events; status and trust tier are independent."""
    value = meta.get("verified")
    if isinstance(value, dict):
        return [value]
    if isinstance(value, list):
        return [event for event in value if isinstance(event, dict)]
    return []


def trust_tier(meta: dict[str, Any]) -> str:
    """Derive the trust tier from real verification events only."""
    events = verification_events(meta)
    if any(str(event.get("by", "")).startswith("human:") for event in events):
        return "human-reviewed"
    if events:
        return "machine-confirmed"
    return "unverified"


def markdown_files() -> list[Path]:
    docs = [
        p
        for p in (ROOT / "docs").rglob("*.md")
        if ".cache" not in p.parts and "knowledge" not in p.parts
    ]
    examples = [
        p for p in (ROOT / "examples").rglob("README*.md") if "build" not in p.parts
    ]
    return sorted(docs + examples, key=rel)


def parse_markdown(path: Path, errors: list[str]) -> dict[str, Any] | None:
    try:
        text = path.read_text(encoding="utf-8")
        if not text.startswith("---\n") and not text.startswith("---\r\n"):
            return None
        meta, body, fm_end_line = split_front_matter(text)
    except (OSError, UnicodeError, AnnotationError) as exc:
        errors.append(f"{rel(path)}:{getattr(exc, 'line', 1)}: {exc}")
        return None

    extra = sorted(set(meta) - ALLOWED_FIELDS)
    if extra:
        errors.append(f"{rel(path)}:{fm_end_line}: fields outside slim header: {extra}")
    if meta.get("okftype") not in OKFTYPES:
        errors.append(
            f"{rel(path)}:{fm_end_line}: invalid okftype {meta.get('okftype')!r}"
        )
    if not isinstance(meta.get("description"), str) or not meta.get("description"):
        errors.append(f"{rel(path)}:{fm_end_line}: description is required")
    if not isinstance(meta.get("version"), str) or not meta.get("version"):
        errors.append(f"{rel(path)}:{fm_end_line}: version is required")
    if meta.get("status", "draft") not in STATUSES:
        errors.append(
            f"{rel(path)}:{fm_end_line}: invalid status {meta.get('status')!r}"
        )

    verified_events = verification_events(meta)
    for index, event in enumerate(verified_events):
        if (
            set(event) != {"by", "at"}
            or not str(event.get("by", "")).strip()
            or not str(event.get("at", "")).strip()
        ):
            errors.append(
                f"{rel(path)}:{fm_end_line}: invalid verified event {index}; expected by/at"
            )
    if "verified" in meta and not verified_events:
        errors.append(
            f"{rel(path)}:{fm_end_line}: verified must list at least one event"
        )

    aliases = meta.get("aliases", [])
    if not isinstance(aliases, list) or any(
        not isinstance(a, str) or not a.strip() for a in aliases
    ):
        errors.append(
            f"{rel(path)}:{fm_end_line}: aliases must be a list of nonempty strings"
        )
        aliases = []
    elif len(set(aliases)) != len(aliases):
        errors.append(
            f"{rel(path)}:{fm_end_line}: aliases contains duplicates: {aliases}"
        )

    tags = meta.get("tag", [])
    if not isinstance(tags, list) or not tags:
        errors.append(f"{rel(path)}:{fm_end_line}: tag is required")
    else:
        for item in tags:
            if not isinstance(item, dict) or not item:
                errors.append(f"{rel(path)}:{fm_end_line}: invalid tag entry")
                continue
            for namespace, values in item.items():
                if namespace not in TAG_NAMESPACES:
                    errors.append(
                        f"{rel(path)}:{fm_end_line}: unknown tag namespace {namespace!r}"
                    )
                if not isinstance(values, list) or not values:
                    errors.append(
                        f"{rel(path)}:{fm_end_line}: empty tag namespace {namespace!r}"
                    )
        if not any("roles" in item for item in tags if isinstance(item, dict)):
            errors.append(f"{rel(path)}:{fm_end_line}: roles tag is required")

    dependencies = meta.get("dependencies", [])
    if not isinstance(dependencies, list):
        errors.append(f"{rel(path)}:{fm_end_line}: dependencies must be a list")
        dependencies = []
    for dep in dependencies:
        if not isinstance(dep, dict) or not dep.get("path"):
            errors.append(f"{rel(path)}:{fm_end_line}: invalid dependency entry")
            continue
        if dep.get("kind", "related") not in DEPENDENCY_KINDS:
            errors.append(
                f"{rel(path)}:{fm_end_line}: invalid dependency kind {dep.get('kind')!r}"
            )
        if dep.get("override_id") and not re.fullmatch(
            r"[A-Za-z0-9_.:-]+", dep["override_id"]
        ):
            errors.append(
                f"{rel(path)}:{fm_end_line}: invalid override_id in dependency: {dep['override_id']!r}"
            )
        if not (ROOT / dep["path"]).is_file():
            errors.append(
                f"{rel(path)}:{fm_end_line}: dependency path does not exist: {dep['path']}"
            )

    title_match = re.search(r"^#\s+(.+?)\s*$", body, re.MULTILINE)
    title = title_match.group(1).strip() if title_match else path.stem
    # Aliases are stable search names. They normally appear in this card, but a
    # shared term such as 队列深度 may be worded 队列容量 on this page while other
    # pages in the same module use the query term. The cross-page check below
    # catches pasted-in names that no card discusses, without forcing every
    # alias to be a verbatim substring of one page.
    api_names = (
        sorted(set(re.findall(r"\b([A-Z][A-Za-z0-9_]*)\s*\(", body)))
        if meta.get("okftype") == "reference.api"
        else []
    )

    return {
        "path": rel(path),
        "sha256": sha256_file(path),
        "okftype": meta.get("okftype", ""),
        "description": meta.get("description", ""),
        "tag": tags,
        "dependencies": dependencies,
        "version": meta.get("version", ""),
        # The slim-header contract defaults an omitted status to draft. Keep
        # that default in the parsed document so filters and result payloads
        # see the same lifecycle state that lint validates.
        "status": meta.get("status", "draft"),
        "verified": verification_events(meta),
        "aliases": aliases,
        "title": title,
        "api_names": api_names,
        "body": body,
    }


DOXY_BLOCK_RE = re.compile(r"/\*!(?P<comment>.*?)\*/", re.DOTALL)
OVERRIDE_RE = re.compile(r"@override_id\s+([A-Za-z0-9_.:-]+)")
ARCHS_RE = re.compile(r"@archs\s+([0-9A-Za-z ]+)")
PARAM_RE = re.compile(
    r"@param\s+\[(?P<direction>[^\]]+)\]\s+(?P<name>[A-Za-z_][A-Za-z0-9_]*)(?::(?P<desc>.*))?"
)


def parse_headers(
    errors: list[str],
) -> tuple[list[dict[str, Any]], dict[str, list[dict[str, Any]]]]:
    headers: list[dict[str, Any]] = []
    by_method: dict[str, list[dict[str, Any]]] = {}
    seen_ids: dict[str, str] = {}

    for path in sorted((ROOT / "include").rglob("*.h"), key=rel):
        try:
            text = path.read_text(encoding="utf-8")
        except (OSError, UnicodeError) as exc:
            errors.append(f"{rel(path)}: cannot read header: {exc}")
            continue

        for match in DOXY_BLOCK_RE.finditer(text):
            comment = match.group("comment")
            override = OVERRIDE_RE.search(comment)
            if not override:
                continue
            override_id = override.group(1)
            line_no = text.count("\n", 0, match.start()) + 1
            if override_id in seen_ids:
                errors.append(
                    f"{rel(path)}:{line_no}: duplicate @override_id {override_id}; first in {seen_ids[override_id]}"
                )
                continue
            seen_ids[override_id] = f"{rel(path)}:{line_no}"

            arch_match = ARCHS_RE.search(comment)
            archs = sorted(set((arch_match.group(1) if arch_match else "").split()))
            if not archs:
                errors.append(
                    f"{rel(path)}:{line_no}: @archs is required for {override_id}"
                )

            params = []
            for param in PARAM_RE.finditer(comment):
                params.append(
                    {
                        "name": param.group("name"),
                        "direction": param.group("direction").replace(" ", ""),
                        "description": (param.group("desc") or "").strip(),
                    }
                )
            declaration = ""
            semicolon = text.find(";", match.end())
            if 0 <= semicolon - match.end() <= 3000:
                declaration = text[match.end() : semicolon].strip()
            name_match = re.search(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\(", declaration)
            method_name = name_match.group(1) if name_match else ""
            if not method_name:
                errors.append(
                    f"{rel(path)}:{line_no}: cannot find declaration for {override_id}"
                )
                continue

            entry = {
                "override_id": override_id,
                "path": rel(path),
                "line": line_no,
                "method": method_name,
                "archs": archs,
                "params": params,
                "declaration": re.sub(r"\s+", " ", declaration),
            }
            headers.append(entry)
            by_method.setdefault(method_name, []).append(entry)

    return sorted(headers, key=lambda item: (item["path"], item["line"])), by_method


def parse_examples(errors: list[str]) -> dict[str, list[dict[str, Any]]]:
    examples: dict[str, list[dict[str, Any]]] = {}
    roots = [ROOT / "examples"]
    for root in roots:
        for path in sorted(root.rglob("*"), key=rel):
            if (
                not path.is_file()
                or path.suffix.lower() not in SOURCE_SUFFIXES
                or "build" in path.parts
            ):
                continue
            try:
                text = path.read_text(encoding="utf-8", errors="replace")
            except OSError as exc:
                errors.append(f"{rel(path)}: cannot read example: {exc}")
                continue
            active: tuple[frozenset[str], int] | None = None
            for match in MARKER_RE.finditer(text):
                ids = frozenset(
                    item.strip()
                    for item in match.group("ids").split(",")
                    if item.strip()
                )
                line_no = text.count("\n", 0, match.start()) + 1
                if active is None:
                    active = (ids, line_no)
                    continue
                if ids != active[0]:
                    errors.append(
                        f"{rel(path)}:{line_no}: unpaired or nested marker; expected {sorted(active[0])}, got {sorted(ids)}"
                    )
                    active = None
                    continue
                entry = {
                    "path": rel(path),
                    "start_line": active[1] + 1,
                    "end_line": line_no - 1,
                }
                for override_id in sorted(ids):
                    examples.setdefault(override_id, []).append(entry)
                active = None
            if active is not None:
                errors.append(
                    f"{rel(path)}:{active[1]}: unclosed example marker {sorted(active[0])}"
                )
    return examples


def collect(
    errors: list[str],
) -> tuple[list[dict[str, Any]], list[dict[str, Any]], dict[str, list[dict[str, Any]]]]:
    # 显式循环，保持 Python 3.7 兼容（海象运算符需要 3.8）。
    documents = []
    for path in markdown_files():
        doc = parse_markdown(path, errors)
        if doc is not None:
            documents.append(doc)
    headers, headers_by_method = parse_headers(errors)
    examples = parse_examples(errors)

    # A declared alias must name something the module actually discusses. Check
    # against every card body so a shared term can be worded differently on one
    # page, while a pasted-in name that appears nowhere is rejected.
    all_body_text = "\n".join(
        f"{doc['title']}\n{doc['description']}\n{doc['body']}" for doc in documents
    )
    for doc in documents:
        for alias in doc.get("aliases", []):
            if alias not in all_body_text:
                errors.append(
                    f"{doc['path']}: alias {alias!r} appears in no knowledge card; "
                    "declare the term on a card that discusses it"
                )

    known_ids = {item["override_id"] for item in headers}
    header_archs = {item["override_id"]: item["archs"] for item in headers}
    header_path_archs: dict[str, set[str]] = {}
    for item in headers:
        header_path_archs.setdefault(item["path"], set()).update(item["archs"])
    for override_id, entries in examples.items():
        if override_id not in known_ids:
            for entry in entries:
                errors.append(
                    f"{entry['path']}:{entry['start_line']}: marker references unknown override_id {override_id}"
                )

    for doc in documents:
        linked = []
        archs: set[str] = set()
        # dependencies[].override_id 是显式声明的权威关联；正文里的 Method( 形态
        # 只作兜底，因为不少 API 页正文是中文说明，不出现调用形态。
        for dep in doc["dependencies"]:
            if dep.get("override_id") in known_ids:
                linked.append(dep["override_id"])
                archs.update(header_archs[dep["override_id"]])
            elif dep.get("path") in header_path_archs:
                # 无 override_id 的依赖（如 concept 页关联整个头文件）按头文件
                # 已标注声明的架构并集推导，避免把 3510 专属页面误标为 agnostic。
                archs.update(header_path_archs[dep["path"]])
        for name in doc["api_names"]:
            for header in headers_by_method.get(name, []):
                linked.append(header["override_id"])
                archs.update(header["archs"])
        doc["apis"] = sorted(set(linked))
        doc["archs"] = sorted(archs)
        if doc["okftype"] == "reference.api" and not linked:
            errors.append(
                f"{doc['path']}: API document is not linked to any @override_id declaration"
            )

    return documents, headers, examples


def lint() -> int:
    errors: list[str] = []
    documents, headers, examples = collect(errors)
    if errors:
        for error in errors:
            print(f"ERROR {error}", file=sys.stderr)
        print(f"knowledge lint failed: {len(errors)} error(s)", file=sys.stderr)
        return 2
    print(
        f"knowledge lint passed: {len(documents)} documents, {len(headers)} headers, {len(examples)} example markers"
    )
    return 0


def coverage() -> int:
    """报告 Jetty 层标注覆盖率。其他层按约定不纳入标注范围。"""
    errors: list[str] = []
    documents, headers, examples = collect(errors)
    all_files = [
        path
        for path in markdown_files()
        if "/api/aicore/asccomm_work_queue/" in rel(path)
        and not path.name.startswith("_dump")
        and path.name not in ("README.md", "index.md")
    ]
    in_scope = {rel(path) for path in all_files}
    annotated = {doc["path"] for doc in documents} & in_scope

    # A declaration is documented when some OKF page names its override_id in
    # dependencies. Header annotations alone do not count: a caller looking for
    # prose, constraints or an example needs a page to read.
    linked: set[str] = set()
    for doc in documents:
        linked.update(doc.get("apis", []))
    undocumented = sorted(
        h["override_id"] for h in headers if h["override_id"] not in linked
    )

    by_dir: dict[str, list[int]] = {}
    for path in all_files:
        relative = rel(path)
        parts = Path(relative).parts
        # 分组到 docs/zh/api/aicore/asccomm_work_queue 这一层，再深就散了
        group = "/".join(parts[:4]) if len(parts) > 4 else "/".join(parts[:-1])
        counts = by_dir.setdefault(group, [0, 0])
        counts[1] += 1
        if relative in annotated:
            counts[0] += 1

    payload = {
        "total": len(all_files),
        "annotated": len(annotated),
        "scope": "docs/{zh,en}/api/aicore/asccomm_work_queue",
        "coverage": f"{len(annotated)}/{len(all_files)}",
        "rate": round(len(annotated) / len(all_files), 4) if all_files else 0.0,
        "declarations": len(headers),
        "documented_declarations": len(headers) - len(undocumented),
        "declaration_coverage": f"{len(headers) - len(undocumented)}/{len(headers)}",
        "undocumented_declarations": undocumented,
        "groups": [
            {
                "path": group,
                "annotated": done,
                "total": total,
                "rate": round(done / total, 3) if total else 0.0,
            }
            for group, (done, total) in sorted(
                by_dir.items(), key=lambda item: (-item[1][1], item[0])
            )
        ],
        "errors": errors,
    }
    print(json.dumps(payload, ensure_ascii=False, indent=2))
    return 0 if not errors else 2


def source_fingerprint() -> str:
    """把所有参与索引的源文件内容聚合成一个指纹，用于判断索引是否过期。"""
    digest = hashlib.sha256()
    paths = markdown_files()
    paths += sorted((ROOT / "include").rglob("*.h"), key=rel)
    paths += [
        p
        for p in sorted((ROOT / "examples").rglob("*"), key=rel)
        if p.is_file()
        and p.suffix.lower() in SOURCE_SUFFIXES
        and "build" not in p.parts
    ]
    for path in sorted(set(paths), key=rel):
        try:
            content = path.read_bytes()
        except OSError:
            continue
        digest.update(rel(path).encode("utf-8"))
        digest.update(b"\0")
        digest.update(content)
        digest.update(b"\0")
    return digest.hexdigest()


def build() -> int:
    errors: list[str] = []
    documents, headers, examples = collect(errors)
    if errors:
        for error in errors:
            print(f"ERROR {error}", file=sys.stderr)
        return 2

    for doc in documents:
        # 正文只抽取关键词进索引，用于中文语义检索；全文不进索引，读取时回源文件。
        body_text = doc.pop("body", "").lower()
        source_path = ROOT / doc["path"]
        doc["card_sha256"] = sha256_file(source_path) if source_path.is_file() else ""
        # “产品支持情况”是每页都有的模板段，不参与相关性计算，否则通用词
        # 会让所有页面得分趋同。
        body_text = re.sub(
            r"## 产品支持情况.*?(?=\n## |\Z)",
            "",
            body_text,
            count=1,
            flags=re.S,
        )

        counts: dict[str, int] = {}
        for token in query_tokens(body_text):
            counts[token] = counts.get(token, 0) + 1
        doc["keywords"] = sorted(counts)
        doc["body_counts"] = counts
    fingerprint = source_fingerprint()
    payload = {
        "schema_version": SCHEMA_VERSION,
        "documents": documents,
        "headers": headers,
        "examples": examples,
        "source_fingerprint": fingerprint,
        "built_at": datetime.datetime.now().isoformat(timespec="seconds"),
    }
    INDEX_PATH.parent.mkdir(parents=True, exist_ok=True)
    temporary = INDEX_PATH.with_suffix(".tmp")
    temporary.write_text(
        json.dumps(payload, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    temporary.replace(INDEX_PATH)
    print(
        f"knowledge index written: {rel(INDEX_PATH)} ({len(documents)} documents, {len(headers)} declarations)"
    )
    return 0


def load_index() -> dict[str, Any]:
    if not INDEX_PATH.is_file():
        raise AnnotationError(f"index is missing; run build first: {rel(INDEX_PATH)}")
    try:
        payload = json.loads(INDEX_PATH.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise AnnotationError(f"cannot load index {rel(INDEX_PATH)}: {exc}") from exc
    if payload.get("schema_version") != SCHEMA_VERSION:
        raise AnnotationError(
            f"unsupported index schema version: {payload.get('schema_version')!r}"
        )
    if payload.get("source_fingerprint") != source_fingerprint():
        raise AnnotationError(
            "index is stale; sources changed after the last build, run build first: "
            f"{rel(INDEX_PATH)}"
        )
    return payload


TYPE_ALIASES = {
    "api": "reference.api",
    "guide": "guide",
    "practice": "practice",
    "runbook": "runbook",
    "example": "example",
    "concept": "concept",
}


WORD_PIECE_RE = re.compile(r"[A-Z]+(?![a-z])|[A-Z][a-z0-9]*|[a-z0-9]+")


def word_pieces(word: str) -> list[str]:
    """Split an ASCII identifier into camelCase / separator-delimited pieces."""
    pieces: list[str] = []
    for chunk in re.split(r"[^A-Za-z0-9]+", word):
        for part in WORD_PIECE_RE.findall(chunk):
            if len(part) >= 2 and re.search(r"[A-Za-z]", part):
                pieces.append(part.lower())
    return pieces


def query_tokens(query: str) -> list[str]:
    """ASCII 词整词切分并补驼峰子词；CJK 用二元组，避免依赖分词库也能召回“超时周期”。"""
    tokens: list[str] = []
    seen: set[str] = set()

    def add(token: str) -> None:
        if token and token not in seen:
            seen.add(token)
            tokens.append(token)

    # Tokenize before lowercasing so camelCase boundaries survive.
    for word in re.findall(r"[A-Za-z0-9_]+|[\u4e00-\u9fff]+", query):
        if re.fullmatch(r"[\u4e00-\u9fff]+", word):
            if len(word) == 1:
                add(word)
            else:
                for index in range(len(word) - 1):
                    add(word[index : index + 2])
            continue
        lowered = word.lower()
        add(lowered)
        for piece in word_pieces(word):
            if piece != lowered:
                add(piece)
    return tokens


CJK_NOISE_BIGRAMS = {
    "怎么",
    "什么",
    "如何",
    "是否",
    "可以",
    "能否",
    "怎样",
    "哪些",
    "哪个",
    "后怎",
    "么等",
    "么做",
    "么样",
    "为什",
    "需要",
    "应该",
    "进行",
}


def content_tokens(query: str) -> list[str]:
    """Query tokens with conversational CJK noise removed.

    A natural-language question mixes real technical terms (提交, 等待, 完成)
    with discourse words (怎么). Their bigrams are useless for relevance and
    cross-boundary bigrams such as 后怎 are pure noise. Drop them before scoring
    so that a technical term matches independently of sentence position.
    """
    tokens = query_tokens(query)
    return [token for token in tokens if token not in CJK_NOISE_BIGRAMS]


def expand_query_terms(query: str) -> list[str]:
    """Return the query's content tokens; term expansion lives in card aliases."""
    return content_tokens(query)


def score_document(
    doc: dict[str, Any],
    query: str,
    match: str = "literal",
    idf: dict[str, float] | None = None,
) -> float:
    q = query.strip().lower()
    title = doc.get("title", "").lower()
    description = doc.get("description", "").lower()
    score = 0.0
    if q and q == title:
        score += 120
    if q and q in title:
        score += 70
    # 标题的 token 命中比正文命中更能说明“这一页在讲这件事”。
    title_tokens = set(query_tokens(title))
    has_cjk = bool(re.search(r"[\u4e00-\u9fff]", query))
    query_terms = expand_query_terms(query) if match == "text" else []
    # A camelCase identifier is another spelling of the same symbol, so its
    # pieces participate even in literal mode: WriteWithNotify must reach
    # write_with_notify_nbi, where the substring test alone cannot.
    if match == "literal" and has_cjk:
        query_terms = expand_query_terms(query)
    elif match == "literal":
        pieces = word_pieces(query)
        query_terms = pieces if len(pieces) > 1 else []
    for token in query_terms:
        if token in title_tokens:
            score += 40
    if q and q in description:
        score += 45
    alias_text = " ".join(str(a) for a in doc.get("aliases", [])).lower()
    for token in query_terms:
        if token in alias_text:
            score += 50
        if token in title:
            score += 18
        if token in description:
            score += 10
        if token in doc.get("keywords", []):
            weight = (idf or {}).get(token, 1.0)
            score += 3 * weight * min(3, doc["body_counts"].get(token, 0))
        if token in json.dumps(doc.get("tag", []), ensure_ascii=False).lower():
            score += 8
        if token in " ".join(doc.get("apis", [])).lower():
            score += 12
    return score


def search_payload(args: argparse.Namespace) -> dict[str, Any]:
    """Return the raw search result without printing or mapping exit codes."""
    payload = load_index()
    index_meta = {
        "schema_version": payload.get("schema_version"),
        "source_fingerprint": payload.get("source_fingerprint"),
        "document_count": len(payload.get("documents", [])),
        "declaration_count": len(payload.get("headers", [])),
    }

    wanted_type = TYPE_ALIASES.get(args.type, args.type)
    documents = payload.get("documents", [])
    total_docs = max(1, len(documents))
    doc_freq: dict[str, int] = {}
    for doc in documents:
        for token in doc.get("keywords", []):
            doc_freq[token] = doc_freq.get(token, 0) + 1
    idf = {
        token: math.log(1 + total_docs / (1 + count))
        for token, count in doc_freq.items()
    }
    candidates = []
    for doc in payload.get("documents", []):
        if wanted_type and doc.get("okftype") != wanted_type:
            continue
        if getattr(args, "include_unlocated", False):
            if doc.get("archs"):
                continue
            if doc.get("status", "draft") != "draft":
                continue
        else:
            if args.status and doc.get("status", "draft") != args.status:
                continue
            if args.arch:
                doc_archs = doc.get("archs", [])
                if doc_archs and args.arch not in doc_archs:
                    continue
        score = score_document(doc, args.query, getattr(args, "match", "literal"), idf)
        if score > 0:
            score *= TRUST_WEIGHTS[trust_tier(doc)]
            candidates.append((score, doc))

    candidates.sort(key=lambda item: (-item[0], item[1].get("path", "")))
    hits = []
    for rank, (score, doc) in enumerate(candidates[: args.k], 1):
        hit = {
            "rank": rank,
            "score": score,
            "path": doc.get("path", ""),
            "local_path": str(ROOT / doc.get("path", "")) if doc.get("path") else "",
            "title": doc.get("title", ""),
            "description": doc.get("description", ""),
            "type": doc.get("okftype", ""),
            "status": doc.get("status", "draft"),
            "trust_tier": trust_tier(doc),
            "version": doc.get("version", ""),
            "archs": doc.get("archs", []),
            "apis": doc.get("apis", []),
            "card_sha256": doc.get("card_sha256", ""),
            "examples": [],
        }
        for override_id in doc.get("apis", []):
            hit["examples"].extend(payload.get("examples", {}).get(override_id, []))
        hits.append(hit)

    request = {
        "decision": getattr(args, "decision", None),
        "query": args.query,
        "match": getattr(args, "match", "literal"),
        "type": args.type,
        "arch": args.arch,
        "status": args.status,
        "k": args.k,
        "include_unlocated": bool(getattr(args, "include_unlocated", False)),
    }
    return {
        "count": len(hits),
        "query": args.query,
        "match": getattr(args, "match", "literal"),
        "hits": hits,
        "request": request,
        "index": index_meta,
    }


def canonical_json_sha256(value: Any) -> str:
    return hashlib.sha256(
        json.dumps(
            value, ensure_ascii=False, sort_keys=True, separators=(",", ":")
        ).encode("utf-8")
    ).hexdigest()


def atomic_create_json(path: Path, value: Any) -> None:
    """Write a JSON file only if the target does not exist; never replace."""
    if path.is_symlink() or path.exists():
        raise AnnotationError(f"refuse to overwrite existing path: {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    if temporary.exists():
        temporary.unlink()
    temporary.write_text(
        json.dumps(value, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    try:
        temporary.replace(path)
    except OSError:
        temporary.unlink(missing_ok=True)
        raise


def configured_arch() -> str | None:
    """Return the project default arch from the environment or .asc_harness/knowledge.env."""
    value = os.environ.get(ARCH_ENV_KEY)
    if value:
        return value.strip() or None
    if not ENV_PATH.is_file():
        return None
    for line in ENV_PATH.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, _, value = line.partition("=")
        if key.strip() == ARCH_ENV_KEY:
            value = value.strip()
            if len(value) >= 2 and value[0] == value[-1] and value[0] in {"'", '"'}:
                value = value[1:-1]
            return value or None
    return None


def apply_default_arch(args: argparse.Namespace) -> None:
    """Fill an omitted --arch from the project default so receipts stay faithful."""
    if args.command in {"search", "audit"} and not getattr(args, "arch", None):
        args.arch = configured_arch()


def search(
    args: argparse.Namespace, audit_log: list[dict[str, Any]] | None = None
) -> int:
    try:
        output = search_payload(args)
    except AnnotationError as exc:
        print(f"ERROR {exc}", file=sys.stderr)
        return 2
    hits = output["hits"]
    if audit_log is not None:
        audit_log.append(
            {
                "query": args.query,
                "match": getattr(args, "match", "literal"),
                "type": args.type,
                "arch": args.arch,
                "status": args.status,
                "k": args.k,
                "hits": [h["path"] for h in hits],
            }
        )
    receipt_path = getattr(args, "receipt", None)
    if receipt_path:
        try:
            request = output["request"]
            portable_hits = [
                {key: value for key, value in hit.items() if key != "local_path"}
                for hit in hits
            ]
            receipt = {
                "schema_version": "asccomm-retrieval-receipt.v1",
                "knowledge_root": str(ROOT),
                "request": request,
                "request_sha256": canonical_json_sha256(request),
                "index": output["index"],
                "result": {
                    "schema_version": "asccomm-knowledge-search.v2",
                    "request": request,
                    "request_sha256": canonical_json_sha256(request),
                    "index": output["index"],
                    "query": output["query"],
                    "match": output["match"],
                    "count": output["count"],
                    "results": portable_hits,
                    "hits": portable_hits,
                },
            }
            atomic_create_json(Path(receipt_path), receipt)
        except AnnotationError as exc:
            print(f"ERROR {exc}", file=sys.stderr)
            return 2
    if args.json:
        print(json.dumps(output, ensure_ascii=False, indent=2))
    else:
        if not hits:
            print("No knowledge candidates found.")
        for hit in hits:
            print(f"{hit['rank']}. {hit['title']}")
            print(
                f"   {hit['path']} | type={hit['type']} | archs={','.join(hit['archs']) or 'agnostic'}"
            )
            print(f"   {hit['description']}")
            if hit["apis"]:
                print(f"   APIs: {', '.join(hit['apis'])}")
            for example in hit["examples"]:
                print(
                    f"   Example: {example['path']}:{example['start_line']}-{example['end_line']}"
                )
    return 0 if hits else 3


def verify(level: str = "full") -> int:
    """Check the stored index; quick compares fingerprints, full rebuilds and diffs."""
    errors: list[str] = []
    if level == "quick":
        try:
            payload = load_index()
        except AnnotationError as exc:
            print(f"ERROR {exc}", file=sys.stderr)
            return 2
        print(
            f"knowledge index quick-verified: {len(payload.get('documents', []))} documents, "
            f"source_fingerprint {payload.get('source_fingerprint', '')[:16]}"
        )
        return 0
    documents, headers, examples = collect(errors)
    if errors:
        for error in errors:
            print(f"ERROR {error}", file=sys.stderr)
        return 2
    for doc in documents:
        body_text = doc.pop("body", "").lower()
        source_path = ROOT / doc["path"]
        doc["card_sha256"] = sha256_file(source_path) if source_path.is_file() else ""
        body_text = re.sub(
            r"## 产品支持情况.*?(?=\n## |\Z)",
            "",
            body_text,
            count=1,
            flags=re.S,
        )
        counts: dict[str, int] = {}
        for token in query_tokens(body_text):
            counts[token] = counts.get(token, 0) + 1
        doc["keywords"] = sorted(counts)
        doc["body_counts"] = counts
    expected = {
        "schema_version": SCHEMA_VERSION,
        "documents": documents,
        "headers": headers,
        "examples": examples,
        "source_fingerprint": source_fingerprint(),
    }
    try:
        actual = load_index()
    except AnnotationError as exc:
        print(f"ERROR {exc}", file=sys.stderr)
        return 2
    for field, value in expected.items():
        if actual.get(field) != value:
            errors.append(f"index field differs from sources: {field}")
    if errors:
        for error in errors:
            print(f"ERROR {error}", file=sys.stderr)
        print(f"knowledge index verify failed: {len(errors)} error(s)", file=sys.stderr)
        return 1
    print(
        f"knowledge index verified: {len(documents)} documents, {len(headers)} declarations, "
        f"{sum(len(v) for v in examples.values())} example markers"
    )
    return 0


def discover() -> int:
    """列出索引里真实存在的覆盖，区分“已登记”和“占位”。"""
    try:
        payload = load_index()
    except AnnotationError as exc:
        print(f"ERROR {exc}", file=sys.stderr)
        return 2
    documents = payload.get("documents", [])
    headers = payload.get("headers", [])
    examples = payload.get("examples", {})

    by_dir: dict[str, int] = {}
    types: dict[str, int] = {}
    archs: dict[str, int] = {}
    for doc in documents:
        directory = str(Path(doc["path"]).parent)
        by_dir[directory] = by_dir.get(directory, 0) + 1
        kind = doc.get("okftype", "")
        types[kind] = types.get(kind, 0) + 1
        for arch in doc.get("archs", []):
            archs[arch] = archs.get(arch, 0) + 1

    summary = {
        "index": rel(INDEX_PATH),
        "schema_version": payload.get("schema_version"),
        "built_at": payload.get("built_at"),
        "documents": len(documents),
        "declarations": len(headers),
        "example_markers": sum(len(v) for v in examples.values()),
        "by_directory": dict(sorted(by_dir.items())),
        "by_type": dict(sorted(types.items())),
        "by_arch": dict(sorted(archs.items())),
    }
    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0


def audit(args: argparse.Namespace) -> int:
    log: list[dict[str, Any]] = []
    if search(args, audit_log=log) == 2:
        return 2
    print(
        json.dumps(
            {"index": rel(INDEX_PATH), "queries": log}, ensure_ascii=False, indent=2
        )
    )
    return 0


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    subparsers.add_parser("lint", help="validate annotated resources")
    subparsers.add_parser("build", help="build the derived knowledge index")
    subparsers.add_parser("coverage", help="report annotation coverage by directory")
    subparsers.add_parser("discover", help="list what the index actually covers")
    verify_parser = subparsers.add_parser("verify", help="check the stored index")
    verify_parser.add_argument("--level", choices=("quick", "full"), default="full")
    query_parser = subparsers.add_parser(
        "audit", help="emit an audit trail for one query"
    )
    query_parser.add_argument("--query", required=True)
    query_parser.add_argument("-k", "--k", "--limit", dest="k", type=int, default=5)
    query_parser.add_argument("--type", choices=sorted(TYPE_ALIASES))
    query_parser.add_argument("--arch")
    query_parser.add_argument("--match", choices=("literal", "text"), default="literal")
    query_parser.add_argument("--status", choices=("stable", "draft"))
    query_parser.add_argument("--decision", help="bind this query to a decision id")
    query_parser.add_argument("--receipt", help="write a hash-bound audit receipt")
    query_parser.add_argument("--include-unlocated", action="store_true")
    query_parser.add_argument("--json", action="store_true")

    query_parser = subparsers.add_parser("search", help="search annotated knowledge")
    query_parser.add_argument("--query", required=True)
    query_parser.add_argument("--type", choices=sorted(TYPE_ALIASES))
    query_parser.add_argument("--arch")
    query_parser.add_argument("-k", "--k", "--limit", dest="k", type=int, default=10)
    query_parser.add_argument("--match", choices=("literal", "text"), default="literal")
    query_parser.add_argument("--status", choices=("stable", "draft"))
    query_parser.add_argument("--decision", help="bind this query to a decision id")
    query_parser.add_argument("--receipt", help="write a hash-bound audit receipt")
    query_parser.add_argument("--include-unlocated", action="store_true")
    query_parser.add_argument("--json", action="store_true")
    return parser


def main(argv: list[str] | None = None) -> int:
    args = make_parser().parse_args(argv)
    if getattr(args, "include_unlocated", False):
        if args.arch:
            print(
                "ERROR --include-unlocated cannot be combined with --arch",
                file=sys.stderr,
            )
            return 2
        if args.status not in {None, "draft"}:
            print(
                "ERROR --include-unlocated requires --status draft",
                file=sys.stderr,
            )
            return 2
    apply_default_arch(args)
    if args.command == "lint":
        return lint()
    if args.command == "coverage":
        return coverage()
    if args.command == "discover":
        return discover()
    if args.command == "verify":
        return verify(args.level)
    if args.command == "audit":
        return audit(args)
    if args.command == "build":
        return build()
    if args.command == "search":
        return search(args)
    raise AssertionError(f"unreachable command: {args.command}")


if __name__ == "__main__":
    raise SystemExit(main())
