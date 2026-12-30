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

"""查询 asc-comm 通信硬件事实库。

数据库按需构建：数据指纹变化时自动重建，否则复用已有数据库。

    python3 query.py discover                          # 总览
    python3 query.py specs --arch 3510 --component WQE  # 按架构与组件筛选规格
    python3 query.py constraints --api wq.simt.ring_doorbell
    python3 query.py features --arch 3510
    python3 query.py search --query "DWQE"              # 全文检索
    python3 query.py evidence --key 3510-wqebb-size     # 查看一条事实的出处
    python3 query.py dictionary                        # 数据字典
    python3 query.py sql "SELECT ..."                   # 只读 SQL
    python3 query.py check                              # 重跑全部校验

所有子命令支持 --json，输出结构化结果供 agent 消费。
"""

from __future__ import annotations

import argparse
import json
import sqlite3
import sys
from pathlib import Path

import build_db

NOT_FOUND = 3


def _rows(connection, sql, params=()):
    cursor = connection.execute(sql, params)
    names = [description[0] for description in cursor.description]
    return [dict(zip(names, row)) for row in cursor.fetchall()]


def _output(args, payload, render):
    if args.json:
        print(json.dumps(payload, ensure_ascii=False, indent=2))
    else:
        render(payload)
    return 0 if payload else NOT_FOUND


def _render_table(rows, columns):
    if not rows:
        print("无匹配结果")
        return
    widths = {
        name: max(len(name), *(len(str(row.get(name) or "")) for row in rows))
        for name in columns
    }
    print("  ".join(name.ljust(widths[name]) for name in columns))
    for row in rows:
        print(
            "  ".join(
                str(row.get(name) if row.get(name) is not None else "").ljust(
                    widths[name]
                )
                for name in columns
            )
        )


def cmd_discover(connection, args):
    payload = {
        "arch": _rows(
            connection, "SELECT arch, dav_name, product FROM npu_arch ORDER BY arch"
        ),
        "coverage": _rows(
            connection, "SELECT * FROM v_domain_coverage ORDER BY arch, kind"
        ),
        "components": _rows(
            connection,
            "SELECT node_key, name, component_type, parent_key FROM component ORDER BY node_key",
        ),
        "metrics": _rows(
            connection, "SELECT metric, name, dimension FROM metric ORDER BY metric"
        ),
    }
    if args.json:
        print(json.dumps(payload, ensure_ascii=False, indent=2))
        return 0
    print("架构：")
    _render_table(payload["arch"], ["arch", "dav_name", "product"])
    print("\n覆盖率：")
    _render_table(payload["coverage"], ["kind", "arch", "rows"])
    print("\n组件：")
    _render_table(
        payload["components"], ["node_key", "name", "component_type", "parent_key"]
    )
    print("\n指标：")
    _render_table(payload["metrics"], ["metric", "name", "dimension"])
    return 0


def _like_pattern(value: str) -> str:
    """Translate a shell-style wildcard into a SQL LIKE pattern."""
    return (
        value.replace("\\", "\\\\")
        .replace("%", "\\%")
        .replace("_", "\\_")
        .replace("*", "%")
    )


def cmd_specs(connection, args):
    sql = "SELECT * FROM v_spec WHERE 1=1"
    params = []
    if args.arch:
        sql += " AND arch = ?"
        params.append(args.arch)
    if args.component:
        if any(ch in args.component for ch in "*?"):
            sql += " AND component_key LIKE ?"
            params.append(_like_pattern(args.component))
        else:
            sql += " AND component_key = ?"
            params.append(args.component)
    if args.metric:
        metrics = [item.strip() for item in args.metric.split(",") if item.strip()]
        clauses = []
        for item in metrics:
            if any(ch in item for ch in "*?"):
                clauses.append("metric LIKE ?")
                params.append(_like_pattern(item))
            else:
                clauses.append("metric = ?")
                params.append(item)
        sql += " AND (" + " OR ".join(clauses) + ")"
    if args.evidence:
        sql += " AND evidence = ?"
        params.append(args.evidence)
    if args.query:
        sql += " AND (spec_key LIKE ? OR metric LIKE ? OR component LIKE ? OR value_text LIKE ? OR notes LIKE ?)"
        pattern = f"%{args.query}%"
        params += [pattern] * 5
    rows = _rows(connection, sql + " ORDER BY component_key, metric", params)
    if args.json:
        print(
            json.dumps(
                {"count": len(rows), "specs": rows}, ensure_ascii=False, indent=2
            )
        )
        return 0 if rows else NOT_FOUND
    print(f"共 {len(rows)} 条规格")
    _render_table(
        rows,
        [
            "spec_key",
            "component_key",
            "metric",
            "value_numeric",
            "value_text",
            "unit",
            "evidence",
        ],
    )
    return 0 if rows else NOT_FOUND


