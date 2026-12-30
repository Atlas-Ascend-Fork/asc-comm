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

"""asc-comm 的 asc-harness provider 入口。

知识内容、资源路径、Skill 清单和检查命令均由本仓维护。`exports` 子命令输出
asc-harness 组装工作区所需的清单；`mount` 子命令用于未安装 asc-harness 的 Agent 工作区。

    python3 provider.py exports
    python3 provider.py mount --workspace /path/to/ws [--cache-root /path/to/cache]

退出码：0 成功；1 清单无效、命令失败或已安装的 asc-harness 未登记本 provider。
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys

REPO_ROOT = Path(__file__).resolve().parents[1]
MANIFEST = Path(__file__).with_name("provider.json")
ID_RE = re.compile(r"[a-z0-9][a-z0-9-]*")
CATEGORIES = {"query", "tools", "design", "debug", "optimize", "test", "evaluate"}


def _is_relative_to(path: Path, root: Path) -> bool:
    """Path.is_relative_to 的 Python 3.7 兼容实现。"""
    try:
        path.relative_to(root)
    except ValueError:
        return False
    return True


def _relative(value: object, label: str, *, directory: bool = False) -> Path:
    if not isinstance(value, str) or not value or Path(value).is_absolute():
        raise ValueError(f"provider.json: {label} 必须是非空仓库相对路径")
    path = (REPO_ROOT / value).resolve()
    if not _is_relative_to(path, REPO_ROOT) or not path.exists():
        raise ValueError(f"provider.json: {label} 不存在或越出仓库: {value}")
    if directory and not path.is_dir():
        raise ValueError(f"provider.json: {label} 必须是目录: {value}")
    return path


def _commands(data: dict, kind: str) -> list[list[str]]:
    commands = data.get(kind)
    if not isinstance(commands, list) or not commands:
        raise ValueError(f"provider.json: {kind} 必须是非空命令数组")
    for argv in commands:
        if (
            not isinstance(argv, list)
            or len(argv) < 2
            or not all(isinstance(part, str) and part for part in argv)
            or argv[0] != "python3"
        ):
            raise ValueError(
                f"provider.json: {kind} 的每一项必须以 python3 <script.py> 开头"
            )
        script = _relative(argv[1], f"{kind} 脚本")
        if script.suffix != ".py" or not script.is_file():
            raise ValueError(f"provider.json: {kind} 脚本必须是 .py 文件: {argv[1]}")
    return commands


def load_manifest() -> dict:
    """读取并完整校验导出清单，保证 asc-comm 自身门禁可独立发现契约问题。"""
    data = json.loads(MANIFEST.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ValueError("provider.json 必须是 JSON 对象")
    if data.get("provider_id") != "asc-comm" or data.get("schema_version") != 1:
        raise ValueError("provider.json 的 provider_id 或 schema_version 无效")
    namespace = data.get("cache_namespace")
    if not isinstance(namespace, str) or not ID_RE.fullmatch(namespace):
        raise ValueError(f"provider.json: 非法的 cache_namespace {namespace!r}")
    cache_env = data.get("cache_environment", [])
    if not isinstance(cache_env, list) or any(
        not isinstance(key, str) or not re.fullmatch(r"[A-Z][A-Z0-9_]*_CACHE_DIR", key)
        for key in cache_env
    ):
        raise ValueError(
            "provider.json: cache_environment 必须是 *_CACHE_DIR 环境变量名数组"
        )
    resources = data.get("resources")
    if not isinstance(resources, dict) or not resources:
        raise ValueError("provider.json: resources 必须是非空映射")
    for mount, relative in resources.items():
        if not isinstance(mount, str) or not ID_RE.fullmatch(mount):
            raise ValueError(f"provider.json: 非法的资源名 {mount!r}")
        _relative(relative, f"resources.{mount}", directory=True)
    skills = data.get("skills")
    if not isinstance(skills, dict) or not skills:
        raise ValueError("provider.json: skills 必须是非空映射")
    for name, entry in skills.items():
        if (
            not isinstance(name, str)
            or not ID_RE.fullmatch(name)
            or not isinstance(entry, dict)
        ):
            raise ValueError(f"provider.json: 非法的 Skill 导出 {name!r}")
        if (
            entry.get("category") not in CATEGORIES
            or entry.get("resource") not in resources
        ):
            raise ValueError(
                f"provider.json: Skill {name} 的 category 或 resource 无效"
            )
        resource_root = _relative(
            resources[entry["resource"]], f"resources.{entry['resource']}"
        )
        package = resource_root / str(entry.get("path", ""))
        if package.name != name or not (package / "SKILL.md").is_file():
            raise ValueError(
                f"provider.json: Skill {name} 缺少 SKILL.md 或目录名不一致: {package}"
            )
        text = (package / "SKILL.md").read_text(encoding="utf-8")
        if not re.search(r"(?m)^name:\s*" + re.escape(name) + r"\s*$", text):
            raise ValueError(f"provider.json: Skill {name} 的 frontmatter name 不一致")
    _commands(data, "build_cache")
    _commands(data, "checks")
    return data


def exports() -> dict:
    return load_manifest()


def link(target: Path, source: Path) -> str:
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.is_symlink() and target.resolve() == source.resolve():
        return "reused"
    if target.exists() or target.is_symlink():
        raise ValueError(f"拒绝覆盖工作区已有内容: {target}")
    target.symlink_to(source)
    return "linked"


def run_cache_command(argv: list[str], cache_root: Path) -> None:
    env = {
        **os.environ,
        "ASC_HARNESS_CACHE_DIR": str(cache_root),
        "ASCCOMM_KNOWLEDGE_CACHE_DIR": str(cache_root),
    }
    command = [sys.executable, "-X", "utf8", str(REPO_ROOT / argv[1]), *argv[2:]]
    proc = subprocess.run(
        command,
        cwd=REPO_ROOT,
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )
    if proc.returncode:
        detail = (proc.stdout + proc.stderr)[-2000:]
        raise ValueError(f"asc-comm 命令执行失败: {argv[1]}\n{detail}")


def build_cache(cache_root: Path) -> None:
    cache_root.mkdir(parents=True, exist_ok=True)
    for argv in load_manifest()["build_cache"]:
        run_cache_command(argv, cache_root)


def mount(workspace: Path) -> dict:
    workspace = workspace.expanduser().resolve()
    workspace.mkdir(parents=True, exist_ok=True)
    data = load_manifest()
    skills = {}
    for name, entry in data["skills"].items():
        source = REPO_ROOT / data["resources"][entry["resource"]] / entry["path"]
        skills[name] = link(workspace / ".agents/skills" / name, source)
    resources = {
        name: link(
            workspace / ".asc_harness/resources" / name,
            REPO_ROOT / relative,
        )
        for name, relative in data["resources"].items()
    }
    return {
        "workspace": str(workspace),
        "skills": skills,
        "resources": resources,
    }


def default_cache_root() -> Path:
    configured = os.environ.get("ASC_HARNESS_CACHE_DIR") or os.environ.get(
        "ASCCOMM_KNOWLEDGE_CACHE_DIR"
    )
    return (
        (Path(configured) if configured else Path.home() / ".cache/asc-comm-knowledge")
        .expanduser()
        .resolve()
    )


def harness_registration() -> dict:
    install_root = (
        Path(os.environ.get("ASC_HARNESS", Path.home() / "asc_harness"))
        .expanduser()
        .resolve()
    )
    path = install_root / "harness/providers.json"
    registered = False
    reason = "harness_not_installed"
    if path.is_file():
        registered = "asc-comm" in json.loads(path.read_text(encoding="utf-8")).get(
            "providers", {}
        )
        reason = None if registered else "provider_not_registered"
    return {"registered": registered, "reason": reason, "path": str(path)}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "action", choices=("exports", "mount"), nargs="?", default="exports"
    )
    parser.add_argument("--workspace", type=Path, help="mount: 目标 Agent 工作区")
    parser.add_argument("--cache-root", type=Path, help="mount: 派生缓存目录")
    args = parser.parse_args()
    if args.action == "exports":
        print(json.dumps(exports(), ensure_ascii=False, indent=2))
        return 0
    if not args.workspace:
        parser.error("mount 需要 --workspace")
    cache = (args.cache_root or default_cache_root()).expanduser().resolve()
    build_cache(cache)
    report = mount(args.workspace)
    report["cache"] = {"ok": True, "cache_root": str(cache)}
    report["provider"] = harness_registration()
    print(json.dumps(report, ensure_ascii=False, indent=2))
    if (
        report["provider"]["registered"]
        or report["provider"]["reason"] == "harness_not_installed"
    ):
        return 0
    print(
        json.dumps(
            {
                "ok": False,
                "error": "provider_not_registered",
                "next_action": "升级 asc-harness，或执行 asc-harness providers sync --asc-comm /path/to/asc-comm",
            },
            ensure_ascii=False,
            indent=2,
        ),
        file=sys.stderr,
    )
    return 1


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as error:
        print(str(error), file=sys.stderr)
        sys.exit(1)
