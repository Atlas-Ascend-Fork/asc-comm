# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------
"""End-to-end tests for the decision-scoped retrieval audit chain."""

from __future__ import annotations

import hashlib
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
SCRIPTS = HERE.parent / "scripts"


def _repo_root(marker: Path) -> Path:
    """从 marker 向上找到含 include/ 与 .asc_harness/ 的 asc-comm 仓根。"""
    for candidate in marker.resolve().parents:
        if (candidate / "include").is_dir() and (candidate / ".asc_harness").is_dir():
            return candidate
    raise RuntimeError(f"无法定位 asc-comm 仓根: {marker}")


ROOT = _repo_root(SCRIPTS)
KNOWLEDGE = SCRIPTS / "knowledge.py"
STATE = SCRIPTS / "retrieval_state.py"
OUTCOME = SCRIPTS / "retrieval_outcome.py"


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, *args], capture_output=True, text=True, cwd=ROOT
    )


class RetrievalAuditTests(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="asccomm-audit-"))
        self.receipt = self.tmp / "r1.json"
        result = run(
            str(KNOWLEDGE),
            "search",
            "--query",
            "drain",
            "--decision",
            "d1",
            "--k",
            "3",
            "--receipt",
            str(self.receipt),
            "--json",
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        receipt = json.loads(self.receipt.read_text(encoding="utf-8"))
        hit = receipt["result"]["hits"][0]
        self.state = self.tmp / "state.json"
        self.state.write_text(
            json.dumps(
                {
                    "schema_version": "asccomm-retrieval-state.v1",
                    "target": {"entity": "jetty_drain", "platforms": ["3510"]},
                    "decisions": [
                        {
                            "id": "d1",
                            "question": "What does drain do?",
                            "status": "covered",
                            "receipts": [str(self.receipt)],
                            "evidence": [
                                {
                                    "path": hit["path"],
                                    "card_sha256": hit["card_sha256"],
                                }
                            ],
                        }
                    ],
                },
                indent=2,
            ),
            encoding="utf-8",
        )

    def test_ready_chain(self) -> None:
        ready = self.tmp / "ready.json"
        result = run(
            str(STATE),
            str(self.state),
            "--require-ready",
            "--receipt",
            str(ready),
        )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        payload = json.loads(result.stdout)
        self.assertTrue(payload["ready"])
        self.assertEqual(payload["decision_statuses"], {"d1": "covered"})
        self.assertEqual(
            payload["receipt_sha256s"][str(self.receipt)], sha256(self.receipt)
        )

    def test_tampered_receipt_is_rejected(self) -> None:
        tampered = self.tmp / "r1-tampered.json"
        receipt = json.loads(self.receipt.read_text(encoding="utf-8"))
        receipt["result"]["count"] = 999
        tampered.write_text(json.dumps(receipt), encoding="utf-8")
        state = json.loads(self.state.read_text(encoding="utf-8"))
        state["decisions"][0]["receipts"] = [str(tampered)]
        target = self.tmp / "state-tampered.json"
        target.write_text(json.dumps(state), encoding="utf-8")
        result = run(str(STATE), str(target))
        self.assertEqual(result.returncode, 1)
        codes = {item["code"] for item in json.loads(result.stdout)["errors"]}
        self.assertIn("receipt.replay", codes)

    def test_missing_evidence_is_rejected(self) -> None:
        state = json.loads(self.state.read_text(encoding="utf-8"))
        state["decisions"][0]["evidence"] = []
        target = self.tmp / "state-noevidence.json"
        target.write_text(json.dumps(state), encoding="utf-8")
        result = run(str(STATE), str(target))
        self.assertEqual(result.returncode, 1)
        codes = {item["code"] for item in json.loads(result.stdout)["errors"]}
        self.assertIn("evidence.required", codes)

    def test_outcome_chain(self) -> None:
        ready = self.tmp / "ready.json"
        run(str(STATE), str(self.state), "--require-ready", "--receipt", str(ready))
        artifact = self.tmp / "artifact.txt"
        artifact.write_text("observed drain behavior\n", encoding="utf-8")
        manifest = self.tmp / "manifest.json"
        manifest.write_text(
            json.dumps(
                {
                    "schema_version": "asccomm-retrieval-outcome.v1",
                    "state": str(self.state),
                    "state_sha256": sha256(self.state),
                    "ready_receipt": str(ready),
                    "ready_receipt_sha256": sha256(ready),
                    "events": [
                        {
                            "decision": "d1",
                            "outcome": "verified",
                            "summary": "drain polls CQ until expected head",
                            "observed": ["CQ head reached expected value"],
                            "artifacts": [
                                {"path": str(artifact), "sha256": sha256(artifact)}
                            ],
                        }
                    ],
                },
                indent=2,
            ),
            encoding="utf-8",
        )
        outcome = self.tmp / "outcome.json"
        result = run(
            str(OUTCOME),
            str(manifest),
            "--require-complete",
            "--receipt",
            str(outcome),
        )
        self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
        payload = json.loads(result.stdout)
        self.assertTrue(payload["complete"])
        self.assertEqual(payload["outcomes"], {"d1": "verified"})

    def test_tampered_artifact_is_rejected(self) -> None:
        ready = self.tmp / "ready.json"
        run(str(STATE), str(self.state), "--require-ready", "--receipt", str(ready))
        artifact = self.tmp / "artifact.txt"
        artifact.write_text("observed\n", encoding="utf-8")
        manifest = self.tmp / "manifest-bad.json"
        manifest.write_text(
            json.dumps(
                {
                    "schema_version": "asccomm-retrieval-outcome.v1",
                    "state": str(self.state),
                    "state_sha256": sha256(self.state),
                    "ready_receipt": str(ready),
                    "ready_receipt_sha256": sha256(ready),
                    "events": [
                        {
                            "decision": "d1",
                            "outcome": "verified",
                            "summary": "observed",
                            "observed": ["signal"],
                            "artifacts": [{"path": str(artifact), "sha256": "0" * 64}],
                        }
                    ],
                },
                indent=2,
            ),
            encoding="utf-8",
        )
        result = run(str(OUTCOME), str(manifest))
        self.assertEqual(result.returncode, 1)
        codes = {item["code"] for item in json.loads(result.stdout)["errors"]}
        self.assertIn("artifact.sha256", codes)

    def test_include_unlocated_requires_draft_without_arch(self) -> None:
        result = run(
            str(KNOWLEDGE),
            "search",
            "--query",
            "drain",
            "--include-unlocated",
            "--arch",
            "3510",
            "--json",
        )
        self.assertEqual(result.returncode, 2)
        self.assertIn("cannot be combined", result.stderr)
        result = run(
            str(KNOWLEDGE),
            "search",
            "--query",
            "drain",
            "--include-unlocated",
            "--status",
            "stable",
            "--json",
        )
        self.assertEqual(result.returncode, 2)
        self.assertIn("requires --status draft", result.stderr)

    def test_receipt_omits_machine_local_paths(self) -> None:
        receipt = self.tmp / "portable.json"
        result = run(
            str(KNOWLEDGE),
            "search",
            "--query",
            "drain",
            "--decision",
            "d1",
            "--k",
            "2",
            "--receipt",
            str(receipt),
            "--json",
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        payload = json.loads(receipt.read_text(encoding="utf-8"))
        hits = payload["result"]["hits"]
        self.assertTrue(hits)
        for hit in hits:
            self.assertNotIn("local_path", hit)

    def test_default_arch_precedence(self) -> None:
        def request_arch(*extra: str) -> str | None:
            result = run(str(KNOWLEDGE), "search", "--query", "drain", "--json", *extra)
            self.assertIn(result.returncode, (0, 3), result.stderr)
            return json.loads(result.stdout)["request"]["arch"]

        with patch.dict(os.environ, {}, clear=False):
            os.environ.pop("ASCCOMM_KNOWLEDGE_ARCH", None)
            self.assertIsNone(request_arch())
            self.assertEqual(request_arch("--arch", "3510"), "3510")

        env = dict(os.environ, ASCCOMM_KNOWLEDGE_ARCH="2201")
        result = subprocess.run(
            [sys.executable, str(KNOWLEDGE), "search", "--query", "drain", "--json"],
            capture_output=True,
            text=True,
            env=env,
            cwd=ROOT,
        )
        self.assertEqual(json.loads(result.stdout)["request"]["arch"], "2201")
        result = subprocess.run(
            [
                sys.executable,
                str(KNOWLEDGE),
                "search",
                "--query",
                "drain",
                "--arch",
                "3510",
                "--json",
            ],
            capture_output=True,
            text=True,
            env=env,
            cwd=ROOT,
        )
        self.assertEqual(json.loads(result.stdout)["request"]["arch"], "3510")


if __name__ == "__main__":
    unittest.main()