def cmd_constraints(connection, args):
    sql = """
        SELECT v.*, group_concat(ca.override_id, ', ') AS apis
          FROM v_constraint v
          LEFT JOIN constraint_api ca ON ca.constraint_key = v.constraint_key
         WHERE 1=1
    """
    params = []
    if args.arch:
        sql += " AND arch = ?"
        params.append(args.arch)
    if args.component:
        sql += " AND component_key = ?"
        params.append(args.component)
    if args.category:
        sql += " AND category = ?"
        params.append(args.category)
    if args.api:
        sql += " AND EXISTS (SELECT 1 FROM constraint_api f WHERE f.constraint_key = v.constraint_key AND f.override_id = ?)"
        params.append(args.api)
    sql += " GROUP BY v.constraint_key ORDER BY v.category, v.constraint_key"
    rows = _rows(connection, sql, params)
    for row in rows:
        row["apis"] = (
            [item.strip() for item in row["apis"].split(",")] if row["apis"] else []
        )
    if args.json:
        print(
            json.dumps(
                {"count": len(rows), "constraints": rows}, ensure_ascii=False, indent=2
            )
        )
        return 0 if rows else NOT_FOUND
    print(f"共 {len(rows)} 条约束")
    for row in rows:
        print(
            f"\n[{row['category']}] {row['constraint_key']}  arch={row['arch']}  component={row['component_key']}"
        )
        print(f"  {row['summary']}")
        if row.get("rationale"):
            print(f"  原因：{row['rationale']}")
        if row["apis"]:
            print(f"  影响接口：{', '.join(row['apis'])}")
        print(f"  证据：{row['evidence']}  {row['source_path']}:{row['source_line']}")
    return 0 if rows else NOT_FOUND


def cmd_features(connection, args):
    sql = "SELECT * FROM arch_feature WHERE 1=1"
    params = []
    if args.arch:
        sql += " AND arch = ?"
        params.append(args.arch)
    if args.feature:
        feature_keys = [k.strip() for k in args.feature.split(",") if k.strip()]
        placeholders = ",".join("?" for _ in feature_keys)
        sql += f" AND feature_key IN ({placeholders})"
        params.extend(feature_keys)
    rows = _rows(connection, sql + " ORDER BY feature_key", params)
    if args.json:
        print(
            json.dumps(
                {"count": len(rows), "features": rows}, ensure_ascii=False, indent=2
            )
        )
        return 0 if rows else NOT_FOUND
    print(f"共 {len(rows)} 条特性")
    _render_table(rows, ["arch", "feature_key", "support", "evidence", "source_line"])
    return 0 if rows else NOT_FOUND


def cmd_paths(connection, args):
    sql = "SELECT * FROM v_data_path WHERE 1=1"
    params = []
    if args.arch:
        sql += " AND arch = ?"
        params.append(args.arch)
    if args.src:
        sql += " AND src_key = ?"
        params.append(args.src)
    if args.dst:
        sql += " AND dst_key = ?"
        params.append(args.dst)
    if args.status:
        sql += " AND status = ?"
        params.append(args.status)
    rows = _rows(connection, sql + " ORDER BY src_key, dst_key", params)
    if args.json:
        print(
            json.dumps(
                {"count": len(rows), "paths": rows}, ensure_ascii=False, indent=2
            )
        )
        return 0 if rows else NOT_FOUND
    print(f"共 {len(rows)} 条数据通路")
    _render_table(
        rows,
        ["path_key", "src_key", "dst_key", "status", "via", "pipeline", "evidence"],
    )
    return 0 if rows else NOT_FOUND


