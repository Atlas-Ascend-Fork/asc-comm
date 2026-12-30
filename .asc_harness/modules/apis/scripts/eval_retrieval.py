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
"""Retrieval regression harness for the Jetty API scanner and module docs.

Follows the shape of asc-devkit's asc-harness-query-find-* eval sets: each case
declares the override_id(s) that must surface, or asserts that a Chinese query
reaches documentation. Because the scanner reads `include/` on every call,
signature changes are picked up automatically -- only the eval expectations need
updating when an API is deliberately renamed.

    python3 eval_retrieval.py [--k 5] [--verbose]

Exit codes: 0 thresholds met, 1 threshold missed, 2 fixture problem.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
EVAL_PATH = HERE.parent / "evals" / "retrieval.json"

sys.path.insert(0, str(HERE))
import api_scanner  # noqa: E402


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--k", type=int, default=None)
    ap.add_argument("--verbose", action="store_true")
    args = ap.parse_args(argv)

    try:
        spec = json.loads(EVAL_PATH.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        print(f"ERROR {exc}", file=sys.stderr)
        return 2

    k = args.k or int(spec["k"])
    min_recall = float(spec["min_recall"])
    min_mrr = float(spec["min_mrr"])

    known = {d.override_id for d in api_scanner.scan()}
    missing = sorted(
        {
            oid
            for case in spec["questions"]
            for oid in [*case.get("expect", []), *case.get("expect_any", [])]
        }
        - known
    )
    if missing:
        print("ERROR eval set references unknown override_id(s):", file=sys.stderr)
        for oid in missing:
            print(f"  {oid}", file=sys.stderr)
        return 2

    rows: list[dict] = []
    hard_failures: list[str] = []
    for case in spec["questions"]:
        # A case with "filters" exercises a structured query without keywords;
        # it asserts a minimum hit count rather than a specific override_id rank.
        if case.get("filters"):
            res = api_scanner.search("", k=k, **case["filters"])["data"]
            got = [h["override_id"] for h in res["hits"]]
            # expect_min compares against the filtered total, not the returned
            # page: k caps how many hits come back, so len(got) would silently
            # pass for any filter that matches at least k declarations.
            total = int(res["total_declarations"])
            ok = total >= int(case.get("expect_min", 0))
            if case.get("expect_exact") is not None:
                ok = ok and total == int(case["expect_exact"])
            expect_any = set(case.get("expect_any", []))
            if expect_any:
                ok = ok and expect_any <= set(got)
            rows.append(
                {
                    "id": case["id"],
                    "status": "pass" if ok else "fail",
                    "recall": 1.0 if ok else 0.0,
                    "rr": 1.0 if ok else 0.0,
                    "got": got,
                    "total": total,
                    "missing": sorted(expect_any - set(got)),
                }
            )
            continue
        res = api_scanner.search(case["q"], None, None, k)["data"]
        got = [h["override_id"] for h in res["hits"]]
        doc_hits = res.get("doc_hits", [])
        expect = set(case.get("expect", []))
        expect_any = set(case.get("expect_any", []))
        expect_docs = case.get("expect_docs")

        if expect_docs is True:
            excluded_dirs = tuple(case.get("excluded_doc_dirs", []))
            leaked = [
                hit["path"]
                for hit in doc_hits
                if excluded_dirs and hit["path"].startswith(excluded_dirs)
            ]
            ok = bool(doc_hits) and not leaked
            if leaked:
                hard_failures.append(case["id"])
            rows.append(
                {
                    "id": case["id"],
                    "status": "pass" if ok else "fail",
                    "recall": 1.0 if ok else 0.0,
                    "rr": 1.0 if ok else 0.0,
                    "leaked_docs": leaked,
                }
            )
            continue
        if expect_docs is False:
            ok = not got and not doc_hits
            rows.append(
                {
                    "id": case["id"],
                    "status": "pass" if ok else "fail",
                    "recall": 1.0 if ok else 0.0,
                    "rr": 1.0 if ok else 0.0,
                    "got": got,
                    "docs": len(doc_hits),
                }
            )
            continue

        excluded = set(case.get("excluded", []))
        targets = expect | expect_any
        if expect_any:
            ranks = [i for i, oid in enumerate(got, 1) if oid in expect_any]
        else:
            found = expect & set(got)
            ranks = [i for i, oid in enumerate(got, 1) if oid in found]
        recall = (len(set(got) & targets) / len(targets)) if targets else 0.0
        if expect_any and ranks:
            recall = 1.0
        rr = 1.0 / min(ranks) if ranks else 0.0
        leaked = sorted(excluded & set(got))
        missing_fields = sorted(
            {
                field
                for field in case.get("expected_fields", [])
                for hit in res["hits"]
                if hit["override_id"] in targets
                and (field not in hit or hit[field] in (None, "", [], {}))
            }
        )
        # A broken field contract or a leaked candidate invalidates the case even
        # when the expected id still ranks first, so it must also zero the score.
        if leaked or missing_fields:
            recall = 0.0
            rr = 0.0
            hard_failures.append(case["id"])
        rows.append(
            {
                "id": case["id"],
                "status": "pass" if (recall == 1.0 and rr > 0) else "fail",
                "recall": recall,
                "rr": rr,
                "got": got,
                "missing": sorted(targets - set(got)),
                "leaked": leaked,
                "missing_fields": missing_fields,
            }
        )

    scored = [r for r in rows if r["recall"] is not None]
    recall = sum(r["recall"] for r in scored) / len(scored) if scored else 0.0
    mrr = sum(r["rr"] for r in scored) / len(scored) if scored else 0.0

    layout = api_scanner.detect_layout()
    print(f"layout={layout.name if layout else '?'}  k={k}  cases={len(rows)}")
    for r in rows:
        flag = "PASS" if r["status"] == "pass" else "FAIL"
        print(f"  {flag}  {r['id']:<24} recall={r['recall']:.2f} rr={r['rr']:.2f}")
        if args.verbose and r["status"] == "fail":
            if r.get("got") is not None:
                print(f"        got={r['got']}")
            if r.get("missing"):
                print(f"        missing={r['missing']}")
            if r.get("leaked"):
                print(f"        leaked={r['leaked']}")
            if r.get("missing_fields"):
                print(f"        missing_fields={r['missing_fields']}")
    print(f"recall@{k}={recall:.4f} (min {min_recall})  MRR={mrr:.4f} (min {min_mrr})")
    ok = recall >= min_recall and mrr >= min_mrr and not hard_failures
    if hard_failures:
        print(f"HARD-FAIL {sorted(hard_failures)}")
    print("RESULT", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
