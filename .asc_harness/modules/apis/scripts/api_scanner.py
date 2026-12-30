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
"""Read-only scanner for asc-comm Jetty / work-queue public API declarations.

Mirrors asc-devkit's simt_scanner.py: it scans `include/**` directly on every
call, so no SQLite index, no build step and no cached stale state. The Doxygen
comment attached to each public declaration is the single source of truth --
there is no separate table mapping parameters to semantics, which is what keeps
the tool from drifting when a signature changes.

Only declarations under `include/` are considered public. `private:` /
`protected:` members are skipped, so implementation helpers never surface.

    python3 api_scanner.py catalog [--model simd|simt] [--format text|json]
    python3 api_scanner.py search "ring doorbell" [--model simd] [--k 5]
    python3 api_scanner.py lookup wq.simd.write_nbi [--read]
    python3 api_scanner.py lookup Write [--read]
"""

from __future__ import annotations

import argparse
import fnmatch
import hashlib
import json
import math
import re
from dataclasses import dataclass, field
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


class ScanError(ValueError):
    pass


# ---------------------------------------------------------------------------
# Layout
# ---------------------------------------------------------------------------


@dataclass(frozen=True)
class Layout:
    name: str
    headers: tuple[str, ...]
    simd_ns: str
    simt_ns: str
    wq_class: str
    peer_class: str


LEGACY = Layout(
    name="legacy",
    headers=(
        "include/aicore/jetty/hcomm_jetty.h",
        "include/aicore/jetty/hcomm_jetty_simt.h",
    ),
    simd_ns="AscendC",
    simt_ns="AscendC::simt::jetty",
    wq_class="HcommJetty",
    peer_class="HcommPeer",
)

UPSTREAM = Layout(
    name="upstream",
    headers=(
        "include/aicore/asccomm_work_queue/asccomm_work_queue.h",
        "include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h",
    ),
    simd_ns="asc",
    simt_ns="asc::simt",
    wq_class="asccomm_work_queue",
    peer_class="asccomm_peer",
)


def detect_layout() -> Layout | None:
    if (ROOT / UPSTREAM.headers[0]).is_file():
        return UPSTREAM
    if (ROOT / LEGACY.headers[0]).is_file():
        return LEGACY
    return None


# ---------------------------------------------------------------------------
# C++ text helpers
# ---------------------------------------------------------------------------

QUALIFIERS = {
    "__aicore__",
    "__simt_callee__",
    "__forceinline__",
    "__vector__",
    "__global__",
    "inline",
    "__inline__",
    "constexpr",
    "static",
    "explicit",
    "extern",
    "virtual",
}
CLASS_RE = re.compile(
    r"\b(class|struct)\s+(?:alignas\([^)]*\)\s+)?([A-Za-z_][A-Za-z0-9_]*)[^{;]*\{"
)
DOXY_BLOCK_RE = re.compile(r"/\*!.*?\*/", re.DOTALL)


def norm(text: str) -> str:
    return re.sub(r"\s+", " ", text).strip()


def line_of(text: str, pos: int) -> int:
    return text.count("\n", 0, pos) + 1


def clean_comment(raw: str) -> str:
    """Normalize a Doxygen block, joining indented continuation lines."""
    lines: list[str] = []
    for line in raw.splitlines():
        indented = line.startswith((" ", "\t"))
        line = line.strip()
        line = re.sub(r"\*/\s*$", "", line)
        line = re.sub(r"^/\*+!?\s*", "", line)
        line = re.sub(r"^\*+/?\s*$", "", line)
        line = re.sub(r"^\*\s?", "", line)
        if not line:
            continue
        if lines and indented and not line.startswith("@"):
            lines[-1] = lines[-1].rstrip() + " " + line
        else:
            lines.append(line)
    return "\n".join(lines)


def strip_comments(text: str) -> str:
    """Drop comments while preserving newlines so line numbers stay correct."""
    out: list[str] = []
    i = 0
    n = len(text)
    while i < n:
        if text.startswith("/*", i):
            end = text.find("*/", i + 2)
            block_end = n if end < 0 else end + 2
            out.append(" " + "\n" * text.count("\n", i, block_end))
            i = block_end
            continue
        if text.startswith("//", i):
            end = text.find("\n", i)
            i = n if end < 0 else end
            continue
        ch = text[i]
        if ch in ("'", '"'):
            quote = ch
            start = i
            i += 1
            while i < n and text[i] != quote:
                i += 2 if text[i] == "\\" else 1
            i += 1
            out.append(text[start:i])
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def match_balanced(text: str, open_pos: int, open_ch: str, close_ch: str) -> int:
    depth = 0
    i = open_pos
    n = len(text)
    while i < n:
        ch = text[i]
        if ch in ("'", '"'):
            quote = ch
            i += 1
            while i < n and text[i] != quote:
                i += 2 if text[i] == "\\" else 1
            i += 1
            continue
        if ch == open_ch:
            depth += 1
        elif ch == close_ch:
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return -1


def find_stmt_end(body: str, start: int) -> int:
    depth = 0
    i = start
    n = len(body)
    body_start = -1
    while i < n:
        ch = body[i]
        if ch in "([{":
            depth += 1
            if ch == "{" and depth == 1:
                body_start = i
        elif ch in ")]}":
            if ch == "}" and depth == 1 and body_start >= 0:
                # 类内带函数体的声明没有尾随分号，右花括号就是声明结束；
                # 否则会一直吞到下一条声明的分号，把两条声明合并成一条无法解析的语句。
                tail = body[i + 1 :].lstrip()
                if not tail.startswith((",", ")", "]")):
                    return i + 1
            depth = max(0, depth - 1)
        elif ch == ";" and depth == 0:
            return i + 1
        i += 1
    return n