def cmd_compare(connection, args):
    """并排比较两个架构的规格、约束与特性。

    只比较两边都登记了同一指标的规格；一边缺失的规格单独列出，
    因为"缺失"本身是有信息量的（可能表示该架构不支持或尚未登记）。
    """
    left, right = args.a, args.b
    known = {row["arch"] for row in _rows(connection, "SELECT arch FROM npu_arch")}
    for name in (left, right):
        if name not in known:
            print(
                f"query.py compare: 未登记的架构 {name!r}，可用：{', '.join(sorted(known))}",
                file=sys.stderr,
            )
            return 2

    metrics_sql = "SELECT metric, name FROM metric"
    metric_names = {
        row["metric"]: row["name"] for row in _rows(connection, metrics_sql)
    }
    if args.metrics:
        wanted = {item.strip() for item in args.metrics.split(",") if item.strip()}
        metric_names = {k: v for k, v in metric_names.items() if k in wanted}

    def collect(arch):
        """按 (组件, 指标, 条件集合) 归组。

        同一指标在不同协议族下可以有不同取值（如 URMA 与 ROCE 的传输上限），
        只按 (组件, 指标) 归组会让多条件规格互相覆盖。
        """
        grouped: dict[tuple, dict] = {}
        for row in _rows(connection, "SELECT * FROM v_spec WHERE arch = ?", (arch,)):
            conditions = tuple(
                item["condition_key"]
                for item in _rows(
                    connection,
                    "SELECT condition_key FROM spec_condition WHERE spec_key = ? ORDER BY condition_key",
                    (row["spec_key"],),
                )
            )
            grouped[(row["component_key"], row["metric"], conditions)] = row
        return grouped

    left_rows, right_rows = collect(left), collect(right)
    shared = sorted(set(left_rows) & set(right_rows))
    only_left = sorted(set(left_rows) - set(right_rows))
    only_right = sorted(set(right_rows) - set(left_rows))
    if args.metrics:
        shared = [k for k in shared if k[1] in wanted]
        only_left = [k for k in only_left if k[1] in wanted]
        only_right = [k for k in only_right if k[1] in wanted]

    differences = []
    same = []
    for key in shared:
        left_row, right_row = left_rows[key], right_rows[key]
        lv = (
            left_row["value_numeric"]
            if left_row["value_numeric"] is not None
            else left_row["value_text"]
        )
        rv = (
            right_row["value_numeric"]
            if right_row["value_numeric"] is not None
            else right_row["value_text"]
        )
        entry = {
            "component": key[0],
            "metric": key[1],
            "conditions": list(key[2]),
            "metric_name": metric_names.get(key[1], key[1]),
            "unit": left_row["unit"] or right_row["unit"],
            left: left_row["value_text"] or lv,
            right: right_row["value_text"] or rv,
            "left_evidence": left_row["evidence"],
            "right_evidence": right_row["evidence"],
        }
        if lv == rv:
            same.append(entry)
        else:
            entry["diff"] = True
            differences.append(entry)

    payload = {
        "a": left,
        "b": right,
        "differences": differences,
        "same": same,
        f"only_{left}": [
            {
                "component": k[0],
                "metric": k[1],
                "conditions": list(k[2]),
                "value": left_rows[k]["value_text"],
            }
            for k in only_left
        ],
        f"only_{right}": [
            {
                "component": k[0],
                "metric": k[1],
                "conditions": list(k[2]),
                "value": right_rows[k]["value_text"],
            }
            for k in only_right
        ],
    }
    if args.diff_only:
        payload.pop("same")
    if args.json:
        print(json.dumps(payload, ensure_ascii=False, indent=2))
        return 0 if (differences or same or only_left or only_right) else NOT_FOUND
    print(f"{left} vs {right}")
    print(f"\n差异（{len(differences)} 项）：")
    for row in differences:
        cond = f" [{', '.join(row['conditions'])}]" if row["conditions"] else ""
        print(
            f"  {row['component']}.{row['metric']}{cond}: "
            f"{row[left]} vs {row[right]} {row['unit']}"
        )
    if not args.diff_only:
        print(f"\n相同（{len(same)} 项）：")
        for row in same:
            cond = f" [{', '.join(row['conditions'])}]" if row["conditions"] else ""
            print(
                f"  {row['component']}.{row['metric']}{cond} = {row[left]} {row['unit']}"
            )
    for label, keys in (
        (f"仅 {left} 登记", only_left),
        (f"仅 {right} 登记", only_right),
    ):
        if keys:
            print(f"\n{label}（{len(keys)} 项）：")
            for key in keys:
                cond = f" [{', '.join(key[2])}]" if key[2] else ""
                print(f"  {key[0]}.{key[1]}{cond}")
    return 0 if (differences or same or only_left or only_right) else NOT_FOUND


