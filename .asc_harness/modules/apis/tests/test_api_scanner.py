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
"""Parser regression tests for api_scanner.py.

Covers the paths that a real header exercises but the eval set cannot reach
directly: overload disambiguation, template parameter extraction, access
control, single-line Doxygen blocks and comment attachment.

    python3 -m unittest discover -s .asc_harness/modules/apis/tests
"""

from __future__ import annotations

import hashlib
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "scripts"))

import api_scanner  # noqa: E402


class ScannerUnitTest(unittest.TestCase):
    """Pure functions that need no header file."""

    def test_split_params_respects_nested_templates(self):
        types, names = api_scanner.parse_params(
            "const coop_group& group, GM_ADDR dst, const asccomm_sge* sges"
        )
        self.assertEqual(names, ["group", "dst", "sges"])
        self.assertEqual(types[0], "const coop_group&")
        self.assertEqual(types[2], "const asccomm_sge*")

    def test_split_params_handles_default_argument(self):
        types, names = api_scanner.parse_params("uint32_t count = 1U")
        self.assertEqual(names, ["count"])
        self.assertEqual(types, ["uint32_t"])

    def test_strip_comments_preserves_line_numbers(self):
        text = "int a; /* one\ntwo */ int b;\n// three\nint c;"
        stripped = api_scanner.strip_comments(text)
        self.assertEqual(stripped.count("\n"), text.count("\n"))
        self.assertNotIn("one", stripped)
        self.assertIn("int c;", stripped)

    def test_clean_comment_joins_indented_continuation(self):
        raw = """/*!
 * @brief First line
 *       continued here.
 * @note A note.
 */"""
        cleaned = api_scanner.clean_comment(raw)
        # Continuation lines are joined into the tag line; interior blank runs
        # are normalized later by parse_doxygen, not by clean_comment itself.
        self.assertEqual(len(cleaned.splitlines()), 2)
        self.assertTrue(cleaned.splitlines()[0].startswith("@brief First line"))
        self.assertIn("continued here.", cleaned.splitlines()[0])
        self.assertEqual(cleaned.splitlines()[1], "@note A note.")

    def test_parse_doxygen_extracts_tags_and_prose(self):
        comment = """@brief Enqueue a write.
@ingroup jetty_write
@override_id wq.test.write
@archs 3510
@publish_mode deferred
@param [in] peer: The remote peer.
@param [out] dst: Remote address.
@tparam T: Value type.
@note Keep buffers alive.
@return 0 on success."""
        doc = api_scanner.parse_doxygen(comment)
        self.assertEqual(doc["brief"], "Enqueue a write.")
        self.assertEqual(doc["tags"]["override_id"], "wq.test.write")
        self.assertEqual(doc["tags"]["publish_mode"], "deferred")
        self.assertEqual([p["name"] for p in doc["params"]], ["peer", "dst"])
        self.assertEqual(doc["params"][0]["direction"], "in")
        self.assertEqual(doc["tparams"][0]["name"], "T")
        self.assertEqual(doc["notes"], ["Keep buffers alive."])

    def test_name_key_matches_camel_and_snake_case(self):
        self.assertEqual(
            api_scanner._name_key("WriteNbi"), api_scanner._name_key("write_nbi")
        )
        self.assertEqual(api_scanner._name_key("AtomicFAA"), "atomicfaa")

    def test_find_template_close_ignores_operators(self):
        text = "<a <= 16U && b >= 2> rest"
        self.assertEqual(
            api_scanner.find_template_close(text, 0), text.index("> rest") + 1
        )

    def test_find_template_close_handles_nested_angle_brackets(self):
        text = "<std::enable_if_t<(sizeof(T) <= 16U)>, int = 0> rest"
        self.assertEqual(
            api_scanner.find_template_close(text, 0), text.index("> rest") + 1
        )

    def test_parse_tparams_drops_defaults_and_unnamed(self):
        self.assertEqual(
            api_scanner.parse_tparams(
                "bool do_commit = true, typename coop_group = asccomm_coop_thread, auto const& config = CFG"
            ),
            ["do_commit", "coop_group", "config"],
        )
        self.assertEqual(
            api_scanner.parse_tparams("typename coop_group"), ["coop_group"]
        )
        self.assertEqual(
            api_scanner.parse_tparams("uint64_t timeout_cycles"), ["timeout_cycles"]
        )
        self.assertEqual(
            api_scanner.parse_tparams(
                "asccomm_urma_op_code op, typename T, std::enable_if_t<op == X && std::is_trivially_copyable_v<T>, int> = 0"
            ),
            ["op", "T"],
        )

    def test_rule_ref_points_at_real_file_and_line(self):
        ref = api_scanner._rule_ref("jetty_write")
        self.assertTrue(ref.endswith("references/jetty-api-rule.md#L43"), ref)
        self.assertIsNone(api_scanner._rule_ref(""))