def comment_before(text: str, line_no: int) -> str:
    lines = text.splitlines(keepends=True)
    pos = sum(len(line) for line in lines[: max(0, line_no - 1)])
    window = text[max(0, pos - 6000) : pos]
    blocks = list(DOXY_BLOCK_RE.finditer(window))
    if not blocks:
        return ""
    last = blocks[-1]
    # Only attach when the block is immediately above (no other code between).
    tail = window[last.end() :].strip()
    return clean_comment(last.group(0)) if not tail else ""


def split_params(params_raw: str) -> list[str]:
    out: list[str] = []
    depth = 0
    cur: list[str] = []
    for ch in params_raw:
        if ch in "<([":
            depth += 1
        elif ch in ">)]":
            depth -= 1
        if ch == "," and depth == 0:
            out.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    tail = "".join(cur).strip()
    if tail:
        out.append(tail)
    return out


def parse_params(params_raw: str) -> tuple[list[str], list[str]]:
    types: list[str] = []
    names: list[str] = []
    for raw in split_params(params_raw):
        raw = norm(raw)
        if not raw or raw in ("void", "..."):
            continue
        m = re.match(r"^(.*?)([A-Za-z_][A-Za-z0-9_]*)\s*(?:=[^=]*)?$", raw)
        if m and m.group(1).strip():
            types.append(norm(m.group(1)))
            names.append(m.group(2))
        else:
            types.append(raw)
            names.append("")
    return types, names


# ---------------------------------------------------------------------------
# Annotation model
# ---------------------------------------------------------------------------

PARAM_RE = re.compile(
    r"@param\s+\[(?P<direction>[^\]]+)\]\s+(?P<name>[A-Za-z_][A-Za-z0-9_]*)(?::(?P<desc>.*))?"
)
TPARAM_RE = re.compile(
    r"@tparam\s+(?:\[\s*[^\]]+\]\s*)?(?P<name>[A-Za-z_][A-Za-z0-9_]*)(?::(?P<desc>.*))?"
)
SIMPLE_TAG_RE = re.compile(r"^@(?P<tag>[a-z_]+)\s+(?P<value>.*)$", re.MULTILINE)


@dataclass
class ApiDecl:
    override_id: str
    method: str
    model: str
    class_name: str
    kind: str
    signature: str
    template_params: str
    return_type: str
    brief: str
    notes: str
    params: list[dict[str, str]]
    tparams: list[dict[str, str]]
    archs: list[str]
    ingroup: str
    tags: dict[str, str]
    path: str
    start_line: int
    end_line: int
    annotated: bool = False
    warnings: list[str] = field(default_factory=list)


def parse_doxygen(comment: str) -> dict[str, Any]:
    """Extract structured tags plus free-text brief/note from a Doxygen block.

    Only tags declared in the schema are kept in `tags`; `brief`, `note`,
    `@param` and `@tparam` are handled separately because they carry prose.
    """
    out: dict[str, Any] = {
        "brief": "",
        "notes": [],
        "params": [],
        "tparams": [],
        "tags": {},
    }
    if not comment:
        return out
    brief = re.search(r"@brief\s+(.*)", comment)
    if brief:
        out["brief"] = norm(brief.group(1))
    out["notes"] = [norm(m.group(1)) for m in re.finditer(r"@note\s+(.*)", comment)]
    for m in PARAM_RE.finditer(comment):
        out["params"].append(
            {
                "name": m.group("name"),
                "direction": (m.group("direction") or "").strip(),
                "description": norm(m.group("desc") or ""),
            }
        )
    for m in TPARAM_RE.finditer(comment):
        out["tparams"].append(
            {
                "name": m.group("name"),
                "description": norm(m.group("desc") or ""),
            }
        )
    reserved = {"brief", "note", "param", "tparam", "return", "deprecated"}
    for m in SIMPLE_TAG_RE.finditer(comment):
        tag = m.group("tag")
        if tag in reserved:
            continue
        out["tags"][tag] = norm(m.group("value"))
    return out


def auto_id(
    layout: Layout, model: str, class_name: str, method: str, types: list[str]
) -> str:
    """Fallback ID for unannotated declarations.

    Annotated declarations always use their explicit @override_id; this only
    keeps unannotated ones addressable so they can be found and then annotated.
    """
    cls = (
        "wq"
        if class_name == layout.wq_class
        else ("peer" if class_name == layout.peer_class else "other")
    )
    shape = "_".join(re.sub(r"[^a-z0-9]+", "_", t.lower()).strip("_") for t in types)
    shape = re.sub(r"_+", "_", shape).strip("_")
    return f"auto.{layout.name}.{model}.{cls}.{method.lower()}.{shape}"


def find_template_close(text: str, open_pos: int) -> int:
    """Find the '>' closing a template parameter list, ignoring operator '<' and '>'.

    Inside template arguments `<=`, `>=`, `<<` and `>>` are operators, not
    brackets. Only a '<' that is not followed by '=' and not part of '<<' opens
    a nested level; likewise for '>'.
    """
    depth = 0
    i = open_pos
    n = len(text)
    while i < n:
        ch = text[i]
        if ch in ("'", '"'):
            quote = ch
            i += 1
            while i < n and text[i] != quote:
                i += 2 if text[i] == "\\" else 1
            i += 1
            continue
        if ch == "<":
            if text.startswith("<<", i):
                i += 2
                continue
            if text.startswith("<=", i):
                i += 2
                continue
            depth += 1
        elif ch == ">":
            if text.startswith(">>", i):
                i += 2
                continue
            if text.startswith(">=", i):
                i += 2
                continue
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return -1