def cmd_changes(connection, args):
    sql = "SELECT * FROM v_arch_change WHERE 1=1"
    params = []
    if args.from_arch:
        sql += " AND from_arch = ?"
        params.append(args.from_arch)
    if args.to_arch:
        sql += " AND to_arch = ?"
        params.append(args.to_arch)
    if args.area:
        sql += " AND area = ?"
        params.append(args.area)
    rows = _rows(connection, sql + " ORDER BY from_arch, to_arch, area", params)
    if args.json:
        print(
            json.dumps(
                {"count": len(rows), "changes": rows}, ensure_ascii=False, indent=2
            )
        )
        return 0 if rows else NOT_FOUND
    print(f"共 {len(rows)} 条架构变更")
    for row in rows:
        print(
            f"\n[{row['area']}] {row['change_key']}  {row['from_arch']} -> {row['to_arch']}  impact={row['impact']}"
        )
        print(f"  {row['summary']}")
        print(f"  证据：{row['evidence']}  {row['source_path']}:{row['source_line']}")
    return 0 if rows else NOT_FOUND


def cmd_conflicts(connection, args):
    sql = "SELECT * FROM v_doc_conflict WHERE 1=1"
    params = []
    if args.arch:
        sql += " AND arch = ?"
        params.append(args.arch)
    if args.topic:
        sql += " AND topic LIKE ?"
        params.append(f"%{args.topic}%")
    rows = _rows(connection, sql + " ORDER BY arch, topic", params)
    if args.json:
        print(
            json.dumps(
                {"count": len(rows), "conflicts": rows}, ensure_ascii=False, indent=2
            )
        )
        return 0 if rows else NOT_FOUND
    print(f"共 {len(rows)} 条文档分歧")
    for row in rows:
        print(
            f"\n{row['conflict_key']}  arch={row['arch']}  topic={row['topic']}  采信={row['resolution']}"
        )
        print(f"  A：{row['statement_a']}  ({row['source_path_a']})")
        print(f"  B：{row['statement_b']}  ({row['source_path_b']})")
        if row.get("rationale"):
            print(f"  理由：{row['rationale']}")
    return 0 if rows else NOT_FOUND