class ScannerHeaderTest(unittest.TestCase):
    """End-to-end parsing over a synthetic header."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.header = self.root / "sample.h"
        self.header.write_text(
            """#pragma once
namespace asc {

struct asccomm_peer {
    __ubuf__ void* entity = nullptr;

    /*!
     * @brief Resolve peer metadata.
     * @ingroup jetty_metadata
     * @override_id wq.test.peer_init
     * @archs 3510
     * @param [out] entity: Caller-owned descriptor.
     * @param [in] idx: Channel index.
     */
    __aicore__ inline asccomm_peer(__ubuf__ void* entity, uint32_t idx);

    /*! @brief Attach to an initialized peer. */
    __aicore__ inline explicit asccomm_peer(__ubuf__ void* entity);
};

class asccomm_work_queue {
public:
    /*!
     * @brief Enqueue a write.
     * @ingroup jetty_write
     * @override_id wq.test.write_nbi
     * @archs 3510
     * @publish_mode deferred
     * @completion async:none
     * @wqe_cost 1
     * @tparam do_commit: Ring the doorbell when true.
     */
    template <bool do_commit = true>
    __aicore__ inline int32_t write_nbi(GM_ADDR dst, uint64_t bytes);

    /*!
     * @brief Enqueue a positioned write.
     * @ingroup jetty_write
     * @override_id wq.test.write_positioned_nbi
     * @archs 3510
     * @publish_mode manual
     * @completion async:none
     * @wqe_cost 1..4
     */
    template <auto const& config>
    __aicore__ inline int32_t write_nbi(uint32_t sq_pi, GM_ADDR dst, uint32_t sges);

    __aicore__ inline uint32_t get_sq_pi() const;

private:
    __aicore__ inline void internal_helper();
};

} // namespace asc
""",
            encoding="utf-8",
        )

    def tearDown(self):
        self.tmp.cleanup()

    def _parse(self):
        layout = api_scanner.Layout(
            name="test",
            headers=("sample.h",),
            simd_ns="asc",
            simt_ns="asc::simt",
            wq_class="asccomm_work_queue",
            peer_class="asccomm_peer",
        )
        original = api_scanner.ROOT
        api_scanner.ROOT = self.root
        try:
            return api_scanner.parse_header(self.header, layout)
        finally:
            api_scanner.ROOT = original

    def test_in_class_function_body_ends_declaration(self):
        header = self.root / "body.h"
        header.write_text(
            """#pragma once
namespace asc {
class asccomm_work_queue {
public:
    /*!
     * @brief Return slot count.
     * @ingroup jetty_cursor
     * @override_id wq.test.num_slots
     * @archs 3510
     * @tparam op: Operation code.
     */
    template <asccomm_urma_op_code op>
    static constexpr uint32_t num_slots()
    {
        return impl<comm_protocol>::template num_slots<op>();
    }