def parse_tparams(raw: str) -> list[str]:
    """Extract template parameter names from a template parameter list.

    Splits on top-level commas (ignoring operator '<' and '>'), drops everything
    from '=' onward in each part, and takes the last identifier. This keeps
    `typename coop_group` -> coop_group, `auto const& config` -> config and
    `std::enable_if_t<...>, int = 0` -> nothing (the unnamed parameter is skipped).
    """
    parts: list[str] = []
    depth = 0
    cur: list[str] = []
    i = 0
    n = len(raw)
    while i < n:
        ch = raw[i]
        if ch == "<":
            if raw.startswith("<<", i) or raw.startswith("<=", i):
                cur.append(raw[i : i + 2])
                i += 2
                continue
            depth += 1
        elif ch == ">":
            if raw.startswith(">>", i) or raw.startswith(">=", i):
                cur.append(raw[i : i + 2])
                i += 2
                continue
            depth -= 1
        if ch == "," and depth == 0:
            parts.append("".join(cur))
            cur = []
        else:
            cur.append(ch)
        i += 1
    if cur:
        parts.append("".join(cur))

    names = []
    for part in parts:
        part = part.split("=", 1)[0].strip()
        # std::enable_if_t<...> 是无名参数，它在尖括号里引用的名字不是模板形参。
        if part.startswith(
            ("std::enable_if_t", "std::enable_if", "enable_if_t", "enable_if")
        ):
            continue
        m = re.search(r"([A-Za-z_][A-Za-z0-9_]*)\s*$", part)
        if m:
            names.append(m.group(1))
    # Skip bare type keywords left by unnamed parameters such as enable_if_t<...>, int.
    return [
        n for n in names if n not in ("int", "long", "bool", "void", "auto", "size_t")
    ]


def parse_decl(
    raw: str,
    comment: str,
    layout: Layout,
    model: str,
    class_name: str,
    path: str,
    line: int,
) -> ApiDecl | None:
    header = norm(raw)
    template_params = ""
    if header.startswith("template"):
        # 用括号配对找 template <> 的闭合位置，支持任意嵌套深度；
        # 正则会在 ::template num_slots<op, T>() 这类返回语句上误判。
        open_pos = header.find("<")
        close_pos = find_template_close(header, open_pos) if open_pos >= 0 else -1
        if close_pos < 0:
            return None
        template_params = header[open_pos + 1 : close_pos - 1].strip()
        header = header[close_pos:].strip()
    if not header or header.startswith(
        ("struct ", "class ", "using ", "typedef ", "static_assert")
    ):
        return None
    paren = header.find("(")
    if paren < 0:
        return None
    close = match_balanced(header, paren, "(", ")")
    if close < 0:
        return None
    params_raw = header[paren + 1 : close - 1]
    head = header[:paren].strip()
    hm = re.match(r"^(.*?)([A-Za-z_][A-Za-z0-9_]*)$", head)
    if not hm:
        return None
    method = hm.group(2)
    is_ctor = method == class_name
    ret_tokens = [
        t
        for t in re.findall(r"[A-Za-z_][A-Za-z0-9_]*|::|\*|\&", hm.group(1))
        if t not in QUALIFIERS
    ]
    return_type = norm(" ".join(ret_tokens))
    types, names = parse_params(params_raw)
    kind = "ctor" if is_ctor else "function"

    doc = parse_doxygen(comment)
    tags = doc["tags"]
    override_id = tags.get("override_id") or auto_id(
        layout, model, class_name, method, types
    )
    archs_raw = tags.get("archs", "")
    archs = (
        []
        if not archs_raw
        else (["all"] if archs_raw.lower() == "all" else archs_raw.split())
    )

    param_by_name = {p["name"]: p for p in doc["params"]}
    tparam_by_name = {p["name"]: p for p in doc["tparams"]}
    params = [
        {
            "name": n,
            "direction": param_by_name.get(n, {}).get("direction", ""),
            "description": param_by_name.get(n, {}).get("description", ""),
        }
        for t, n in zip(types, names)
        if param_by_name.get(n, {}).get("description")
    ]
    tparams = [
        {"name": n, "description": tparam_by_name.get(n, {}).get("description", "")}
        for n in parse_tparams(template_params)
    ]

    return ApiDecl(
        override_id=override_id,
        method=method,
        model=model,
        class_name=class_name,
        kind=kind,
        signature=header,
        template_params=template_params,
        return_type=return_type,
        brief=doc["brief"],
        notes="\n".join(doc["notes"]),
        params=params,
        tparams=tparams,
        archs=archs,
        ingroup=tags.get("ingroup", ""),
        tags=tags,
        path=path,
        start_line=line,
        end_line=line,
        annotated=bool(tags.get("override_id")),
    )