def cmd_search(connection, args):
    pattern = f"%{args.query}%"
    sql = """
        SELECT 'spec' AS kind, spec_key AS key, arch, value_text AS detail, source_line
          FROM v_spec WHERE spec_key LIKE ? OR metric LIKE ? OR component LIKE ? OR value_text LIKE ? OR notes LIKE ?
        UNION ALL
        SELECT 'constraint', constraint_key, arch, summary, source_line
          FROM v_constraint
         WHERE constraint_key LIKE ? OR summary LIKE ? OR rationale LIKE ?
            OR component_key LIKE ?
        UNION ALL
        SELECT 'feature', feature_key, arch, support, source_line
          FROM arch_feature WHERE feature_key LIKE ? OR notes LIKE ?
        UNION ALL
        SELECT 'path', path_key, arch, status || ' ' || src_key || ' -> ' || dst_key, source_line
          FROM data_path WHERE path_key LIKE ? OR src_key LIKE ? OR dst_key LIKE ?
            OR pipeline LIKE ? OR notes LIKE ?
        UNION ALL
        SELECT 'change', change_key, from_arch, summary, source_line
          FROM arch_change WHERE change_key LIKE ? OR area LIKE ? OR summary LIKE ?
            OR notes LIKE ?
        UNION ALL
        SELECT 'conflict', conflict_key, arch, statement_a || ' vs ' || statement_b, NULL
          FROM doc_conflict WHERE conflict_key LIKE ? OR topic LIKE ?
            OR statement_a LIKE ? OR statement_b LIKE ? OR rationale LIKE ?
        ORDER BY kind, key
    """
    params = [pattern] * 25
    rows = _rows(connection, sql, params)
    if args.json:
        print(
            json.dumps(
                {"query": args.query, "count": len(rows), "results": rows},
                ensure_ascii=False,
                indent=2,
            )
        )
        return 0 if rows else NOT_FOUND
    print(f"“{args.query}” 命中 {len(rows)} 条")
    _render_table(rows, ["kind", "key", "arch", "detail"])
    return 0 if rows else NOT_FOUND


def cmd_evidence(connection, args):
    kind = args.kind
    key = args.key
    if kind == "auto":
        candidates = _rows(
            connection,
            "SELECT spec_key AS key FROM spec_value WHERE spec_key = ?",
            (key,),
        )
        if candidates:
            kind = "spec"
        else:
            candidates = _rows(
                connection,
                "SELECT constraint_key AS key FROM hardware_constraint WHERE constraint_key = ?",
                (key,),
            )
            kind = "constraint" if candidates else None
    if kind == "spec":
        rows = _rows(connection, "SELECT * FROM v_spec WHERE spec_key = ?", (key,))
        related = _rows(
            connection,
            "SELECT condition_key FROM spec_condition WHERE spec_key = ?",
            (key,),
        )
    elif kind == "constraint":
        rows = _rows(
            connection, "SELECT * FROM v_constraint WHERE constraint_key = ?", (key,)
        )
        related = _rows(
            connection,
            "SELECT override_id FROM constraint_api WHERE constraint_key = ?",
            (key,),
        )
    else:
        rows, related = [], []
    if args.json:
        print(
            json.dumps(
                {"key": key, "kind": kind, "facts": rows, "related": related},
                ensure_ascii=False,
                indent=2,
            )
        )
        return 0 if rows else NOT_FOUND
    if not rows:
        print(
            f"未找到：{key}（可用 spec_key 或 constraint_key；--kind 可指定 spec / constraint）"
        )
        return NOT_FOUND
    for row in rows:
        for name, value in row.items():
            if value is not None:
                print(f"{name}: {value}")
        print(f"related: {related}")
    return 0


def cmd_dictionary(connection, args):
    table = args.table
    if table:
        rows = _rows(
            connection,
            "SELECT * FROM data_dictionary WHERE table_name = ? ORDER BY ordinal",
            (table,),
        )
    else:
        rows = _rows(
            connection,
            "SELECT table_name, column_name, ordinal, comment FROM data_dictionary WHERE column_name = '' ORDER BY table_name",
        )
    if args.json:
        print(
            json.dumps(
                {"count": len(rows), "dictionary": rows}, ensure_ascii=False, indent=2
            )
        )
        return 0 if rows else NOT_FOUND
    for row in rows:
        if row["column_name"]:
            print(f"  {row['column_name']}: {row['comment']}")
        else:
            print(f"\n{row['table_name']}: {row['comment']}")
    return 0 if rows else NOT_FOUND


