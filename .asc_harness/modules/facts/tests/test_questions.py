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
"""Question-level evaluation for the hardware fact base.

Each question in questions.json declares a natural-language question, a query
command, the exact SQL used to answer it, and the rows both must return. This
goes one step beyond retrieval recall: it asserts that the values a user would
read are the values the sources actually state.

    python3 -m unittest discover -s .asc_harness/modules/facts/tests
"""

from __future__ import annotations

import json
import sys
import tempfile
import unittest
from pathlib import Path

HARDWARE_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HARDWARE_DIR))

import build_db  # noqa: E402
import query  # noqa: E402

QUESTIONS = json.loads(
    (Path(__file__).resolve().parent / "questions.json").read_text(encoding="utf-8")
)


def _equal(actual, expected) -> bool:
    if (
        isinstance(expected, (int, float))
        and not isinstance(expected, bool)
        and isinstance(actual, (int, float))
    ):
        return float(actual) == float(expected)
    return actual == expected


def _contains_row(rows, expected) -> bool:
    return any(
        all(_equal(row.get(key), value) for key, value in expected.items())
        for row in rows
    )


class QuestionBank(unittest.TestCase):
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
        import contextlib
        import io

        argv = list(argv) + ["--database", str(self.db), "--json"]
        buffer = io.StringIO()
        with contextlib.redirect_stdout(buffer):
            code = query.main(argv)
        return code, json.loads(buffer.getvalue())

    def test_question_ids_are_unique(self):
        ids = [q["id"] for q in QUESTIONS]
        self.assertEqual(len(ids), len(set(ids)))

    def test_sql_answers_match_expectations(self):
        connection = build_db.connect_readonly(self.db)
        try:
            for question in QUESTIONS:
                with self.subTest(question=question["id"]):
                    cursor = connection.execute(question["sql"])
                    names = [d[0] for d in cursor.description]
                    self.assertEqual(names, question["expect_sql"]["columns"])
                    rows = [list(row) for row in cursor.fetchall()]
                    expected = question["expect_sql"]["rows"]
                    if question["expect_sql"].get("ordered"):
                        self.assertEqual(len(rows), len(expected))
                        for actual_row, expected_row in zip(rows, expected):
                            self.assertEqual(len(actual_row), len(expected_row))
                            for actual, want in zip(actual_row, expected_row):
                                self.assertTrue(
                                    _equal(actual, want), f"{actual!r} != {want!r}"
                                )
                    else:
                        self.assertEqual(
                            sorted(rows, key=repr),
                            sorted(expected, key=repr),
                            f"{question['id']} {question['question']}\n实际：{rows}\n预期：{expected}",
                        )
        finally:
            connection.close()

    def test_commands_match_expectations(self):
        for question in QUESTIONS:
            with self.subTest(question=question["id"]):
                code, payload = self.run_query(*question["command"])
                if question["expect_command"].get("exit_code") == 3:
                    self.assertEqual(
                        code, 3, f"{question['id']} 应报告未命中，实际退出码 {code}"
                    )
                    continue
                self.assertEqual(code, 0, f"{question['id']} 退出码 {code}：{payload}")
                expect = question["expect_command"]
                rows = self._rows_of(payload, expect["table"])
                for key, value in expect.items():
                    if key.startswith("only_") and key.endswith("_contains"):
                        side = key[len("only_") : -len("_contains")]
                        entries = payload.get(f"only_{side}", [])
                        self.assertTrue(
                            any(value in str(entry) for entry in entries),
                            f"{question['id']} only_{side} 里找不到 {value}，实际：{entries}",
                        )
                if "count" in expect:
                    self.assertEqual(
                        len(rows),
                        expect["count"],
                        f"{question['id']} 返回 {len(rows)} 行，预期 {expect['count']}",
                    )
                for expected in expect.get("rows", []):
                    self.assertTrue(
                        _contains_row(rows, expected),
                        f"{question['id']} 找不到 {expected}，实际：{rows}",
                    )

    def test_every_question_has_provenance_and_a_note(self):
        for question in QUESTIONS:
            with self.subTest(question=question["id"]):
                self.assertTrue(question["note"].strip())
                self.assertIn("FROM", question["sql"].upper())

    @staticmethod
    def _rows_of(payload, table):
        """Map the JSON payload of a query command onto a list of row dicts."""
        if table == "specs":
            return payload["specs"]
        if table == "constraints":
            return payload["constraints"]
        if table == "features":
            return payload["features"]
        if table == "evidence":
            return payload["facts"]
        if table == "search":
            return payload["results"]
        if table == "paths":
            return payload["paths"]
        if table == "changes":
            return payload["changes"]
        if table == "conflicts":
            return payload["conflicts"]
        if table == "discover_coverage":
            return payload["coverage"]
        if table == "compare":
            return payload["differences"]
        raise AssertionError(f"unknown result table: {table}")


if __name__ == "__main__":
    unittest.main()