def parse_header(path: Path, layout: Layout) -> list[ApiDecl]:
    text = path.read_text(encoding="utf-8", errors="replace")
    code = strip_comments(text)
    rel = path.relative_to(ROOT).as_posix()
    model = "simt" if path.name.endswith("_simt.h") else "simd"
    out: list[ApiDecl] = []

    for class_m in CLASS_RE.finditer(code):
        cname = class_m.group(2)
        if cname not in (layout.wq_class, layout.peer_class):
            continue
        body_open = class_m.end() - 1
        body_close = match_balanced(code, body_open, "{", "}")
        if body_close < 0:
            continue
        body = code[body_open + 1 : body_close - 1]
        base = body_open + 1
        is_public = class_m.group(1) == "struct"
        idx = 0
        n = len(body)
        while idx < n:
            if body[idx].isspace():
                idx += 1
                continue
            access = re.match(r"(public|private|protected)\s*:", body[idx : idx + 12])
            if access:
                is_public = access.group(1) == "public"
                idx += access.end()
                continue
            stmt_end = find_stmt_end(body, idx)
            if stmt_end <= idx:
                idx += 1
                continue
            raw = body[idx:stmt_end].strip()
            start_line = line_of(code, base + idx)
            if is_public and (raw.startswith("template") or "(" in raw):
                comment = comment_before(text, start_line)
                decl = parse_decl(raw, comment, layout, model, cname, rel, start_line)
                if decl:
                    # end_line covers the whole declaration, matching asc's
                    # "path:start-end" location format.
                    decl.end_line = line_of(code, base + stmt_end - 1)
                    # start_line should point at the attached Doxygen block,
                    # which begins earlier than the declaration itself.
                    if comment:
                        head = "".join(text.splitlines(keepends=True)[: start_line - 1])
                        blocks = list(DOXY_BLOCK_RE.finditer(head))
                        if blocks:
                            tail = head[blocks[-1].end() :].strip()
                            if not tail:  # block is immediately above the declaration
                                decl.start_line = line_of(text, blocks[-1].start())
                    out.append(decl)
            idx = stmt_end
    return out


def raw_override_ids() -> set[str]:
    """Collect every @override_id written under include/, without parsing declarations.

    This is the cross-check baseline for api_lint: a declaration the parser
    drops is still visible here, so coverage cannot silently become 100%.
    """
    ids: set[str] = set()
    for path in sorted((ROOT / "include").rglob("*.h")):
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        ids.update(
            m.group(1) for m in re.finditer(r"@override_id\s+([A-Za-z0-9_.]+)", text)
        )
    return ids


def declared_type_headers() -> dict[str, set[str]]:
    """Map every declared struct/class/using name to its public header paths.

    The declaration parser only keeps functions and constructors, so callers
    that need to recognise a data-structure page (which has no override_id)
    read the type names from the headers instead of keeping a page list. Type
    aliases such as ``using urma_jetty = ...`` are included because they are
    public entry points even though they are not class declarations.
    """
    names: dict[str, set[str]] = {}
    layout = detect_layout()
    if layout is None:
        return names
    pattern = re.compile(
        r"\b(?:struct|class)\s+([A-Za-z_][A-Za-z0-9_]*)"
        r"|\busing\s+([A-Za-z_][A-Za-z0-9_]*)\s*="
    )
    for rel in layout.headers:
        path = ROOT / rel
        if not path.is_file():
            continue
        try:
            for match in pattern.finditer(
                path.read_text(encoding="utf-8", errors="replace")
            ):
                name = match.group(1) or match.group(2)
                if name:
                    names.setdefault(name, set()).add(rel)
        except OSError:
            continue
    return names


def declared_types() -> set[str]:
    """Collect every public type and alias declared in the in-scope headers."""
    return set(declared_type_headers())


def scan() -> list[ApiDecl]:
    layout = detect_layout()
    if layout is None:
        raise ScanError("cannot locate Jetty/work-queue headers under include/")
    decls: list[ApiDecl] = []
    for rel in layout.headers:
        p = ROOT / rel
        if p.is_file():
            decls.extend(parse_header(p, layout))
    return decls


# ---------------------------------------------------------------------------
# Query
# ---------------------------------------------------------------------------

_SCHEMA_CACHE: dict[str, Any] | None = None


def _schema() -> dict[str, Any]:
    """Load schema/jetty-api-schema.json once."""
    global _SCHEMA_CACHE
    if _SCHEMA_CACHE is None:
        path = HERE.parent / "schema" / "jetty-api-schema.json"
        _SCHEMA_CACHE = json.loads(path.read_text(encoding="utf-8"))
    return _SCHEMA_CACHE


def arch_aliases() -> dict[str, str]:
    """Arch name aliases, read from the schema so new products need no code."""
    return dict(_schema().get("arch_aliases", {}))


def doc_arch_aliases() -> dict[str, str]:
    """Product number -> arch, read from the schema so new products need no code."""
    mapping = arch_aliases()
    mapping.update(_schema().get("doc_arch_aliases", {}))
    return mapping


def _rule_ref(profile: str) -> str | None:
    """Resolve a profile to a real file and line in the rule document.

    The rule document is a table, so the anchor points at the row for that
    profile rather than at a Markdown heading anchor.
    """
    if not profile:
        return None
    schema = _schema()
    rel = schema.get("rule_doc", "")
    if not rel:
        return None
    path = HERE.parent / rel
    try:
        prefix = path.relative_to(ROOT).as_posix()
    except ValueError:
        prefix = rel
    try:
        lines = path.read_text(encoding="utf-8").splitlines()
    except OSError:
        return prefix
    for number, line in enumerate(lines, start=1):
        if f"`{profile}`" in line:
            return f"{prefix}#L{number}"
    return prefix


_DOC_INDEX: dict[str, list[str]] | None = None