def _normalize_quote(text: str) -> str:
    """压缩空白并去掉注释装饰符，用于原文与摘录的宽松比较。"""
    return " ".join(text.replace("*", "").split())


def _locate_quote(lines, normalized_quote: str):
    """在全文中定位摘录，返回所在行号（1 起）；找不到返回 None。

    原文可能被折行，所以用滑动的行窗口匹配；多处匹配时返回第一处，
    行号只用于展示，事实内容靠摘录本身保证。
    """
    if not normalized_quote:
        return None
    if normalized_quote not in _normalize_quote(" ".join(lines)):
        return None
    window = []
    start = 0
    for raw in lines:
        window.append(raw)
        while (
            window
            and normalized_quote not in _normalize_quote(" ".join(window))
            and len(window) > 24
        ):
            window.pop(0)
            start += 1
        if normalized_quote in _normalize_quote(" ".join(window)):
            while len(window) > 1 and normalized_quote in _normalize_quote(
                " ".join(window[1:])
            ):
                window.pop(0)
                start += 1
            return start + 1
    return None


def cmd_sources(connection, args):
    """列出来源清单；给出 --verify-root 时对照本地原文复核行号与摘录。"""
    sql = """SELECT source_key, title, doc_kind, repo, path, commit_hash, notes,
                       (SELECT COUNT(*) FROM spec_value s WHERE s.source_key = d.source_key)
                     + (SELECT COUNT(*) FROM hardware_constraint k WHERE k.source_key = d.source_key)
                     + (SELECT COUNT(*) FROM arch_feature f WHERE f.source_key = d.source_key)
                     + (SELECT COUNT(*) FROM data_path p WHERE p.source_key = d.source_key)
                     + (SELECT COUNT(*) FROM arch_change c WHERE c.source_key = d.source_key) AS facts
                  FROM source_document d"""
    params = []
    if args.key:
        sql += " WHERE source_key = ?"
        params.append(args.key)
    rows = _rows(connection, sql + " ORDER BY source_key", params)

    verified = 0
    if args.verify_root:
        for row in rows:
            local = Path(args.verify_root) / row["path"]
            row["local_path"] = str(local)
            row["local_exists"] = local.is_file()
            if not local.is_file():
                row["verify"] = "missing"
                continue
            try:
                lines = local.read_text(encoding="utf-8", errors="replace").splitlines()
            except OSError as error:
                row["verify"] = f"error: {error}"
                continue
            # 以原文摘录为主锚点复核：摘录能定位到，事实就仍然成立。
            # 行号只是加速定位的提示，源码改动导致行号漂移时按摘录重新定位，
            # 不因为行号变化判定事实失效。
            facts = _rows(
                connection,
                "SELECT source_line, source_quote FROM spec_value WHERE source_key = ? UNION ALL "
                "SELECT source_line, source_quote FROM hardware_constraint WHERE source_key = ?",
                (row["source_key"], row["source_key"]),
            )
            problems = []
            relocated = 0
            for fact in facts:
                line = fact["source_line"]
                quote = fact["source_quote"]
                if not quote:
                    # 存在性声明（如某架构支持某 opcode）没有可摘录的原句，
                    # 行号是唯一锚点：只要求行号在范围内且该行有内容。
                    if (
                        line is None
                        or not (1 <= line <= len(lines))
                        or not lines[line - 1].strip()
                    ):
                        problems.append(f"line {line} has no content")
                    continue
                normalized_quote = _normalize_quote(quote)
                found = None
                if line is not None and 1 <= line <= len(lines):
                    window = " ".join(lines[max(0, line - 2) : line + 5])
                    if normalized_quote in _normalize_quote(window):
                        found = line
                if found is None:
                    found = _locate_quote(lines, normalized_quote)
                    if found is not None:
                        relocated += 1
                if found is None:
                    problems.append(f"quote not found: {quote[:60]}")
            row["verify"] = "ok" if not problems else "; ".join(problems[:3])
            row["relocated"] = relocated
            if not problems:
                verified += 1

    if args.verify_root:
        failed = [row for row in rows if row.get("verify") not in ("ok", None)]
    else:
        failed = []

    if args.json:
        print(
            json.dumps(
                {
                    "count": len(rows),
                    "verified": verified,
                    "failed": len(failed),
                    "relocated": sum(row.get("relocated", 0) for row in rows),
                    "sources": rows,
                },
                ensure_ascii=False,
                indent=2,
            )
        )
        if failed:
            return 1
        return 0 if rows else NOT_FOUND

    if failed:
        print(
            f"query.py: {len(failed)} 份来源与登记的原文不一致，"
            "请以来源清单登记的版本为准更新行号与摘录。",
            file=sys.stderr,
        )
        for row in failed:
            print(
                f"  {row['source_key']}  {row['path']}  verify={row['verify']}",
                file=sys.stderr,
            )
        return 1
    print(
        f"共 {len(rows)} 个来源"
        + (f"，本地复核通过 {verified}/{len(rows)}" if args.verify_root else "")
    )
    for row in rows:
        line = f"  {row['source_key']}  [{row['doc_kind']}]  {row['path']}  facts={row['facts']}"
        if "verify" in row:
            line += f"  verify={row['verify']}"
        print(line)
        if row.get("title"):
            print(f"      {row['title']}")
    return 0 if rows else NOT_FOUND


