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

"""构建 asc-comm 通信硬件事实库的 SQLite 数据库。

读取 schema.sql 与 data/ 下的 CSV，按表写入 SQLite，从 schema.sql 的注释生成数据字典，
最后执行 checks.sql 里的全部校验。只用 Python 标准库，兼容 Python 3.10+。

与 asc-devkit 的差异：asc-comm 的业务编码直接作为 TEXT 主键，CSV 里写什么就入库什么，
不做 id 映射；列表型数据（spec_condition、constraint_api、arch_feature）各自独立成表、
独立成 CSV，不在 build 时展开。

    python3 build_db.py                            # 构建到默认用户缓存目录
    python3 build_db.py --output hardware.sqlite3  # 构建到指定路径
    python3 build_db.py --check                    # 只跑校验
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import json
import os
import re
import sqlite3
import sys
import urllib.parse
from datetime import datetime, timezone
from pathlib import Path

SCHEMA_VERSION = "1"
MODULE_ROOT = Path(__file__).resolve().parent

# scripts/ 目录与 modules/facts/ 的相对位置，用于导入 api_scanner 校验 override_id。
SCRIPTS_DIR = MODULE_ROOT.parent / "apis" / "scripts"

# 写入顺序：先写被引用表，再写引用表。SQLite 的外键默认立即检查，顺序错了会失败。
LOAD_ORDER = (
    "source_document",
    "npu_arch",
    "component",
    "metric",
    "condition",
    "feature",
    "spec_value",
    "spec_condition",
    "hardware_constraint",
    "constraint_api",
    "arch_feature",
    "data_path",
    "arch_change",
    "doc_conflict",
)


class LoadError(Exception):
    """数据文件或数据库有问题。"""


def _strip_comment_tail(text: str) -> str | None:
    """取行尾的 -- 注释，忽略字符串字面量里的 --。"""
    quote = False
    for index, char in enumerate(text):
        if char == "'":
            quote = not quote
        elif not quote and text.startswith("--", index):
            return text[index + 2 :].strip()
    return None


def parse_schema(sql: str) -> dict:
    """从 schema.sql 取出表、字段与注释。

    返回 {"tables": {表名: {"comment", "columns": [(字段名, 类型, 注释)]}}, "views": {视图名: 注释}}。
    """
    lines = sql.split("\n")
    tables: dict[str, dict] = {}
    views: dict[str, str] = {}
    pending: list[str] = []
    column_start = re.compile(r"\s{2}(\w+)\s+(INTEGER|TEXT|REAL)\b(.*)$")

    def take_comment() -> str:
        nonlocal pending
        kept = []
        for line in pending:
            text = line[2:].strip()
            # 分隔线（如 “-- 规格 --------”）只取标题文字。
            if re.fullmatch(r".*\s[-=]{3,}", text):
                text = re.sub(r"\s[-=]{3,}$", "", text).strip()
            if text and not re.fullmatch(r"[-=]{3,}", text):
                kept.append(text)
        pending = []
        return "\n".join(kept)

    index = 0
    while index < len(lines):
        line = lines[index]
        if re.fullmatch(r"-- [-=]{3,}", line.strip()):
            pending = []
        elif line.startswith("--"):
            pending.append(line)
            index += 1
            continue
        table = re.match(r"CREATE TABLE (\w+) \(", line)
        if table:
            name = table.group(1)
            comment = take_comment()
            columns = []
            index += 1
            while index < len(lines) and lines[index].strip() != ");":
                column = column_start.match(lines[index])
                if column:
                    field_comment = _strip_comment_tail(column.group(3))
                    # CHECK / PRIMARY KEY 跨行时，注释可能写在续行末尾；找到为止。
                    lookahead = index + 1
                    while (
                        field_comment is None
                        and lookahead < len(lines)
                        and lines[lookahead].strip() != ");"
                    ):
                        if column_start.match(lines[lookahead]):
                            break
                        field_comment = _strip_comment_tail(lines[lookahead])
                        lookahead += 1
                    columns.append((column.group(1), column.group(2), field_comment))
                    index = lookahead
                else:
                    index += 1
            tables[name] = {"comment": comment, "columns": columns}
            index += 1
            continue
        view = re.match(r"CREATE VIEW (\w+) AS", line)
        if view:
            views[view.group(1)] = take_comment()
            index += 1
            continue
        if line.strip():
            pending = []
        index += 1
    return {"tables": tables, "views": views}


def data_files(data_dir: Path) -> dict[str, Path]:
    """{表名: 路径}，按领域分子目录存放，文件名即表名。"""
    files = {}
    for path in sorted(Path(data_dir).glob("*/*.csv")):
        if path.stem in files:
            raise LoadError(
                f"表 {path.stem} 出现了两个数据文件：{files[path.stem]} 与 {path}"
            )
        files[path.stem] = path
    return files


def read_csv(path: Path) -> tuple[list[str], list[tuple[int, dict]]]:
    with open(path, encoding="utf-8", newline="") as handle:
        reader = csv.reader(handle)
        try:
            header = next(reader)
        except StopIteration:
            raise LoadError(f"{path}: 空文件") from None
        rows = []
        for number, values in enumerate(reader, start=2):
            if not any(value.strip() for value in values):
                continue
            if len(values) != len(header):
                raise LoadError(
                    f"{path}:{number}: 列数为 {len(values)}，表头为 {len(header)}"
                )
            rows.append((number, dict(zip(header, values))))
        return header, rows


def fingerprint(schema_sql: str, files: dict[str, Path]) -> str:
    digest = hashlib.sha256()
    digest.update(schema_sql.encode("utf-8"))
    for table in sorted(files):
        digest.update(table.encode("utf-8"))
        digest.update(hashlib.sha256(files[table].read_bytes()).digest())
    return digest.hexdigest()[:16]


def _insert_table(
    connection: sqlite3.Connection,
    table: str,
    header: list[str],
    rows: list[tuple[int, dict]],
    path: Path,
):
    """把一张表的 CSV 行写入数据库。空字符串表示 NULL。"""
    statement = f"INSERT INTO {table} ({', '.join(header)}) VALUES ({', '.join('?' * len(header))})"
    for number, row in rows:
        values = [row[name] if row[name].strip() else None for name in header]
        try:
            connection.execute(statement, values)
        except sqlite3.IntegrityError as error:
            raise LoadError(f"{path}:{number}: 写入 {table} 失败：{error}") from None


def build(schema_path, data_dir, output, checks_path=None, force=False) -> dict:
    """构建数据库并返回摘要。"""
    schema_path, data_dir, output = Path(schema_path), Path(data_dir), Path(output)
    schema_sql = schema_path.read_text(encoding="utf-8")
    schema = parse_schema(schema_sql)
    files = data_files(data_dir)
    generated = {"schema_meta", "data_dictionary"}
    expected = set(schema["tables"]) - generated
    missing = sorted(expected - set(files))
    if missing:
        raise LoadError("缺少数据文件：" + ", ".join(f"{t}.csv" for t in missing))
    unexpected = sorted(set(files) - expected)
    if unexpected:
        raise LoadError(
            "数据文件对应不到模式里的表：" + ", ".join(f"{t}.csv" for t in unexpected)
        )
    version = fingerprint(schema_sql, files)
    if output.exists() and not force:
        existing = None
        try:
            probe = connect_readonly(output)
            try:
                existing = dict(
                    probe.execute("SELECT key, value FROM schema_meta")
                ).get("data_version")
            finally:
                probe.close()
        except sqlite3.Error:
            existing = None
        if existing == version:
            return {
                "output": str(output),
                "data_version": version,
                "reused": True,
                "row_counts": row_counts(output),
            }

    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_name(f"{output.name}.{os.getpid()}.tmp")
    if temporary.exists():
        temporary.unlink()
    counts: dict[str, int] = {}
    try:
        connection = sqlite3.connect(temporary, isolation_level=None)
        try:
            connection.execute("PRAGMA foreign_keys = ON")
            connection.executescript(schema_sql)
            connection.execute("BEGIN")
            ordered = [table for table in LOAD_ORDER if table in files] + [
                table for table in sorted(files) if table not in LOAD_ORDER
            ]
            for table in ordered:
                path = files[table]
                header, rows = read_csv(path)
                allowed = {name for name, _, _ in schema["tables"][table]["columns"]}
                unknown = [name for name in header if name not in allowed]
                if unknown:
                    raise LoadError(
                        f"{path}: 列 {', '.join(unknown)} 在 schema.sql 的 {table} 里不存在"
                    )
                _insert_table(connection, table, header, rows, path)
                counts[table] = len(rows)
            connection.executemany(
                "INSERT INTO data_dictionary (table_name, column_name, ordinal, comment) VALUES (?, ?, ?, ?)",
                dictionary_rows(schema, connection),
            )
            meta = {
                "schema_version": SCHEMA_VERSION,
                "data_version": version,
                "built_at": datetime.now(timezone.utc).isoformat(timespec="seconds"),
                "data_dir": str(data_dir),
                "row_counts": json.dumps(counts, ensure_ascii=False, sort_keys=True),
            }
            connection.executemany(
                "INSERT INTO schema_meta (key, value) VALUES (?, ?)",
                sorted(meta.items()),
            )
            connection.execute("COMMIT")
            violations = connection.execute("PRAGMA foreign_key_check").fetchall()
            if violations:
                table, rowid, parent, _ = violations[0]
                raise LoadError(
                    f"外键校验失败（共 {len(violations)} 处），例如表 {table} 第 {rowid} 行引用了 {parent} 中不存在的记录"
                )
            integrity = connection.execute("PRAGMA integrity_check").fetchone()[0]
            if integrity != "ok":
                raise LoadError(f"数据库完整性检查未通过：{integrity}")
            failures = run_checks(connection, checks_path) if checks_path else []
            failures += run_api_reference_check(connection)
            if failures:
                details = "\n".join(
                    f"  - {name}: {len(rows)} 行未通过，例如 {rows[0][-1]}"
                    for name, rows in failures
                )
                raise LoadError(f"数据校验未通过：\n{details}")
            connection.execute("ANALYZE")
        finally:
            connection.close()
        os.replace(temporary, output)
    except BaseException:
        if temporary.exists():
            temporary.unlink()
        raise
    return {
        "output": str(output),
        "data_version": version,
        "reused": False,
        "row_counts": counts,
    }


def dictionary_rows(schema: dict, connection: sqlite3.Connection) -> list[tuple]:
    """data_dictionary：表级与字段级注释，外加视图说明与列名。"""
    rows = []
    for name, table in schema["tables"].items():
        rows.append((name, "", 0, table["comment"]))
        for ordinal, (column, _, comment) in enumerate(table["columns"], start=1):
            if not comment:
                raise LoadError(
                    f"schema.sql: {name}.{column} 没有注释，数据字典要求每个字段都有说明"
                )
            rows.append((name, column, ordinal, comment))
    for name, comment in schema["views"].items():
        fields = [row[1] for row in connection.execute(f"PRAGMA table_info({name})")]
        rows.append((name, "", 0, (comment or "") + "\n列：" + ", ".join(fields)))
    return rows


def row_counts(database) -> dict:
    connection = connect_readonly(database)
    try:
        return json.loads(
            connection.execute(
                "SELECT value FROM schema_meta WHERE key = 'row_counts'"
            ).fetchone()[0]
        )
    finally:
        connection.close()


def connect_readonly(database):
    """以只读方式打开数据库。"""
    path = Path(database)
    if not path.is_file():
        raise sqlite3.OperationalError(f"数据库不存在：{path}")
    return sqlite3.connect(
        "file:" + urllib.parse.quote(path.resolve().as_posix(), safe="/:") + "?mode=ro",
        uri=True,
    )


def parse_checks(text: str) -> list[tuple[str, str]]:
    """checks.sql -> [(名称, SQL)]。每段以 “-- check: 名称” 开头。"""
    checks, name, buffer = [], None, []
    for line in text.split("\n"):
        match = re.match(r"--\s*check:\s*(.+)", line)
        if match:
            if name is not None:
                checks.append((name, "\n".join(buffer).strip()))
            name, buffer = match.group(1).strip(), []
        elif name is not None and not line.startswith("--"):
            buffer.append(line)
    if name is not None:
        checks.append((name, "\n".join(buffer).strip()))
    return [(name, sql) for name, sql in checks if sql]


def run_checks(connection, checks_path) -> list[tuple[str, list]]:
    """逐项执行校验，返回未通过的 [(名称, 命中行)]。"""
    if not checks_path:
        return []
    failures = []
    for name, sql in parse_checks(Path(checks_path).read_text(encoding="utf-8")):
        try:
            rows = connection.execute(sql).fetchall()
        except sqlite3.Error as error:
            raise LoadError(f"校验 {name} 执行失败：{error}") from None
        if rows:
            failures.append((name, rows))
    return failures


def collect_override_ids() -> set[str]:
    """通过 API 查询 Skill 的公开 CLI 收集 include/ 下已标注的 override_id。

    这是事实库与 API 标注之间唯一的耦合点：constraint_api 里写的 override_id 必须
    真实存在，API 改名或删除后事实库立刻失效。跨 Skill 只走公开入口，不 import 对方
    的内部模块，避免目录重构时两边同时失效。
    """
    import json  # noqa: PLC0415
    import subprocess  # noqa: PLC0415

    api_cli = _api_cli()
    result = subprocess.run(
        [sys.executable, str(api_cli), "catalog", "--format", "json"],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        raise LoadError(
            f"cannot collect override_ids from the API skill: {result.stderr[-400:]}"
        )
    payload = json.loads(result.stdout)
    catalog = payload.get("data", {}).get("catalog", {})
    return {
        item.get("override_id")
        for group in catalog.values()
        if isinstance(catalog, dict)
        for entries in (group.values() if isinstance(group, dict) else [group])
        for item in entries
        if item.get("override_id")
    }


def _api_cli() -> Path:
    """定位 API 查询入口；挂载后 facts 与 apis 是两个独立资源目录。"""
    for candidate in (
        MODULE_ROOT.parent / "apis" / "scripts" / "access.py",
        MODULE_ROOT.parent / "asc-comm-apis" / "scripts" / "access.py",
    ):
        if candidate.is_file():
            return candidate
    raise LoadError(
        f"cannot locate the API skill CLI next to the facts bundle: {MODULE_ROOT.parent}"
    )


def run_api_reference_check(connection) -> list[tuple[str, list]]:
    """校验 constraint_api.override_id 都能在 include/ 的标注里找到。"""
    known = collect_override_ids()
    rows = (
        connection.execute(
            "SELECT constraint_key, override_id FROM constraint_api WHERE override_id NOT IN (%s)"
            % ",".join("?" * len(known)),
            sorted(known),
        ).fetchall()
        if known
        else connection.execute(
            "SELECT constraint_key, override_id FROM constraint_api"
        ).fetchall()
    )
    return [("constraint-api-reference", rows)] if rows else []


def check(database, checks_path) -> tuple[list[str], list[tuple[str, list]]]:
    connection = connect_readonly(database)
    try:
        failures = run_checks(connection, checks_path)
        failures += run_api_reference_check(connection)
    finally:
        connection.close()
    names = [
        name for name, _ in parse_checks(Path(checks_path).read_text(encoding="utf-8"))
    ]
    return names, failures


def default_cache_dir(env=None) -> Path:
    env = os.environ if env is None else env
    if env.get("ASC_HARNESS_CACHE_DIR"):
        return Path(env["ASC_HARNESS_CACHE_DIR"]).expanduser()
    if env.get("ASCCOMM_KNOWLEDGE_CACHE_DIR"):
        return Path(env["ASCCOMM_KNOWLEDGE_CACHE_DIR"]).expanduser()
    if env.get("XDG_CACHE_HOME"):
        return Path(env["XDG_CACHE_HOME"]).expanduser() / "asc-comm-knowledge"
    if sys.platform == "win32" and env.get("LOCALAPPDATA"):
        return Path(env["LOCALAPPDATA"]) / "asc-comm-knowledge" / "cache"
    home = env.get("HOME") or env.get("USERPROFILE") or Path.home()
    return Path(home) / ".cache" / "asc-comm-knowledge"


def default_output(module_root=MODULE_ROOT, env=None) -> tuple[Path, str]:
    """按数据指纹确定默认数据库位置。"""
    env = os.environ if env is None else env
    files = data_files(Path(module_root) / "data")
    version = fingerprint(
        (Path(module_root) / "schema.sql").read_text(encoding="utf-8"), files
    )
    explicit = env.get("ASCCOMM_HARDWARE_DB")
    if explicit:
        return Path(explicit).expanduser(), version
    return default_cache_dir(env) / "hardware" / f"hardware-{version}.sqlite3", version


def ensure_database(
    output=None, module_root=MODULE_ROOT, force=False, env=None
) -> tuple[Path, dict]:
    module_root = Path(module_root)
    if output is None:
        output, _ = default_output(module_root, env)
    output = Path(output)
    summary = build(
        module_root / "schema.sql",
        module_root / "data",
        output,
        module_root / "checks.sql",
        force=force,
    )
    return output, summary


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    parser.add_argument(
        "--schema", default=str(MODULE_ROOT / "schema.sql"), help="模式文件"
    )
    parser.add_argument(
        "--data-dir", default=str(MODULE_ROOT / "data"), help="数据文件目录"
    )
    parser.add_argument(
        "--checks", default=str(MODULE_ROOT / "checks.sql"), help="校验文件"
    )
    parser.add_argument(
        "--output", default=None, help="输出数据库路径（省略时构建到默认用户缓存目录）"
    )
    parser.add_argument(
        "--force", action="store_true", help="即使数据指纹未变也重新构建"
    )
    parser.add_argument("--check", action="store_true", help="只校验已有数据库")
    parser.add_argument(
        "--json", dest="as_json", action="store_true", help="以 JSON 输出摘要"
    )
    args = parser.parse_args(argv)
    try:
        if args.check:
            output = (
                Path(args.output) if args.output else default_output(MODULE_ROOT)[0]
            )
            names, failures = check(output, args.checks)
            summary = {
                "output": str(output),
                "checks": len(names),
                "failures": {name: len(rows) for name, rows in failures},
            }
        else:
            if args.output:
                summary = build(
                    args.schema, args.data_dir, args.output, args.checks, args.force
                )
            else:
                output, _ = default_output(MODULE_ROOT)
                summary = build(
                    args.schema, args.data_dir, output, args.checks, args.force
                )
    except (LoadError, OSError, sqlite3.Error) as error:
        print(f"build_db: {error}", file=sys.stderr)
        return 1
    if args.as_json:
        print(json.dumps(summary, ensure_ascii=False, indent=2))
        return 1 if summary.get("failures") else 0
    if args.check:
        print(
            f"共 {summary['checks']} 项校验，{sum(summary['failures'].values())} 行未通过"
        )
        return 1 if summary["failures"] else 0
    state = "数据未变，沿用已有数据库" if summary["reused"] else "构建完成"
    counts = summary["row_counts"]
    print(f"{state}：{summary['output']}")
    print(
        f"数据指纹 {summary['data_version']}，共 {sum(counts.values())} 行，{len(counts)} 张表"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