def _doc_index() -> dict[str, list[str]]:
    """Map override_id -> doc pages, read from each page's OKF dependencies."""
    global _DOC_INDEX
    if _DOC_INDEX is not None:
        return _DOC_INDEX
    index: dict[str, list[str]] = {}
    docs_root = ROOT / "docs"
    if not docs_root.is_dir():
        _DOC_INDEX = index
        return index
    for path in sorted(docs_root.rglob("*.md")):
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError:
            continue
        if not text.startswith("---"):
            continue
        end = text.find("\n---", 3)
        if end < 0:
            continue
        # Only the dependency block matters here; a light scan avoids coupling
        # the live header scanner to the derived knowledge index.
        for match in re.finditer(r"override_id:\s*(\S+)", text[:end]):
            index.setdefault(match.group(1), []).append(
                path.relative_to(ROOT).as_posix()
            )
    _DOC_INDEX = index
    return index


def to_dict(d: ApiDecl) -> dict[str, Any]:
    payload = {
        "override_id": d.override_id,
        "method": d.method,
        "model": d.model,
        "class_name": d.class_name,
        "kind": d.kind,
        "signature": d.signature,
        "template_params": d.template_params,
        "return_type": d.return_type,
        "brief": d.brief,
        "notes": d.notes,
        "params": d.params,
        "tparams": d.tparams,
        "archs": d.archs,
        "ingroup": d.ingroup,
        "tags": d.tags,
        "path": d.path,
        "line": d.start_line,
        "location": f"{d.path}:{d.start_line}-{d.end_line}",
        "start_line": d.start_line,
        "end_line": d.end_line,
        "rule_ref": _rule_ref(d.ingroup),
        "annotated": d.annotated,
        "docs": _doc_index().get(d.override_id, []),
    }
    # Match asc-devkit: omit empty prose instead of emitting placeholder rows.
    if not payload["params"]:
        payload.pop("params")
    if not payload["tparams"]:
        payload.pop("tparams")
    return payload


def _search_blob(d: ApiDecl) -> str:
    parts = [
        d.method,
        d.override_id,
        d.brief,
        d.notes,
        d.signature,
        d.ingroup,
        " ".join(d.tags.values()),
    ]
    parts += [t["description"] for t in d.tparams]
    parts += [p["description"] for p in d.params]
    return " ".join(parts).lower()


def _strip_prefix(text: str, prefix: str) -> str:
    """str.removeprefix 的 Python 3.7 兼容实现。"""
    return text[len(prefix) :] if text.startswith(prefix) else text


def _name_key(value: str) -> str:
    """Normalize API names so snake_case and CamelCase queries match."""
    return re.sub(r"[^a-z0-9]", "", value.lower())


def search(
    query: str,
    model: str | None = None,
    arch: str | None = None,
    k: int = 10,
    api: str | None = None,
    profile: str | None = None,
    header: str | None = None,
) -> dict[str, Any]:
    decls = scan()
    if model:
        decls = [d for d in decls if d.model == model]
    if arch:
        want = arch_aliases().get(arch.lower(), arch)
        decls = [d for d in decls if not d.archs or "all" in d.archs or want in d.archs]
    if profile:
        decls = [d for d in decls if d.ingroup == profile]
    if header:
        decls = [d for d in decls if header.lower() in d.path.lower()]
    if api:
        pattern = re.compile(fnmatch.translate(api.lower()))
        # Match the method name, the full override_id, or the override_id's last
        # segment: `peer_*` should find wq.simd.peer_init just like `wq.*peer*` does.
        decls = [
            d
            for d in decls
            if pattern.match(d.method.lower())
            or pattern.match(d.override_id.lower())
            or pattern.match(d.override_id.rsplit(".", 1)[-1].lower())
        ]

    q = query.strip().lower()
    tokens = [t for t in re.split(r"[^a-z0-9_.]+", q) if t]
    q_key = _name_key(q)
    # A query made only of structured filters still has to return its matches.
    # Without this, --profile / --header / --model alone score every declaration
    # at 0 and the result is empty even though the filter matched.
    filter_only = not q and bool(api or profile or header or model or arch)
    scored: list[tuple[float, ApiDecl]] = []
    for d in decls:
        if filter_only:
            scored.append((1.0 if d.annotated else 0.0, d))
            continue
        name_blob = f"{d.method} {d.override_id}".lower()
        blob = _search_blob(d)
        score = 0.0
        if q == d.method.lower() or q == d.override_id.lower():
            score += 100.0
        elif q_key and q_key == _name_key(d.method):
            score += 90.0
        elif q and (q in name_blob):
            score += 50.0
        for t in tokens:
            t_key = _name_key(t)
            if t in name_blob or (t_key and t_key in _name_key(name_blob)):
                score += 10.0
            elif t in blob:
                score += 1.0
        # Exact method name beats prefix variants (Write vs WriteValue).
        if (
            score
            and _name_key(d.method) != q_key
            and q_key
            and _name_key(d.method).startswith(q_key)
        ):
            score -= 5.0
        if score:
            score += 2.0 if d.annotated else 0.0
            scored.append((score, d))
    scored.sort(key=lambda x: (-x[0], x[1].override_id))

    # CJK queries cannot match English API comments. Report doc hits alongside
    # instead of maintaining a hand-written term map that drifts.
    doc_hits: list[dict[str, Any]] = []
    if any("\u4e00" <= ch <= "\u9fff" for ch in q):
        doc_hits = search_docs(query, k * 2)["data"]["hits"]

    return {
        "ok": True,
        "data": {
            "count": len(scored[:k]),
            "hits": [
                {**to_dict(d), "rank": i + 1, "score": round(s, 2)}
                for i, (s, d) in enumerate(scored[:k])
            ],
            "doc_hits": doc_hits,
            "total_declarations": len(decls),
            "annotated": sum(1 for d in decls if d.annotated),
        },
    }