def cmd_sql(connection, args):
    statement = args.statement.strip()
    if not statement.lower().startswith("select"):
        raise SystemExit("query.py sql: 只允许 SELECT / WITH 查询")
    cursor = connection.execute(statement)
    names = [description[0] for description in cursor.description]
    rows = [dict(zip(names, row)) for row in cursor.fetchall()]
    if args.json:
        print(
            json.dumps({"count": len(rows), "rows": rows}, ensure_ascii=False, indent=2)
        )
    else:
        _render_table(rows, names)
    return 0 if rows else NOT_FOUND


def cmd_check(connection, args):
    names, failures = build_db.check(
        args.database or build_db.default_output()[0],
        build_db.MODULE_ROOT / "checks.sql",
    )
    payload = {
        "checks": len(names),
        "failures": [
            {
                "name": name,
                "count": len(rows),
                "examples": [row[-1] for row in rows[:5]],
            }
            for name, rows in failures
        ],
    }
    passed = not failures
    if args.json:
        print(json.dumps({**payload, "passed": passed}, ensure_ascii=False, indent=2))
    else:
        print(f"共 {len(names)} 项校验，{len(failures)} 项未通过")
        for item in payload["failures"]:
            print(f"  ✗ {item['name']}：{item['count']} 行，例如 {item['examples']}")
    return 0 if passed else 1


def cmd_build(connection, args):
    output, summary = build_db.ensure_database(args.output, force=args.force)
    if args.json:
        print(
            json.dumps(
                {"database": str(output), **summary}, ensure_ascii=False, indent=2
            )
        )
    else:
        state = "数据未变，沿用已有数据库" if summary["reused"] else "构建完成"
        print(f"{state}：{output}")
        print(
            f"数据指纹 {summary['data_version']}，共 {sum(summary['row_counts'].values())} 行，{len(summary['row_counts'])} 张表"
        )
    return 0


def _open(args):
    if args.database:
        # 显式指定数据库时直接只读打开：路径可能是用户自建或另外维护的库，
        # 不应按当前模块的数据指纹重建覆盖。
        database = Path(args.database)
        if not database.is_file():
            raise build_db.LoadError(f"数据库不存在：{database}")
    else:
        database, _ = build_db.default_output()
        build_db.ensure_database(database)
    return build_db.connect_readonly(database)


