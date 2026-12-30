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
"""校验 modules/facts/ 的 bundle 契约与目录结构。

对齐 cannbot-knowledge 的 check_bundle.py，但只保留与本 bundle 相关的检查：
manifest 完整性、skills 指向真实目录、schema/数据文件一一对应、文档引用的规模数字
与实际一致。不依赖外部 skill-spec.json。

    python3 check_bundle.py

退出码：0 通过，1 有问题。
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

BUNDLE_DIR = Path(__file__).resolve().parent

REQUIRED_STRING_FIELDS = (
    "bundle_id",
    "provider_id",
    "role",
    "contract_version",
    "cache_namespace",
)


def _is_relative_to(path: Path, root: Path) -> bool:
    """Path.is_relative_to 的 Python 3.7 兼容实现。"""
    try:
        path.relative_to(root)
    except ValueError:
        return False
    return True


def validate_manifest(bundle: object, issues: list[str]) -> None:
    if not isinstance(bundle, dict):
        issues.append("[Manifest] bundle.json 必须是 JSON 对象")
        return
    for field in REQUIRED_STRING_FIELDS:
        value = bundle.get(field)
        if not isinstance(value, str) or not value.strip():
            issues.append(f"[Manifest] 缺少或空的必填字段 {field!r}")
    if bundle.get("schema_version") != 1:
        issues.append(
            f"[Manifest] schema_version={bundle.get('schema_version')!r}，预期 1"
        )
    if bundle.get("contract_version") != "facts.v1":
        issues.append(
            f"[Manifest] contract_version={bundle.get('contract_version')!r}，预期 facts.v1"
        )
    namespace = bundle.get("cache_namespace")
    if isinstance(namespace, str) and not re.fullmatch(r"[a-z][a-z0-9_-]*", namespace):
        issues.append(f"[Manifest] 非法的 cache_namespace {namespace!r}")
    commands = bundle.get("build_cache")
    if not isinstance(commands, list) or not commands:
        issues.append("[Manifest] build_cache 必须是非空数组")
    else:
        for command in commands:
            if (
                not isinstance(command, list)
                or not command
                or not all(isinstance(c, str) for c in command)
            ):
                issues.append(
                    f"[Manifest] build_cache 的每一项必须是非空字符串数组：{command!r}"
                )


def check_skills(bundle: dict, issues: list[str]) -> None:
    skills = bundle.get("skills")
    if not isinstance(skills, dict) or not skills:
        issues.append("[Skill] skills 必须是非空映射")
        return
    for skill_id, meta in sorted(skills.items()):
        if not isinstance(meta, dict):
            issues.append(f"[Skill] skills[{skill_id!r}] 必须是对象")
            continue
        if meta.get("category") != "query":
            issues.append(
                f"[Skill] skills[{skill_id!r}].category={meta.get('category')!r}，预期 'query'"
            )
        if meta.get("module") != "hardware":
            issues.append(
                f"[Skill] skills[{skill_id!r}].module={meta.get('module')!r}，预期 'hardware'"
            )
        if meta.get("contract_version") != "facts.v1":
            issues.append(
                f"[Skill] skills[{skill_id!r}].contract_version={meta.get('contract_version')!r}，预期 'facts.v1'"
            )
        relative = meta.get("path")
        if not isinstance(relative, str) or Path(relative).is_absolute():
            issues.append(f"[Skill] skills[{skill_id!r}].path 必须是相对路径")
            continue
        resolved = (BUNDLE_DIR / relative).resolve()
        if not _is_relative_to(resolved, BUNDLE_DIR):
            issues.append(
                f"[Skill] skills[{skill_id!r}].path={relative!r} 逃出技能根目录"
            )
        elif not (resolved / "SKILL.md").is_file():
            issues.append(
                f"[Skill] skills[{skill_id!r}].path={relative!r} 下缺少 SKILL.md"
            )


def check_schema_and_data(issues: list[str]) -> None:
    schema_sql = (BUNDLE_DIR / "schema.sql").read_text(encoding="utf-8")
    tables = set(re.findall(r"(?m)^CREATE TABLE (\w+)", schema_sql))
    views = set(re.findall(r"(?m)^CREATE VIEW (\w+)", schema_sql))
    generated = {"schema_meta", "data_dictionary"}
    csv_files: dict[str, Path] = {}
    for path in sorted((BUNDLE_DIR / "data").rglob("*.csv")):
        csv_files.setdefault(path.stem, path)
    missing = sorted((tables - generated) - set(csv_files))
    if missing:
        issues.append("[Data] 缺少数据文件：" + ", ".join(f"{t}.csv" for t in missing))
    unexpected = sorted(set(csv_files) - (tables - generated))
    if unexpected:
        issues.append(
            "[Data] 数据文件对应不到模式里的表："
            + ", ".join(f"{t}.csv" for t in unexpected)
        )

    # 表级注释必须存在，字段级注释在 build_db 里已经强制。
    for table in sorted(tables):
        match = re.search(rf"(?m)^CREATE TABLE {re.escape(table)} \(", schema_sql)
        if not match:
            continue
        preceding = schema_sql[: match.start()]
        if (
            not preceding.rstrip().endswith("*/")
            and "--" not in preceding.rstrip().splitlines()[-1]
        ):
            issues.append(f"[Schema] 表 {table} 缺少表级注释")

    # README 与 bundle.json 里声明的规模数字必须与实际一致。
    readme = (BUNDLE_DIR / "README.md").read_text(encoding="utf-8")
    for label, actual in (("表", len(tables)), ("视图", len(views))):
        declared = re.findall(rf"(\d+) 张?{label}", readme)
        for number in declared:
            if int(number) != actual:
                issues.append(f"[Docs] README 声明 {number} {label}，实际 {actual}")


def main() -> int:
    issues: list[str] = []
    try:
        bundle = json.loads((BUNDLE_DIR / "bundle.json").read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        print(f"check_bundle: bundle.json 加载失败：{error}")
        return 1
    validate_manifest(bundle, issues)
    check_skills(bundle, issues)
    check_schema_and_data(issues)

    if issues:
        for issue in issues:
            print(f"  ✗ {issue}")
        print(f"check_bundle: {len(issues)} 项未通过")
        return 1
    print("check_bundle: 通过")
    return 0


if __name__ == "__main__":
    sys.exit(main())