def lookup(key: str, read: bool) -> dict[str, Any]:
    decls = scan()
    key_norm = key.lower()
    matches = [d for d in decls if d.override_id.lower() == key_norm]
    if not matches:
        matches = [d for d in decls if d.method.lower() == key_norm]
    if not matches:
        matches = [d for d in decls if key_norm in d.method.lower()]
    if not matches:
        raise ScanError(f"not found: {key}")

    out = [to_dict(d) for d in matches]
    if read and len(out) == 1:
        d = matches[0]
        lines = (
            (ROOT / d.path).read_text(encoding="utf-8", errors="replace").splitlines()
        )
        lo, hi = d.start_line, d.end_line
        out[0]["read_offset"] = lo - 1
        out[0]["read_limit"] = hi - lo + 1
        out[0]["read"] = "\n".join(
            f"{i:>5} | {lines[i - 1]}" for i in range(lo, hi + 1)
        )
    return {"ok": True, "data": out[0] if len(out) == 1 else out, "count": len(out)}


def catalog(model: str | None, profile: str | None = None) -> dict[str, Any]:
    decls = scan()
    if model:
        decls = [d for d in decls if d.model == model]
    if profile:
        decls = [d for d in decls if d.ingroup == profile]
    grouped: dict[str, dict[str, list[dict[str, Any]]]] = {}
    for d in sorted(decls, key=lambda x: (x.model, x.class_name, x.method)):
        cls = d.class_name or "(global)"
        grouped.setdefault(d.model, {}).setdefault(cls, []).append(
            {
                "override_id": d.override_id,
                "method": d.method,
                "kind": d.kind,
                "ingroup": d.ingroup,
                "archs": d.archs,
                "brief": d.brief[:120],
                "annotated": d.annotated,
            }
        )
    return {
        "ok": True,
        "data": {
            "layout": detect_layout().name if detect_layout() else None,
            "total": len(decls),
            "annotated": sum(1 for d in decls if d.annotated),
            "catalog": grouped,
        },
    }


def _doc_files(layout: Layout) -> list[Path]:
    """Documentation roots that may carry prose about this module.

    Chinese queries belong here: the API comments are English, so a CJK term
    should search the docs rather than be force-mapped onto English API names.

    Only the asccomm_work_queue pages are in scope. The sibling asccomm, ain and
    CCU trees describe other layers: none of their pages mention Jetty, so
    including them only produced hits that looked relevant but belonged to a
    different API family.
    """
    roots = {
        "legacy": ("docs/zh/guide/jetty_interface_review.md",),
        # Guides carry the cross-cutting knowledge (comm/compute overlap,
        # programming model, pattern selection) that per-API pages cannot.
        "upstream": ("docs/zh/api/aicore/asccomm_work_queue",),
    }[layout.name]
    files: list[Path] = []
    for rel in roots:
        p = ROOT / rel
        if p.is_file():
            files.append(p)
        elif p.is_dir():
            files.extend(sorted(x for x in p.rglob("*.md") if x.is_file()))
    return files


def _page_aliases(text: str) -> list[str]:
    """Read the aliases list from a page's OKF frontmatter."""
    if not text.startswith("---\n"):
        return []
    end = text.find("\n---", 4)
    if end < 0:
        return []
    head = text[4:end]
    match = re.search(r"(?m)^aliases:[ \t]*(.*)$", head)
    if not match:
        return []
    inline = match.group(1).strip()
    if inline.startswith("[") and inline.endswith("]"):
        return [
            item.strip().strip(chr(39))
            for item in inline[1:-1].split(",")
            if item.strip()
        ]
    aliases = []
    if inline:
        aliases.append(inline)
    tail = head[match.end() :].lstrip("\n")
    for line in tail.splitlines():
        stripped = line.strip()
        if not stripped.startswith("-"):
            break
        value = stripped[1:].strip()
        if value:
            aliases.append(value)
    return aliases


def _doc_tokens(text: str) -> list[str]:
    """ASCII 词整词切分；CJK 用二元组，与 knowledge.py 保持一致。"""
    tokens: list[str] = []
    for word in re.findall(r"[A-Za-z0-9_]+|[\u4e00-\u9fff]+", text.lower()):
        if re.fullmatch(r"[\u4e00-\u9fff]+", word):
            if len(word) == 1:
                tokens.append(word)
            else:
                tokens.extend(word[i : i + 2] for i in range(len(word) - 1))
        else:
            tokens.append(word)
    return tokens


