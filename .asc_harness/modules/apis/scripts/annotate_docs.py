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
"""为 docs/ 下的 API 页面自动补 OKF slim 头。

标注来源有两处，都是仓内已有的机器可读真源：
  1. include/ 下头文件的 Doxygen 标注（@override_id / @archs / @brief）
  2. 文档自身的结构（一级标题 = 方法名，产品支持段 = 平台范围）

生成的头部只描述“这一页是什么、关联哪些接口、适用哪些架构”，
不复制正文，也不引入人工映射表。已带 OKF 头的页面跳过，避免覆盖人工修订。

    python3 annotate_docs.py [--write] [--verbose]

退出码：0 成功，1 有页面无法标注。
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import api_scanner  # noqa: E402


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(HERE)
# 当前只标注 Jetty 层（asccomm_work_queue）。ain / asccomm / ccu 等其他层
# 待各自的 Doxygen 标注补齐后再纳入，避免生成没有 override_id 可关联的空壳头部。
API_DOC_DIRS = (
    "docs/zh/api/aicore/asccomm_work_queue",
    "docs/en/api/aicore/asccomm_work_queue",
)


def _first_paragraph(lines: list[str], start: int) -> str:
    """取标题后第一段非空正文，去掉 Markdown 标记。"""
    collected: list[str] = []
    for line in lines[start:]:
        stripped = line.strip()
        if not stripped:
            if collected:
                break
            continue
        if stripped.startswith("#"):
            break
        collected.append(stripped)
        if len(collected) >= 3:
            break
    text = " ".join(collected)
    text = re.sub(r"<!--.*?-->", "", text, flags=re.S)
    text = re.sub(r"[`*]", "", text)
    return re.sub(r"\s+", " ", text).strip()


def _supported_platforms(text: str) -> list[str]:
    """从“产品支持情况”段里取标为支持的架构号。"""
    supported: list[str] = []
    for match in re.finditer(r'<!-- npu="([^"]+)"[^>]*-->(.*?)<!-- end', text, re.S):
        npu, body = match.group(1), match.group(2)
        if re.search(r"^\s*-\s*.*[：:]\s*支持\s*$", body, re.M):
            supported.append(npu)
    return sorted(set(supported))


def _arch_of_platform(platform: str) -> str | None:
    """把文档里的 npu 编号映射到 @archs 用的架构号。

    映射表来自 schema 的 doc_arch_aliases，不在脚本里写死产品型号；新增产品
    只需在 schema 注册，标注器自动识别。
    """
    mapping = api_scanner.doc_arch_aliases()
    return mapping.get(platform)


def collect_api_docs() -> list[Path]:
    docs: list[Path] = []
    for base in API_DOC_DIRS:
        folder = ROOT / base
        if not folder.is_dir():
            continue
        docs.extend(sorted(folder.rglob("*.md")))
    return docs


def _name_words(value: str) -> set[str]:
    """Split a symbol into lowercase word pieces for page/declaration matching."""
    return {p for p in re.split(r"[^a-z0-9]+", value.lower().replace("_", " ")) if p}


def _strip_prefix(text: str, prefix: str) -> str:
    """str.removeprefix 的 Python 3.7 兼容实现。"""
    return text[len(prefix) :] if text.startswith(prefix) else text


def _is_meta_line(line: str) -> bool:
    """头文件路径、列表项等元信息行不能当作功能描述。"""
    stripped = line.strip()
    if not stripped:
        return True
    if stripped.startswith(("头文件", "#", "<!--")):
        return True
    return bool(re.match(r"^[-*]\s", stripped))


def _title_words(title: str) -> set[str]:
    """Page titles may carry a model prefix and CJK text; keep only symbol words."""
    return _name_words(_strip_prefix(title, "simt_"))


def _matches_declared_struct(title: str) -> bool:
    """Recognise a data-structure page by the type names in the headers."""
    words = _title_words(title)
    return any(words == _name_words(t) for t in api_scanner.declared_types())


def _struct_header_for_page(title: str, wants_simt: bool) -> str:
    """Return the header that declares the type/alias described by a page."""
    layout = api_scanner.detect_layout()
    if layout is None:
        raise RuntimeError("cannot locate Jetty headers")
    words = _title_words(title)
    headers = api_scanner.declared_type_headers()
    candidates = [
        path
        for type_name, paths in headers.items()
        if words == _name_words(type_name)
        for path in sorted(paths)
    ]
    preferred = layout.headers[1] if wants_simt else layout.headers[0]
    if preferred in candidates:
        return preferred
    if candidates:
        return candidates[0]
    return preferred


def build_header(path: Path, decls: list) -> dict | None:
    text = path.read_text(encoding="utf-8", errors="replace")
    if text.startswith("---\n"):
        return None  # 已标注，跳过

    lines = text.splitlines()
    title = None
    title_line = 0
    for index, line in enumerate(lines):
        if line.startswith("# "):
            title = line[2:].strip()
            title_line = index
            break
    if not title:
        return None

    # 文档页与声明靠 override_id 对应：simt_write_nbi.md -> wq.simt.write_nbi，
    # drain.md -> wq.simd.drain。模型前缀是本仓文档树的既有命名约定，
    # 新页面沿用该约定即可自动关联；同名多重载靠完整 ID 区分。
    wants_simt = path.stem.startswith("simt_")
    method = _strip_prefix(title, "simt_") if wants_simt else title
    model = "simt" if wants_simt else "simd"
    exact = [d for d in decls if d.override_id == f"wq.{model}.{method}"]
    matched = exact or [
        d for d in decls if d.method == method and (d.model == "simt") == wants_simt
    ]

    # 优先从“## 功能说明”段取第一段实体描述：标题后紧跟的通常是“产品支持情况”，
    # 而“头文件路径：”与 ``- SIMD：…`` 列表只是元信息，都不适合作为检索摘要。
    summary = ""
    for index, line in enumerate(lines):
        if line.strip() == "## 功能说明":
            for offset in range(index + 1, min(index + 12, len(lines))):
                candidate = lines[offset].strip()
                if candidate.startswith("#"):
                    break
                if _is_meta_line(candidate):
                    continue
                cleaned = re.sub(r"\[([^\]]+)\]\([^)]*\)", r"\1", candidate)
                cleaned = re.sub(r"[`*]", "", cleaned)
                summary = re.sub(r"\s+", " ", cleaned).strip()
                break
            break
    if not summary:
        summary = _first_paragraph(lines, title_line + 1)
    if summary and _is_meta_line(summary):
        summary = ""
    if not summary and matched:
        summary = matched[0].brief or ""
    if not summary:
        summary = f"{title} 的接口说明"

    platforms = _supported_platforms(text)
    archs = sorted({a for a in (_arch_of_platform(p) for p in platforms) if a})

    is_struct_page = _matches_declared_struct(title)
    if is_struct_page:
        # 描述按句号截断，避免把整段功能说明塞进候选展示。
        first_sentence = re.split(r"[。！？]", summary, maxsplit=1)[0].strip()
        header = {
            "okftype": "concept",
            "description": first_sentence,
            "tag": [{"roles": ["communication"]}],
            "dependencies": [
                {
                    "path": _struct_header_for_page(title, wants_simt),
                    "kind": "constrained_by",
                }
            ],
            "version": ">=9.2.0",
        }
        return {"header": header, "title": title, "matched": 1, "archs": archs}

    header = {
        "okftype": "reference.api",
        "description": summary[:200],
        "tag": [{"roles": ["communication"]}],
        "dependencies": [],
        "version": ">=9.2.0",
    }
    for decl in matched[:1]:
        header["dependencies"].append(
            {"path": decl.path, "kind": "related", "override_id": decl.override_id}
        )
    return {"header": header, "title": title, "matched": len(matched), "archs": archs}


def render_yaml(header: dict) -> str:
    lines = ["---"]
    lines.append(f"okftype: {header['okftype']}")
    description = header["description"].replace('"', "'")
    lines.append(f'description: "{description}"')
    lines.append("tag:")
    for item in header["tag"]:
        for key, values in item.items():
            lines.append(f"  - {key}: [{', '.join(values)}]")
    lines.append("dependencies:")
    if header["dependencies"]:
        for dep in header["dependencies"]:
            lines.append(f"  - path: {dep['path']}")
            lines.append(f"    kind: {dep['kind']}")
            if dep.get("override_id"):
                lines.append(f"    override_id: {dep['override_id']}")
    lines.append('version: ">=9.2.0"')
    lines.append("---")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--write", action="store_true", help="写回文件；省略时只打印将要标注的页面"
    )
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args(argv)

    decls = [d for d in api_scanner.scan() if d.annotated]
    docs = collect_api_docs()
    planned = []
    skipped = []
    for path in docs:
        if path.name.lower() in ("readme.md", "index.md") or path.name.startswith(
            "_dump"
        ):
            skipped.append(path)
            continue
        try:
            plan = build_header(path, decls)
        except (OSError, UnicodeError) as error:
            print(f"ERROR {path}: {error}", file=sys.stderr)
            return 1
        if plan is None:
            skipped.append(path)
        elif plan["matched"] == 0:
            # 没有关联声明的页面可能是结构/概念页；它们应由人工补充合适的
            # OKF 类型和依赖，不能自动伪装成 reference.api。
            skipped.append(path)
        else:
            planned.append((path, plan))

    print(f"待标注 {len(planned)} 页，跳过 {len(skipped)} 页（已有头部或非 API 页）")
    shown = planned if args.verbose else planned[:10]
    for path, plan in shown:
        print(
            f"  {path.relative_to(ROOT).as_posix()}  matched={plan['matched']}  {plan['title']}"
        )

    if args.write:
        for path, plan in planned:
            text = path.read_text(encoding="utf-8")
            path.write_text(render_yaml(plan["header"]) + "\n" + text, encoding="utf-8")
        print(f"已写入 {len(planned)} 页")
    else:
        print("（dry-run；加 --write 写回）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
