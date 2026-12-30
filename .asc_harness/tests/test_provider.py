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

"""asc-harness provider 入口契约测试。"""

from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

MODULE_DIR = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location(
    "asc_comm_provider", MODULE_DIR / "provider.py"
)
provider = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(provider)


class ProviderTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="asc-comm provider ")
        self.addCleanup(self.temp.cleanup)
        self.workspace = Path(self.temp.name).resolve() / "workspace"
        self.cache = Path(self.temp.name).resolve() / "cache"
        self.valid = provider.load_manifest()
        env = patch.dict(
            os.environ, {"ASC_HARNESS": str(Path(self.temp.name) / "missing-harness")}
        )
        env.start()
        self.addCleanup(env.stop)

    def test_exports_matches_manifest(self):
        self.assertEqual(provider.exports(), self.valid)
        self.assertEqual(len(self.valid["skills"]), 5)

    def test_invalid_manifest_rejects_contract_errors(self):
        cases = (
            ("schema_version", 2),
            ("cache_namespace", "../outside"),
            ("cache_environment", ["bad-key"]),
            ("resources", {}),
            ("skills", {}),
        )
        for key, value in cases:
            with self.subTest(key=key):
                data = json.loads(json.dumps(self.valid))
                data[key] = value
                path = Path(self.temp.name) / "provider.json"
                path.write_text(json.dumps(data), encoding="utf-8")
                with patch.object(provider, "MANIFEST", path):
                    with self.assertRaises(ValueError):
                        provider.load_manifest()

    def test_resource_and_skill_path_cannot_escape_repository(self):
        for mutate in (
            lambda d: d["resources"].update({"asc-comm": "../"}),
            lambda d: d["skills"]["asc-comm-query-find-apis"].update(path="../"),
            lambda d: d["checks"].append(["python3", "../check.py"]),
        ):
            with self.subTest(mutate=mutate):
                data = json.loads(json.dumps(self.valid))
                mutate(data)
                path = Path(self.temp.name) / "provider.json"
                path.write_text(json.dumps(data), encoding="utf-8")
                with patch.object(provider, "MANIFEST", path):
                    with self.assertRaises(ValueError):
                        provider.load_manifest()

    def test_mount_is_repeatable_and_never_overwrites_user_content(self):
        first = provider.mount(self.workspace)
        second = provider.mount(self.workspace)
        self.assertEqual(set(first["skills"]), set(self.valid["skills"]))
        self.assertEqual({state for state in second["skills"].values()}, {"reused"})
        self.assertEqual(set(first["resources"]), set(self.valid["resources"]))
        self.assertEqual({state for state in second["resources"].values()}, {"reused"})
        for name in self.valid["skills"]:
            self.assertTrue(
                (self.workspace / ".agents/skills" / name / "SKILL.md").is_file()
            )
        for name in self.valid["resources"]:
            self.assertTrue((self.workspace / ".asc_harness/resources" / name).is_dir())
        keep = self.workspace / ".agents/skills/user-skill"
        keep.mkdir()
        (keep / "keep.txt").write_text("keep", encoding="utf-8")
        with self.assertRaises(ValueError):
            provider.link(keep, provider.REPO_ROOT)
        self.assertEqual((keep / "keep.txt").read_text(encoding="utf-8"), "keep")

    def test_cache_is_isolated(self):
        data = json.loads(json.dumps(self.valid))
        data["build_cache"] = [["python3", "marker.py"]]
        (provider.REPO_ROOT / "marker.py").write_text(
            "import os\nfrom pathlib import Path\nPath(os.environ['ASC_HARNESS_CACHE_DIR'], 'marker').write_text('ok')\n",
            encoding="utf-8",
        )
        self.addCleanup(
            lambda: (provider.REPO_ROOT / "marker.py").unlink(missing_ok=True)
        )
        path = Path(self.temp.name) / "provider.json"
        path.write_text(json.dumps(data), encoding="utf-8")
        with patch.object(provider, "MANIFEST", path):
            provider.build_cache(self.cache)
        self.assertEqual((self.cache / "marker").read_text(encoding="utf-8"), "ok")
        self.assertFalse((provider.REPO_ROOT / "marker").exists())

    def test_mounted_workspace_runs_query_commands(self):
        """按 Skill 写法在挂载工作区执行命令，资源必须真实可达。"""
        provider.mount(self.workspace)
        facts = self.workspace / ".asc_harness/resources/asc-comm"
        apis = self.workspace / ".asc_harness/resources/asc-comm-apis"
        env = {**os.environ, "ASCCOMM_KNOWLEDGE_CACHE_DIR": str(self.cache)}

        def run(*argv):
            return subprocess.run(
                [sys.executable, *argv],
                cwd=self.workspace,
                env=env,
                capture_output=True,
                text=True,
                check=False,
            )

        catalog = run(str(apis / "scripts/access.py"), "catalog", "--format", "json")
        self.assertEqual(catalog.returncode, 0, catalog.stderr)
        facts_query = run(
            str(facts / "query.py"),
            "constraints",
            "--api",
            "wq.simt.ring_doorbell",
            "--json",
        )
        self.assertEqual(facts_query.returncode, 0, facts_query.stderr)
        self.assertIn("simt-doorbell-16-lanes", facts_query.stdout)


if __name__ == "__main__":
    unittest.main()
