#!/usr/bin/env python3
# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software: you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------
"""knowledge_lint 的 Skill 结构与链接校验测试。"""

from __future__ import annotations

import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))

import knowledge_lint  # noqa: E402


def skill_text(name: str, body: str) -> str:
    return f"---\nname: {name}\ndescription: test skill\n---\n\n{body}"


class CheckSkillsTests(unittest.TestCase):
    def check_one(self, text: str, prepare=None):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / ".agent/skills").mkdir(parents=True)
            # 命令路径检查只在挂载版 Skill 上生效，因此用例需要同时存在挂载资源。
            (root / ".asc_harness/modules/apis").mkdir(parents=True)
            (root / ".asc_harness/modules/apis/README.md").write_text(
                "ok", encoding="utf-8"
            )
            skill = root / ".asc_harness/modules/skills/query/sample-skill"
            skill.mkdir(parents=True)
            (skill / "SKILL.md").write_text(text, encoding="utf-8")
            if prepare is not None:
                prepare(root)
            with patch.object(knowledge_lint, "ROOT", root):
                return knowledge_lint.check_skills()

    def test_reports_the_real_source_line(self):
        # front matter 4 行 + 链接 1 行 + 12 个空行，命令落在第 19 行。
        body = (
            "[ok]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/README.md)\n"
            + "\n" * 12
            + "API_Q=.asc_harness/modules/apis/scripts/access.py\n"
            + "python3 $API_Q lookup x\n"
        )
        result = self.check_one(skill_text("sample-skill", body))
        self.assertEqual(len(result["errors"]), 1)
        self.assertIn(":19: command uses source-repo path", result["errors"][0])

    def test_rejects_unrecognized_workspace_skill_path(self):
        body = "[bad]($ASC_WORKSPACE/.agents/skills/a/b/SKILL.md)\n"
        result = self.check_one(skill_text("sample-skill", body))
        self.assertTrue(
            any("unsupported workspace skill path" in e for e in result["errors"])
        )

    def test_accepts_mounted_skill_link(self):
        def prepare(root):
            target = root / ".asc_harness/modules/skills/query/other-skill"
            target.mkdir(parents=True)
            (target / "SKILL.md").write_text(
                skill_text("other-skill", "body"), encoding="utf-8"
            )

        body = "[ok]($ASC_WORKSPACE/.agents/skills/other-skill/SKILL.md)\n"
        result = self.check_one(skill_text("sample-skill", body), prepare)
        self.assertEqual(result["errors"], [])


if __name__ == "__main__":
    unittest.main()