def search_docs(query: str, k: int) -> dict[str, Any]:
    """按标题/正文加权检索文档小节；CJK 二元组召回，IDF 抑制通用词。"""
    layout = detect_layout()
    if layout is None:
        raise ScanError("cannot locate Jetty/work-queue headers under include/")
    q = query.strip().lower()
    if not q:
        raise ScanError("empty query")
    sections: list[dict[str, Any]] = []
    for path in _doc_files(layout):
        text = path.read_text(encoding="utf-8", errors="replace")
        rel = path.relative_to(ROOT).as_posix()
        page_aliases = _page_aliases(text)
        heads = list(re.finditer(r"^(#{2,3})\s+(.*)$", text, re.MULTILINE))
        if not heads:
            # Flat README (sample docs): match the whole file as one section.
            sections.append(
                {
                    "path": rel,
                    "anchor": "overview",
                    "title": "概述",
                    "line": 1,
                    "body": text,
                    "aliases": page_aliases,
                }
            )
            continue
        for i, m in enumerate(heads):
            start = m.start()
            end = heads[i + 1].start() if i + 1 < len(heads) else len(text)
            body = text[start:end]
            # 产品支持情况是每页都有的模板段，不参与相关性计算。
            if m.group(2).strip() == "产品支持情况":
                continue
            sections.append(
                {
                    "path": rel,
                    # A GitHub-style slug is empty for CJK headings, so the
                    # anchor is the line number: it resolves for every heading
                    # and matches the `path:start-end` location format.
                    "anchor": f"L{line_of(text, start)}",
                    "title": m.group(2).strip(),
                    "line": line_of(text, start),
                    "body": body,
                    "aliases": page_aliases,
                }
            )
    if not sections:
        return {"ok": True, "data": {"count": 0, "hits": [], "query": query}}

    doc_freq: dict[str, int] = {}
    for section in sections:
        for token in set(_doc_tokens(section["title"] + "\n" + section["body"])):
            doc_freq[token] = doc_freq.get(token, 0) + 1
    idf = {
        token: math.log(1 + len(sections) / (1 + count))
        for token, count in doc_freq.items()
    }
    query_terms = _doc_tokens(query)
    if not query_terms:
        return {"ok": True, "data": {"count": 0, "hits": [], "query": query}}
    # 要求查询词有足够覆盖度，挡掉只碰到一个通用词的噪声结果。
    min_coverage = 1.0 if len(query_terms) <= 2 else 0.6
    required_terms = max(1, math.ceil(len(query_terms) * min_coverage))

    hits: list[dict[str, Any]] = []
    for section in sections:
        title_tokens = set(_doc_tokens(section["title"]))
        body_counts: dict[str, int] = {}
        for token in _doc_tokens(section["body"]):
            body_counts[token] = body_counts.get(token, 0) + 1
        score = 0.0
        matched_terms = 0
        for token in query_terms:
            weight = idf.get(token, 1.0)
            matched = False
            if token in title_tokens:
                score += 8 * weight
                matched = True
            if token in body_counts:
                score += 2 * weight * min(3, body_counts[token])
                matched = True
            if matched:
                matched_terms += 1
        # A page whose file name equals the query is the page the caller means.
        # Body term frequency alone loses this to a page that merely mentions
        # the term more often, which is the wrong answer for an API-name query.
        page_stem = Path(section["path"]).stem
        if query.strip().lower() in (
            page_stem.lower(),
            _strip_prefix(page_stem, "simt_").lower(),
        ):
            score += 20.0
            matched_terms = required_terms
        # An alias belongs to the whole page. When the query names an alias,
        # surface the page's 功能说明 section so the caller lands on the part
        # that explains the concept, even if the wording differs.
        alias_hit = any(
            alias and alias in query for alias in section.get("aliases", [])
        )
        if alias_hit and section["title"] == "功能说明":
            score += 30.0
            matched_terms = required_terms
        if matched_terms < required_terms:
            continue
        # 章节类型加权：功能/约束说明承载独立技术语义，参数表和返回值表次之。
        section_title = section["title"]
        if section_title in ("功能说明", "约束说明"):
            score *= 2.0
        elif section_title in ("参数说明", "返回值说明"):
            score *= 0.5
        elif section_title == "调用示例":
            score *= 0.75
        if score > 0:
            hit = {key: value for key, value in section.items() if key != "body"}
            hit["score"] = round(score, 4)
            hit["excerpt"] = norm(section["body"])[:240]
            hits.append(hit)
    hits.sort(key=lambda item: (-item["score"], item["path"], item["line"]))
    return {"ok": True, "data": {"count": len(hits), "hits": hits[:k], "query": query}}


PAGE_CHAR_BUDGET = 10000
HEADING_RE = re.compile(r"^(#{1,6})[ \t]+(.*?)[ \t]*$")


def document_outline(path: str) -> dict[str, Any]:
    """Emit a document's heading skeleton for triage, not adoption."""
    if Path(path).name in ("README.md", "index.md"):
        raise ScanError(
            f"{Path(path).name} is navigation; select a knowledge page before using outline"
        )
    layout = detect_layout()
    if layout is None:
        raise ScanError("cannot locate Jetty/work-queue headers under include/")
    target = (ROOT / path).resolve(strict=True)
    if target not in {p.resolve() for p in _doc_files(layout)}:
        raise ScanError("document is outside the Jetty knowledge scope")
    raw = target.read_bytes()
    lines = raw.decode("utf-8").splitlines()
    body_start = 1
    if lines and lines[0].strip() == "---":
        for index in range(1, len(lines)):
            if lines[index].strip() == "---":
                body_start = index + 2
                break
    headings: list[dict[str, Any]] = []
    fenced = False
    for number in range(body_start, len(lines) + 1):
        line = lines[number - 1]
        if line.lstrip().startswith("```"):
            fenced = not fenced
            continue
        if fenced:
            continue
        match = HEADING_RE.match(line)
        if match:
            headings.append(
                {"line": number, "level": len(match.group(1)), "title": match.group(2)}
            )
    return {
        "ok": True,
        "data": {
            "path": target.relative_to(ROOT).as_posix(),
            "file_sha256": hashlib.sha256(raw).hexdigest(),
            "card_lines": len(lines),
            "body_start_line": body_start,
            "headings": headings,
        },
    }


