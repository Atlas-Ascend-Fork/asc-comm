# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------
"""Trust tier derivation and ranking effects."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

SCRIPTS = Path(__file__).resolve().parents[1] / "scripts"
sys.path.insert(0, str(SCRIPTS))

import knowledge  # noqa: E402


class TrustTierTests(unittest.TestCase):
    def test_no_event_is_unverified(self) -> None:
        self.assertEqual("unverified", knowledge.trust_tier({}))

    def test_machine_event(self) -> None:
        self.assertEqual(
            "machine-confirmed",
            knowledge.trust_tier(
                {"verified": {"by": "process:ci", "at": "2026-12-28T00:00:00Z"}}
            ),
        )


class AliasIsolationTests(unittest.TestCase):
    """The retrieval script must not hardcode knowledge about specific APIs."""

    def test_script_has_no_api_specific_term_map(self) -> None:
        source = SCRIPTS.joinpath("knowledge.py").read_text(encoding="utf-8")
        for banned in ("TERM_ALIASES", "drain", "doorbell", "atomic_faa"):
            self.assertNotIn(banned, source, f"knowledge.py must not mention {banned}")

    def test_alias_must_be_discussed_by_a_card(self) -> None:
        errors: list[str] = []
        documents, _, _ = knowledge.collect(errors)
        declared = {a for doc in documents for a in doc.get("aliases", [])}
        all_body = "\n".join(
            f"{d['title']}\n{d['description']}\n{d['body']}" for d in documents
        )
        self.assertEqual(set(), {a for a in declared if a not in all_body})

    def test_aliases_have_no_duplicates(self) -> None:
        errors: list[str] = []
        documents, _, _ = knowledge.collect(errors)
        for doc in documents:
            aliases = doc.get("aliases", [])
            self.assertEqual(
                len(set(aliases)),
                len(aliases),
                f"{doc['path']}: duplicate aliases {aliases}",
            )

    def test_omitted_status_defaults_to_draft_in_documents(self) -> None:
        errors: list[str] = []
        documents, _, _ = knowledge.collect(errors)
        self.assertFalse(errors)
        self.assertTrue(documents)
        self.assertTrue(all(doc["status"] == "draft" for doc in documents))

    def test_document_header_path_is_a_declared_dependency(self) -> None:
        errors: list[str] = []
        documents, _, _ = knowledge.collect(errors)
        self.assertFalse(errors)
        for doc in documents:
            match = __import__("re").search(r"头文件路径：`([^`]+)`", doc["body"])
            if not match:
                continue
            header_path = match.group(1).strip('"')
            dependencies = {item.get("path") for item in doc["dependencies"]}
            self.assertTrue(
                any(
                    dep == header_path or dep.endswith("/" + header_path)
                    for dep in dependencies
                ),
                doc["path"],
            )

    def test_human_event_wins(self) -> None:
        self.assertEqual(
            "human-reviewed",
            knowledge.trust_tier(
                {
                    "verified": [
                        {"by": "process:ci", "at": "2026-12-28T00:00:00Z"},
                        {"by": "human:reviewer", "at": "2026-12-28T01:00:00Z"},
                    ]
                }
            ),
        )


class SchemaDrivenTests(unittest.TestCase):
    """Vocabulary that grows with the knowledge base belongs in the schema, not code."""

    def test_arch_aliases_come_from_schema(self) -> None:
        import api_scanner

        schema = api_scanner._schema()
        self.assertIn(
            "arch_aliases", schema, "arch aliases must be declared in the schema"
        )
        source = SCRIPTS.joinpath("api_scanner.py").read_text(encoding="utf-8")
        self.assertNotIn("ARCH_ALIASES = {", source)
        self.assertEqual("3510", api_scanner.arch_aliases()["dav-3510"])

    def test_doc_page_types_come_from_headers(self) -> None:
        import api_scanner
        import annotate_docs

        self.assertIn("asccomm_sge", api_scanner.declared_types())
        self.assertTrue(annotate_docs._matches_declared_struct("asccomm_sge"))
        self.assertTrue(annotate_docs._matches_declared_struct("urma_jetty"))
        self.assertEqual(
            "include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h",
            annotate_docs._struct_header_for_page("asccomm_sge", False),
        )
        self.assertFalse(
            annotate_docs._matches_declared_struct("a_page_that_is_no_type")
        )


if __name__ == "__main__":
    unittest.main()