def build_parser():
    parser = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter
    )
    sub = parser.add_subparsers(dest="command", required=True)

    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--database", help="数据库路径；省略时按数据指纹定位用户缓存")
    common.add_argument("--json", action="store_true", help="输出 JSON")

    sub.add_parser("discover", parents=[common], help="总览：架构、覆盖率、组件、指标")

    specs = sub.add_parser("specs", parents=[common], help="按架构/组件/指标查规格")
    specs.add_argument("--arch")
    specs.add_argument("--component")
    specs.add_argument(
        "--metric", "--metrics", dest="metric", help="指标编码，逗号分隔可指定多个"
    )
    specs.add_argument("--evidence")
    specs.add_argument("--query")

    constraints = sub.add_parser(
        "constraints", parents=[common], help="查约束及受影响接口"
    )
    constraints.add_argument("--arch")
    constraints.add_argument("--component")
    constraints.add_argument("--category")
    constraints.add_argument("--api")

    features = sub.add_parser("features", parents=[common], help="查特性支持")
    features.add_argument("--arch")
    features.add_argument(
        "--feature", "--features", dest="feature", help="特性编码，逗号分隔可指定多个"
    )

    paths = sub.add_parser("paths", parents=[common], help="查存储单元之间的数据通路")
    paths.add_argument("--arch")
    paths.add_argument("--src")
    paths.add_argument("--dst")
    paths.add_argument("--status", choices=["direct", "via", "unsupported"])

    changes = sub.add_parser("changes", parents=[common], help="查跨架构迁移变更")
    changes.add_argument("--from", dest="from_arch")
    changes.add_argument("--to", dest="to_arch")
    changes.add_argument("--area")

    conflicts = sub.add_parser(
        "conflicts", parents=[common], help="查文档之间的分歧登记"
    )
    conflicts.add_argument("--arch")
    conflicts.add_argument("--topic")

    compare = sub.add_parser("compare", parents=[common], help="并排比较两个架构的规格")
    compare.add_argument("--a", required=True, help="架构号，如 3510")
    compare.add_argument("--b", required=True, help="架构号，如 2201")
    compare.add_argument("--metrics", help="只比较这些指标，逗号分隔")
    compare.add_argument(
        "--diff-only", action="store_true", help="只输出不一致或只有一边有的规格"
    )

    search = sub.add_parser("search", parents=[common], help="全文检索")
    search.add_argument("--query", required=True)

    evidence = sub.add_parser("evidence", parents=[common], help="查看一条事实的出处")
    evidence.add_argument("--key", required=True)
    evidence.add_argument(
        "--kind", choices=["auto", "spec", "constraint"], default="auto"
    )

    dictionary = sub.add_parser("dictionary", parents=[common], help="数据字典")
    dictionary.add_argument("--table")

    sources = sub.add_parser(
        "sources", parents=[common], help="来源清单；可对照本地原文复核"
    )
    sources.add_argument("--key", help="只看这个来源")
    sources.add_argument(
        "--verify-root", help="本地仓库根目录，用于逐条核对行号与原文摘录"
    )

    sql = sub.add_parser("sql", parents=[common], help="只读 SQL")
    sql.add_argument("statement")

    sub.add_parser("check", parents=[common], help="重跑全部校验")
    build = sub.add_parser("build", parents=[common], help="强制重建数据库")
    build.add_argument("--output")
    build.add_argument("--force", action="store_true")

    return parser


def main(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)
    handlers = {
        "discover": cmd_discover,
        "specs": cmd_specs,
        "constraints": cmd_constraints,
        "features": cmd_features,
        "compare": cmd_compare,
        "paths": cmd_paths,
        "changes": cmd_changes,
        "conflicts": cmd_conflicts,
        "search": cmd_search,
        "evidence": cmd_evidence,
        "dictionary": cmd_dictionary,
        "sources": cmd_sources,
        "sql": cmd_sql,
        "check": cmd_check,
        "build": cmd_build,
    }
    if args.command == "build":
        return handlers[args.command](None, args)
    try:
        connection = _open(args)
    except (build_db.LoadError, sqlite3.Error, OSError) as error:
        print(f"query.py: {error}", file=sys.stderr)
        return 1
    try:
        return handlers[args.command](connection, args)
    finally:
        connection.close()


if __name__ == "__main__":
    sys.exit(main())