def read_document_page(
    path: str, start_line: int = 1, expected_sha256: str | None = None
) -> dict[str, Any]:
    """Read a selected Jetty document in consecutive pages with fingerprint continuity."""
    if Path(path).name in ("README.md", "index.md"):
        raise ScanError(
            f"{Path(path).name} is navigation; select a knowledge page before using read"
        )
    layout = detect_layout()
    if layout is None:
        raise ScanError("cannot locate Jetty/work-queue headers under include/")
    target = (ROOT / path).resolve(strict=True)
    in_scope = {p.resolve() for p in _doc_files(layout)}
    if target not in in_scope:
        raise ScanError("document is outside the Jetty knowledge scope")
    raw = target.read_bytes()
    digest = hashlib.sha256(raw).hexdigest()
    lines = raw.decode("utf-8").splitlines()
    if not 1 <= start_line <= len(lines):
        raise ScanError("start line must be within the selected document")
    if expected_sha256 is not None and expected_sha256 != digest:
        raise ScanError(
            "document changed since the preceding page; restart reading from line 1"
        )
    if start_line != 1 and expected_sha256 is None:
        raise ScanError(
            "continuation requires the file_sha256 returned by the first page"
        )

    selected: list[str] = []
    size = 0
    for number in range(start_line, len(lines) + 1):
        line = f"{number}\t{lines[number - 1]}"
        if selected and size + len(line) + 1 > PAGE_CHAR_BUDGET:
            break
        selected.append(line)
        size += len(line) + 1
    end_line = start_line + len(selected) - 1
    next_start_line = end_line + 1 if end_line < len(lines) else None
    return {
        "ok": True,
        "data": {
            "path": target.relative_to(ROOT).as_posix(),
            "file_sha256": digest,
            "card_lines": len(lines),
            "start_line": start_line,
            "end_line": end_line,
            "end_of_file": next_start_line is None,
            "next_start_line": next_start_line,
            "read": "\n".join(selected),
        },
    }


def print_catalog(payload: dict[str, Any]) -> None:
    data = payload["data"]
    print(
        f"layout={data['layout']}  declarations={data['total']}  annotated={data['annotated']}"
    )
    for model, classes in data["catalog"].items():
        print(f"== {model} ==")
        for cls, items in classes.items():
            print(f"  [{cls}]")
            for it in items:
                flag = " " if it["annotated"] else "~"
                print(
                    f"   {flag} {it['method']:<28} {it['kind']:<9} {it['ingroup']:<18} {it['brief'][:60]}"
                )


def print_search(payload: dict[str, Any]) -> None:
    data = payload["data"]
    if not data["count"] and not data.get("doc_hits"):
        print("No matching declarations.")
        return
    for hit in data["hits"]:
        flag = " " if hit["annotated"] else "~"
        print(
            f"{hit['rank']}. {flag} [{hit['model']}] {hit['method']}  ({hit['override_id']})"
        )
        print(f"   {hit['path']}:{hit['line']} | {hit['brief'][:90]}")
    for doc in data.get("doc_hits", []):
        print(f"   doc: {doc['path']}:{doc['line']} | {doc['title']}")
        print(f"        {doc['excerpt'][:120]}")


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    sub = parser.add_subparsers(dest="command", required=True)
    c = sub.add_parser("catalog", help="list public declarations")
    c.add_argument("--model", choices=("simd", "simt"))
    c.add_argument("--format", choices=("text", "json"), default="json")
    s = sub.add_parser("search", help="search declarations by name or semantics")
    s.add_argument("query", nargs="?", default="")
    s.add_argument("--model", choices=("simd", "simt"))
    s.add_argument("--arch")
    s.add_argument("--api", help="exact api_name or wildcard, e.g. 'write_*'")
    s.add_argument("--profile", help="filter by profile id, e.g. jetty_write")
    s.add_argument("--header", help="filter by header path substring")
    s.add_argument("--k", type=int, default=10)
    s.add_argument("--format", choices=("text", "json"), default="json")
    lp = sub.add_parser("lookup", help="look up an override_id or method")
    lp.add_argument("key")
    lp.add_argument("--read", action="store_true")
    d = sub.add_parser("docs", help="search module documentation by section")
    d.add_argument("query")
    d.add_argument("--k", type=int, default=10)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = make_parser().parse_args(argv)
    try:
        if args.command == "catalog":
            payload = catalog(args.model)
            if args.format == "text":
                print_catalog(payload)
            else:
                print(json.dumps(payload, ensure_ascii=False, indent=2))
            return 0
        if args.command == "search":
            payload = search(
                args.query,
                args.model,
                args.arch,
                args.k,
                args.api,
                args.profile,
                args.header,
            )
            if args.format == "text":
                print_search(payload)
            else:
                print(json.dumps(payload, ensure_ascii=False, indent=2))
            return 0 if payload["data"]["count"] else 3
        if args.command == "lookup":
            key_norm = args.key.lower()
            if not any(
                key_norm == d.override_id.lower()
                or key_norm == d.method.lower()
                or key_norm in d.method.lower()
                for d in scan()
            ):
                print(
                    json.dumps(
                        {
                            "mode": "not_found",
                            "target": args.key,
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
            print(json.dumps(lookup(args.key, args.read), ensure_ascii=False, indent=2))
            return 0
        if args.command == "docs":
            payload = search_docs(args.query, args.k)
            if not payload["data"]["count"]:
                print("No matching documentation sections.")
                return 3
            for hit in payload["data"]["hits"]:
                print(f"{hit['path']}:{hit['line']} | {hit['title']}")
            return 0
    except ScanError as exc:
        print(
            json.dumps({"ok": False, "error": str(exc)}, ensure_ascii=False, indent=2)
        )
        return 4
    return 4


if __name__ == "__main__":
    raise SystemExit(main())
