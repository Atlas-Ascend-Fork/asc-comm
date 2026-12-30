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
"""事实库构建与查询测试。"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

HARDWARE_DIR = Path(__file__).resolve().parents[1]


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(HARDWARE_DIR)
sys.path.insert(0, str(HARDWARE_DIR))

import build_db  # noqa: E402
import query  # noqa: E402


class BuildTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.db = Path(self.tmp.name) / "hardware.sqlite3"
        self.summary = build_db.build(
            HARDWARE_DIR / "schema.sql",
            HARDWARE_DIR / "data",
            self.db,
            HARDWARE_DIR / "checks.sql",
        )

    def tearDown(self):
        self.tmp.cleanup()

    def test_build_counts_and_fingerprint(self):
        counts = self.summary["row_counts"]
        self.assertEqual(counts["npu_arch"], 2)
        self.assertEqual(counts["spec_value"], 52)
        self.assertEqual(counts["hardware_constraint"], 32)
        self.assertEqual(counts["arch_feature"], 13)
        # 三个领域已从源码登记首批事实
        self.assertEqual(counts["data_path"], 3)
        self.assertEqual(counts["arch_change"], 1)
        self.assertEqual(counts["doc_conflict"], 2)
        self.assertEqual(len(self.summary["data_version"]), 16)

    def test_second_build_reuses_database(self):
        again = build_db.build(
            HARDWARE_DIR / "schema.sql",
            HARDWARE_DIR / "data",
            self.db,
            HARDWARE_DIR / "checks.sql",
        )
        self.assertTrue(again["reused"])

    def test_checks_pass(self):
        names, failures = build_db.check(self.db, HARDWARE_DIR / "checks.sql")
        self.assertGreaterEqual(len(names), 5)
        self.assertEqual(failures, [])

    def test_rollback_on_check_failure(self):
        # 把一个不存在的 override_id 写进关联表，构建必须失败。
        data_dir = Path(self.tmp.name) / "data"
        data_dir.mkdir()
        for path in (HARDWARE_DIR / "data").glob("*/*.csv"):
            target = data_dir / path.parent.name / path.name
            target.parent.mkdir(exist_ok=True)
            target.write_bytes(path.read_bytes())
        target = data_dir / "constraint" / "constraint_api.csv"
        target.write_text(
            "constraint_key,override_id\nsimt-doorbell-16-lanes,wq.simt.gone\n",
            encoding="utf-8",
        )
        out = Path(self.tmp.name) / "bad.sqlite3"
        with self.assertRaises(build_db.LoadError):
            build_db.build(
                HARDWARE_DIR / "schema.sql", data_dir, out, HARDWARE_DIR / "checks.sql"
            )
        self.assertFalse(out.exists())

    def test_unreferenced_source_is_rejected(self):
        # A source document that no fact cites cannot be traced to anything.
        data_dir = Path(self.tmp.name) / "data"
        data_dir.mkdir()
        for path in (HARDWARE_DIR / "data").glob("*/*.csv"):
            target = data_dir / path.parent.name / path.name
            target.parent.mkdir(exist_ok=True)
            target.write_bytes(path.read_bytes())
        extra = data_dir / "provenance" / "source_document.csv"
        extra.write_text(
            extra.read_text(encoding="utf-8")
            + "orphan-source,无引用来源,api-doc,asc-comm,include/x.h,, 空来源\n",
            encoding="utf-8",
        )
        out = Path(self.tmp.name) / "orphan.sqlite3"
        with self.assertRaises(build_db.LoadError):
            build_db.build(
                HARDWARE_DIR / "schema.sql", data_dir, out, HARDWARE_DIR / "checks.sql"
            )

    def test_data_dictionary_covers_every_column(self):
        connection = build_db.connect_readonly(self.db)
        try:
            for table in ("spec_value", "hardware_constraint", "arch_feature"):
                columns = [
                    row[1] for row in connection.execute(f"PRAGMA table_info({table})")
                ]
                documented = {
                    row[0]
                    for row in connection.execute(
                        "SELECT column_name FROM data_dictionary WHERE table_name = ? AND column_name <> ''",
                        (table,),
                    )
                }
                self.assertEqual(set(columns), documented)
        finally:
            connection.close()


class QueryTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.db = Path(cls.tmp.name) / "hardware.sqlite3"
        build_db.build(
            HARDWARE_DIR / "schema.sql",
            HARDWARE_DIR / "data",
            cls.db,
            HARDWARE_DIR / "checks.sql",
        )

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_query(self, *argv):
        argv = list(argv) + ["--database", str(self.db), "--json"]
        import contextlib
        import io

        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                code = query.main(argv)
        payload = json.loads(buffer.getvalue())
        payload["_stderr"] = stderr.getvalue()
        return code, payload

    def test_specs_filter_by_component(self):
        code, payload = self.run_query("specs", "--component", "WQE")
        self.assertEqual(code, 0)
        self.assertEqual(
            {row["spec_key"] for row in payload["specs"]},
            {
                "3510-sqe-size",
                "3510-simt-inline-cfg",
                "3510-simt-max-wqe-bytes",
            },
        )

    def test_specs_support_wildcard_filters(self):
        code, payload = self.run_query("specs", "--metric", "*depth*")
        self.assertEqual(code, 0)
        self.assertEqual(
            {row["spec_key"] for row in payload["specs"]},
            {"3510-cq-depth-runtime", "3510-sq-depth-runtime"},
        )
        code, payload = self.run_query("specs", "--component", "WQ*")
        self.assertEqual(code, 0)
        self.assertEqual(len(payload["specs"]), 5)

    def test_constraints_by_api(self):
        code, payload = self.run_query("constraints", "--api", "wq.simt.ring_doorbell")
        self.assertEqual(code, 0)
        keys = {row["constraint_key"] for row in payload["constraints"]}
        self.assertIn("simt-doorbell-16-lanes", keys)
        for row in payload["constraints"]:
            self.assertIn("wq.simt.ring_doorbell", row["apis"])

    def test_evidence_reports_source_location(self):
        code, payload = self.run_query("evidence", "--key", "3510-wqebb-size")
        self.assertEqual(code, 0)
        fact = payload["facts"][0]
        self.assertEqual(
            fact["source_path"], "src/aicore/asccomm/common/asccomm_inner_def.h"
        )
        self.assertEqual(fact["source_line"], 89)
        self.assertIn("ASCCOMM_URMA_WQE_BB_SIZE", fact["source_quote"])

    def test_search_returns_not_found(self):
        code, payload = self.run_query("search", "--query", "no-such-fact")
        self.assertEqual(code, query.NOT_FOUND)
        self.assertEqual(payload["count"], 0)

    def test_discover_lists_coverage(self):
        code, payload = self.run_query("discover")
        self.assertEqual(code, 0)
        kinds = {(row["kind"], row["arch"]) for row in payload["coverage"]}
        self.assertIn(("spec", "3510"), kinds)

    def test_sql_rejects_non_select(self):
        import contextlib
        import io

        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            with self.assertRaises(SystemExit):
                query.main(
                    ["sql", "DELETE FROM spec_value", "--database", str(self.db)]
                )
        connection = build_db.connect_readonly(self.db)
        try:
            self.assertEqual(
                connection.execute("SELECT COUNT(*) FROM spec_value").fetchone()[0], 52
            )
        finally:
            connection.close()

    def test_sources_verify_against_local_checkout(self):
        """每条已登记事实的行号与摘录都能在本地源码里复核。

        这是事实库最关键的正确性保证：数值对不对可以靠 review，但出处对不对必须靠机器。
        源码改动导致行号漂移或摘录失配时，本用例必须失败。
        """
        repo_root = ROOT
        code, payload = self.run_query("sources", "--verify-root", str(repo_root))
        self.assertEqual(code, 0, payload)
        problems = {
            row["source_key"]: row["verify"]
            for row in payload["sources"]
            if row["verify"] != "ok"
        }
        self.assertEqual(problems, {}, f"来源复核失败：{problems}")

    def test_sources_reports_missing_checkout(self):
        """--verify-root 指向不存在的目录时报告 missing，不抛异常。"""
        import tempfile

        with tempfile.TemporaryDirectory() as tmp:
            code, payload = self.run_query("sources", "--verify-root", tmp)
        self.assertEqual(code, 1)
        self.assertTrue(all(row["verify"] == "missing" for row in payload["sources"]))

    def test_sources_tolerate_line_drift(self):
        """行号漂移不等于事实失效。

        source_quote 是事实的主锚点，source_line 只是加速定位的提示。源码在事实
        上方插入几行后行号会变，但只要摘录还能在全文找到，事实就仍然成立。
        """
        original = query._rows

        def drifted(connection, sql, params=()):
            rows = original(connection, sql, params)
            if rows and isinstance(rows[0], dict) and "source_quote" in rows[0]:
                for row in rows:
                    if row.get("source_quote"):
                        row["source_line"] = 1
            return rows

        query._rows = drifted
        try:
            code, payload = self.run_query("sources", "--verify-root", str(ROOT))
        finally:
            query._rows = original

        self.assertEqual(code, 0, payload)
        self.assertEqual(payload["failed"], 0)
        self.assertGreater(payload["relocated"], 0)

    def test_sources_quote_mismatch_fails_the_command(self):
        """行号漂移或摘录失配必须让命令失败，不能只把问题写进输出。

        providers check 依据退出码判定来源复核结果；只打印不报错会让失效的出处
        在 CI 里被当成成功。
        """

        original = query._rows

        def drifted(connection, sql, params=()):
            rows = original(connection, sql, params)
            if rows and isinstance(rows[0], dict) and "source_quote" in rows[0]:
                for row in rows:
                    row["source_quote"] = "THIS QUOTE DOES NOT EXIST"
            return rows

        query._rows = drifted
        try:
            code, payload = self.run_query("sources", "--verify-root", str(ROOT))
        finally:
            query._rows = original

        self.assertEqual(code, 1)
        self.assertGreater(payload["failed"], 0)

        # 文本模式必须保留逐条来源明细，便于直接定位需要更新的行号与摘录。
        import contextlib
        import io

        query._rows = drifted
        try:
            buffer = io.StringIO()
            errors = io.StringIO()
            with contextlib.redirect_stdout(buffer), contextlib.redirect_stderr(errors):
                text_code = query.main(
                    ["sources", "--verify-root", str(ROOT), "--database", str(self.db)]
                )
        finally:
            query._rows = original

        self.assertEqual(text_code, 1)
        failed_keys = {
            row["source_key"]
            for row in payload["sources"]
            if row.get("verify") not in ("ok", None)
        }
        output = errors.getvalue()
        self.assertIn("quote not found", output)
        for key in failed_keys:
            self.assertIn(key, output)


if __name__ == "__main__":
    unittest.main()