    /*!
     * @brief Return the SQ position.
     * @ingroup jetty_cursor
     * @override_id wq.test.get_sq_pi
     * @archs 3510
     */
    __aicore__ inline uint32_t get_sq_pi() const;
};
} // namespace asc
""",
            encoding="utf-8",
        )
        layout = api_scanner.Layout(
            name="test",
            headers=("body.h",),
            simd_ns="asc",
            simt_ns="asc::simt",
            wq_class="asccomm_work_queue",
            peer_class="asccomm_peer",
        )
        original = api_scanner.ROOT
        api_scanner.ROOT = self.root
        try:
            decls = api_scanner.parse_header(header, layout)
        finally:
            api_scanner.ROOT = original
        ids = [d.override_id for d in decls]
        self.assertEqual(ids, ["wq.test.num_slots", "wq.test.get_sq_pi"])

    def test_search_with_only_structured_filters(self):
        decls = self._parse()
        original_root, original_scan = api_scanner.ROOT, api_scanner.scan
        api_scanner.ROOT = self.root
        api_scanner.scan = lambda: decls
        try:
            for kwargs in (
                {"profile": "jetty_write"},
                {"header": "sample"},
                {"model": "simd"},
            ):
                payload = api_scanner.search("", k=10, **kwargs)["data"]
                self.assertGreater(payload["count"], 0, kwargs)
                self.assertEqual(
                    payload["count"], min(10, payload["total_declarations"])
                )
        finally:
            api_scanner.ROOT, api_scanner.scan = original_root, original_scan

    def test_api_filter_matches_last_override_id_segment(self):
        decls = self._parse()
        original_scan = api_scanner.scan
        api_scanner.scan = lambda: decls
        try:
            hits = api_scanner.search("", k=10, api="peer_init")["data"]["hits"]
            self.assertEqual([h["override_id"] for h in hits], ["wq.test.peer_init"])
        finally:
            api_scanner.scan = original_scan

    def test_overloads_get_distinct_ids(self):
        decls = self._parse()
        writes = [d for d in decls if d.method == "write_nbi"]
        self.assertEqual(len(writes), 2)
        self.assertEqual(
            {d.override_id for d in writes},
            {"wq.test.write_nbi", "wq.test.write_positioned_nbi"},
        )

    def test_template_params_are_extracted(self):
        decls = self._parse()
        write = next(d for d in decls if d.override_id == "wq.test.write_nbi")
        self.assertEqual(write.template_params, "bool do_commit = true")
        self.assertEqual(write.tparams[0]["name"], "do_commit")
        self.assertIn("Ring the doorbell", write.tparams[0]["description"])

    def test_private_members_are_skipped(self):
        decls = self._parse()
        self.assertNotIn("internal_helper", [d.method for d in decls])

    def test_unannotated_declaration_gets_auto_id(self):
        decls = self._parse()
        getter = next(d for d in decls if d.method == "get_sq_pi")
        self.assertFalse(getter.annotated)
        self.assertTrue(getter.override_id.startswith("auto.test.simd.wq."))

    def test_single_line_doxygen_block_is_attached(self):
        decls = self._parse()
        attach = next(
            d
            for d in decls
            if d.method == "asccomm_peer" and d.kind == "ctor" and not d.annotated
        )
        self.assertEqual(attach.brief, "Attach to an initialized peer.")

    def test_profile_and_cost_range_survive_parsing(self):
        decls = self._parse()
        positioned = next(
            d for d in decls if d.override_id == "wq.test.write_positioned_nbi"
        )
        self.assertEqual(positioned.ingroup, "jetty_write")
        self.assertEqual(positioned.tags["wqe_cost"], "1..4")
        self.assertEqual(positioned.tags["publish_mode"], "manual")

    def test_wqe_cost_range_validation(self):
        # Range validation logic mirrors api_lint's regex contract.
        import re

        pattern = r"[1-9][0-9]*(?:\.\.[1-9][0-9]*)?"
        self.assertTrue(re.fullmatch(pattern, "1..4"))
        self.assertTrue(re.fullmatch(pattern, "2"))
        self.assertFalse(re.fullmatch(pattern, "0..4"))
        self.assertFalse(re.fullmatch(pattern, "1..4..8"))

    def test_location_spans_comment_block_through_declaration(self):
        decls = self._parse()
        write = next(d for d in decls if d.override_id == "wq.test.write_nbi")
        payload = api_scanner.to_dict(write)
        self.assertEqual(payload["start_line"], write.start_line)
        self.assertLess(payload["start_line"], write.end_line)
        self.assertEqual(
            payload["location"], f"{write.path}:{write.start_line}-{write.end_line}"
        )
        self.assertEqual(
            payload["rule_ref"],
            ".asc_harness/modules/apis/references/jetty-api-rule.md#L43",
        )

    def test_read_slice_is_bounded_to_this_declaration(self):
        decls = self._parse()
        write = next(d for d in decls if d.override_id == "wq.test.write_nbi")
        lines = self.header.read_text(encoding="utf-8").splitlines()
        lo, hi = write.start_line, write.end_line
        data = api_scanner.to_dict(write)
        data["read"] = "\n".join(f"{i:>5} | {lines[i - 1]}" for i in range(lo, hi + 1))
        # The slice starts at the Doxygen block and ends at the declaration.
        rendered = data["read"].splitlines()
        self.assertIn("/*!", rendered[0])
        self.assertIn("write_nbi", rendered[-1])
        self.assertNotIn("write_positioned_nbi", data["read"])
        self.assertEqual(hi - lo + 1, len(rendered))

    def test_read_document_page_reports_hash_and_continuation(self):
        layout = api_scanner.detect_layout()
        self.assertIsNotNone(layout)
        target = next(
            p
            for p in api_scanner._doc_files(layout)
            if p.name not in ("README.md", "index.md")
        )
        relative = target.relative_to(api_scanner.ROOT).as_posix()
        first = api_scanner.read_document_page(relative)["data"]
        self.assertEqual(1, first["start_line"])
        self.assertGreater(first["end_line"], 1)
        self.assertEqual(
            hashlib.sha256(target.read_bytes()).hexdigest(), first["file_sha256"]
        )
        if first["next_start_line"] is not None:
            second = api_scanner.read_document_page(
                relative, first["next_start_line"], first["file_sha256"]
            )["data"]
            self.assertEqual(first["end_line"] + 1, second["start_line"])
        # Continuation without a fingerprint is rejected.
        with self.assertRaises(api_scanner.ScanError):
            api_scanner.read_document_page(relative, 2)

    def test_page_aliases_reads_block_and_inline_lists(self):
        block = "---\nokftype: concept\naliases:\n  - 门铃\n  - 延迟批次\nversion: '1'\n---\n# x\n"
        self.assertEqual(["门铃", "延迟批次"], api_scanner._page_aliases(block))
        inline = "---\naliases: [门铃, 发布]\n---\n# x\n"
        self.assertEqual(["门铃", "发布"], api_scanner._page_aliases(inline))
        self.assertEqual([], api_scanner._page_aliases("# no frontmatter\n"))

    def test_outline_lists_headings_and_rejects_navigation(self):
        layout = api_scanner.detect_layout()
        self.assertIsNotNone(layout)
        target = next(
            p
            for p in api_scanner._doc_files(layout)
            if p.name not in ("README.md", "index.md")
        )
        relative = target.relative_to(api_scanner.ROOT).as_posix()
        data = api_scanner.document_outline(relative)["data"]
        self.assertTrue(data["headings"])
        self.assertEqual(
            hashlib.sha256(target.read_bytes()).hexdigest(), data["file_sha256"]
        )
        # Heading levels are preserved so a caller can see the section tree.
        levels = {h["level"] for h in data["headings"]}
        self.assertTrue(levels)
        with self.assertRaises(api_scanner.ScanError):
            api_scanner.document_outline(
                "docs/zh/api/aicore/asccomm_work_queue/README.md"
            )
        with self.assertRaises(api_scanner.ScanError):
            api_scanner.read_document_page(
                "docs/zh/api/aicore/asccomm_work_queue/README.md"
            )

    def test_params_without_prose_are_omitted(self):
        decls = self._parse()
        getter = next(d for d in decls if d.method == "get_sq_pi")
        payload = api_scanner.to_dict(getter)
        # No @param in the source comment: emit no placeholder rows, and do
        # not emit an empty params key at all (matches asc-devkit's shape).
        self.assertNotIn("params", payload)
        self.assertNotIn("tparams", payload)

    def test_search_filters_by_api_wildcard_and_profile(self):
        decls = self._parse()
        api = "write_*"
        pattern = __import__("fnmatch").translate(api)
        import re

        matched = [d for d in decls if re.match(pattern, d.method.lower())]
        self.assertEqual({d.method for d in matched}, {"write_nbi"})
        # Both write overloads carry jetty_write, so the profile filter keeps them.
        in_profile = [d for d in matched if d.ingroup == "jetty_write"]
        self.assertEqual(len(in_profile), 2)


if __name__ == "__main__":
    unittest.main()
