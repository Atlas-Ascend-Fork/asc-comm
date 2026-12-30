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
"""Validate decision-scoped retrieval state and optionally create a ready receipt."""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path
from typing import Any

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from knowledge import (  # noqa: E402
    AnnotationError,
    atomic_create_json,
    canonical_json_sha256,
    load_index,
    search_payload,
)

sys.dont_write_bytecode = True
STATE_SCHEMA = "asccomm-retrieval-state.v1"
REVIEW_SCHEMA = "asccomm-retrieval-review.v1"
READY_SCHEMA = "asccomm-retrieval-ready.v1"
RECEIPT_SCHEMA = "asccomm-retrieval-receipt.v1"
SEARCH_SCHEMA = "asccomm-knowledge-search.v2"
DECISION_STATUSES = {"covered", "conflicting", "insufficient", "gap"}
KNOWN_PLATFORMS = {"3510", "2201"}
CURRENT_INDEX_FIELDS = (
    "schema_version",
    "source_fingerprint",
    "document_count",
    "declaration_count",
)
REPLAY_FIELDS = (
    "schema_version",
    "request",
    "request_sha256",
    "index",
    "query",
    "match",
    "count",
    "results",
    "hits",
)


class Audit:
    def __init__(self) -> None:
        self.errors: list[dict[str, str]] = []

    def error(self, code: str, location: str, message: str) -> None:
        self.errors.append({"code": code, "location": location, "message": message})


def read_json(path: Path, audit: Audit, location: str) -> dict[str, Any]:
    if not path.is_absolute():
        audit.error("path.absolute", location, "path must be absolute")
        return {}
    if not path.is_file():
        audit.error("path.exists", location, f"file does not exist: {path}")
        return {}
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        audit.error("json.invalid", location, str(exc))
        return {}
    if not isinstance(value, dict):
        audit.error("json.object", location, "top-level JSON must be an object")
        return {}
    return value


def nonempty(value: Any, audit: Audit, location: str) -> str:
    if not isinstance(value, str) or not value.strip():
        audit.error("value.string", location, "must be a non-empty string")
        return ""
    return value.strip()


def string_list(value: Any, audit: Audit, location: str) -> list[str]:
    if not isinstance(value, list):
        audit.error("value.list", location, "must be a list")
        return []
    result = [
        nonempty(item, audit, f"{location}[{index}]")
        for index, item in enumerate(value)
    ]
    if len(result) != len(set(result)):
        audit.error("value.duplicate", location, "must not contain duplicates")
    return [item for item in result if item]


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def index_metadata(payload: dict[str, Any]) -> dict[str, Any]:
    return {
        "schema_version": payload.get("schema_version"),
        "source_fingerprint": payload.get("source_fingerprint"),
        "document_count": len(payload.get("documents", [])),
        "declaration_count": len(payload.get("headers", [])),
    }


def search_args_from_request(request: dict[str, Any]) -> argparse.Namespace:
    """Reconstruct strict search arguments from an audit receipt request."""
    if not isinstance(request, dict):
        raise ValueError("receipt request must be an object")
    required = {"decision", "query", "match", "type", "arch", "status", "k"}
    missing = sorted(required - set(request))
    if missing:
        raise ValueError("receipt request is missing fields: " + ", ".join(missing))
    query = request["query"]
    if not isinstance(query, str) or not query.strip():
        raise ValueError("receipt request.query must be a non-empty string")
    decision = request["decision"]
    if decision is not None and (not isinstance(decision, str) or not decision.strip()):
        raise ValueError("receipt request.decision must be null or a non-empty string")
    match = request["match"]
    if match not in {"text", "literal"}:
        raise ValueError("receipt request.match must be text or literal")
    status = request["status"]
    if status not in {"stable", "draft", None}:
        raise ValueError("receipt request.status is invalid")
    limit = request["k"]
    if isinstance(limit, bool) or not isinstance(limit, int) or limit < 1:
        raise ValueError("receipt request.k must be a positive integer")
    for field in ("type", "arch"):
        if request[field] is not None and not isinstance(request[field], str):
            raise ValueError(f"receipt request.{field} must be a string or null")
    include_unlocated = request.get("include_unlocated", False)
    if not isinstance(include_unlocated, bool):
        raise ValueError("receipt request.include_unlocated must be a boolean")
    return argparse.Namespace(
        decision=decision,
        query=query,
        match=match,
        type=request["type"],
        arch=request["arch"],
        status=status,
        k=limit,
        include_unlocated=include_unlocated,
    )


def current_search_result(request: dict[str, Any]) -> dict[str, Any]:
    """Replay a receipt request against the current index, returning receipt-shaped data."""
    replayed = search_payload(search_args_from_request(request))
    hits = [
        {key: value for key, value in hit.items() if key != "local_path"}
        for hit in replayed["hits"]
    ]
    return {
        "schema_version": SEARCH_SCHEMA,
        "request": replayed["request"],
        "request_sha256": canonical_json_sha256(replayed["request"]),
        "index": replayed["index"],
        "query": replayed["query"],
        "match": replayed["match"],
        "count": replayed["count"],
        "results": hits,
        "hits": hits,
    }


def validate_state(
    state_path: Path, review_path: Path | None
) -> tuple[dict[str, Any], dict[str, Any], Audit, bool]:
    audit = Audit()
    state = read_json(state_path, audit, "state")
    if state.get("schema_version") != STATE_SCHEMA:
        audit.error("state.schema", "state.schema_version", f"expected {STATE_SCHEMA}")

    try:
        index_payload = load_index()
        index_meta = index_metadata(index_payload)
        documents = {
            item.get("path"): item for item in index_payload.get("documents", [])
        }
    except AnnotationError as exc:
        audit.error("index.unavailable", "state", str(exc))
        index_meta = {}
        documents = {}

    target = state.get("target")
    if not isinstance(target, dict):
        audit.error("target.object", "state.target", "must be an object")
        target = {}
    nonempty(target.get("entity"), audit, "state.target.entity")
    platforms = string_list(target.get("platforms"), audit, "state.target.platforms")
    unknown = sorted(set(platforms) - KNOWN_PLATFORMS)
    if unknown:
        audit.error(
            "target.platform",
            "state.target.platforms",
            f"unknown platforms: {', '.join(unknown)}",
        )
    if not platforms:
        audit.error(
            "target.platform",
            "state.target.platforms",
            "at least one platform is required",
        )

    decisions_value = state.get("decisions")
    if not isinstance(decisions_value, list) or not decisions_value:
        audit.error("decision.list", "state.decisions", "must be a non-empty list")
        decisions_value = []
    decision_ids: set[str] = set()
    decision_statuses: dict[str, str] = {}
    receipt_sha256s: dict[str, str] = {}

    for index, decision in enumerate(decisions_value):
        location = f"state.decisions[{index}]"
        if not isinstance(decision, dict):
            audit.error("decision.object", location, "must be an object")
            continue
        decision_id = nonempty(decision.get("id"), audit, location + ".id")
        nonempty(decision.get("question"), audit, location + ".question")
        if decision_id in decision_ids:
            audit.error(
                "decision.duplicate",
                location + ".id",
                f"duplicate decision: {decision_id}",
            )
        decision_ids.add(decision_id)
        status = nonempty(decision.get("status"), audit, location + ".status")
        if status not in DECISION_STATUSES:
            audit.error(
                "decision.status",
                location + ".status",
                f"must be one of: {', '.join(sorted(DECISION_STATUSES))}",
            )
        decision_statuses[decision_id] = status

        receipts = string_list(decision.get("receipts"), audit, location + ".receipts")
        if status != "gap" and not receipts:
            audit.error(
                "decision.receipts",
                location + ".receipts",
                "non-gap decision needs a receipt",
            )
        receipt_evidence: dict[str, str] = {}
        for receipt_index, receipt_value in enumerate(receipts):
            receipt_path = Path(receipt_value)
            receipt_location = f"{location}.receipts[{receipt_index}]"
            receipt = read_json(receipt_path, audit, receipt_location)
            if receipt_path.is_absolute() and receipt_path.is_file():
                receipt_sha256s[str(receipt_path)] = sha256_file(receipt_path)
            if receipt.get("schema_version") != RECEIPT_SCHEMA:
                audit.error(
                    "receipt.schema", receipt_location, f"expected {RECEIPT_SCHEMA}"
                )
                continue
            request = receipt.get("request")
            if not isinstance(request, dict):
                audit.error(
                    "receipt.request",
                    receipt_location + ".request",
                    "must be an object",
                )
                request = {}
            request_sha256 = canonical_json_sha256(request)
            if receipt.get("request_sha256") != request_sha256:
                audit.error(
                    "receipt.request_hash",
                    receipt_location + ".request_sha256",
                    "does not match the canonical request content",
                )
            if request.get("decision") != decision_id:
                audit.error(
                    "receipt.decision",
                    receipt_location,
                    "receipt request.decision must equal the decision id",
                )
            index_value = receipt.get("index")
            if not isinstance(index_value, dict):
                audit.error(
                    "receipt.index",
                    receipt_location,
                    "receipt index provenance is missing",
                )
            else:
                for field in CURRENT_INDEX_FIELDS:
                    if index_value.get(field) != index_meta.get(field):
                        audit.error(
                            "receipt.stale",
                            receipt_location + ".index." + field,
                            "does not match the current prepared index",
                        )

            result = receipt.get("result")
            if not isinstance(result, dict):
                audit.error(
                    "receipt.result", receipt_location + ".result", "must be an object"
                )
                result = {}
            if result.get("schema_version") != SEARCH_SCHEMA:
                audit.error(
                    "receipt.result_schema",
                    receipt_location + ".result.schema_version",
                    f"expected {SEARCH_SCHEMA}",
                )
            if result.get("request") != request:
                audit.error(
                    "receipt.result_request",
                    receipt_location + ".result.request",
                    "does not match the receipt request",
                )
            if result.get("request_sha256") != request_sha256:
                audit.error(
                    "receipt.result_request_hash",
                    receipt_location + ".result.request_sha256",
                    "does not match the canonical request content",
                )
            if result.get("index") != index_value:
                audit.error(
                    "receipt.result_index",
                    receipt_location + ".result.index",
                    "does not match the receipt index provenance",
                )
            results = result.get("results")
            hits_alias = result.get("hits")
            if not isinstance(results, list):
                audit.error(
                    "receipt.results",
                    receipt_location + ".result.results",
                    "must be a list",
                )
                results = []
            if hits_alias != results:
                audit.error(
                    "receipt.hits_alias",
                    receipt_location + ".result.hits",
                    "must equal result.results",
                )
            if result.get("count") != len(results):
                audit.error(
                    "receipt.result_count",
                    receipt_location + ".result.count",
                    "does not match the number of results",
                )
            try:
                replayed = current_search_result(request)
            except (AnnotationError, TypeError, ValueError) as exc:
                audit.error("receipt.replay", receipt_location + ".result", str(exc))
            else:
                for field in REPLAY_FIELDS:
                    if result.get(field) != replayed.get(field):
                        audit.error(
                            "receipt.replay",
                            receipt_location + ".result." + field,
                            "does not match a deterministic replay against the current index",
                        )
            for hit in results:
                if isinstance(hit, dict) and isinstance(hit.get("path"), str):
                    receipt_evidence[hit["path"]] = str(hit.get("card_sha256", ""))

        evidence = decision.get("evidence")
        if not isinstance(evidence, list):
            audit.error("evidence.list", location + ".evidence", "must be a list")
            evidence = []
        if status in {"covered", "conflicting"} and not evidence:
            audit.error(
                "evidence.required",
                location + ".evidence",
                f"{status} decision needs evidence",
            )
        for evidence_index, item in enumerate(evidence):
            item_location = f"{location}.evidence[{evidence_index}]"
            if not isinstance(item, dict):
                audit.error("evidence.object", item_location, "must be an object")
                continue
            path = nonempty(item.get("path"), audit, item_location + ".path")
            fingerprint = nonempty(
                item.get("card_sha256"), audit, item_location + ".card_sha256"
            )
            if receipt_evidence.get(path) != fingerprint:
                audit.error(
                    "evidence.receipt",
                    item_location,
                    "evidence path and fingerprint must occur in a bound search receipt",
                )
            current = documents.get(path)
            if current is None:
                audit.error(
                    "evidence.path", item_location + ".path", "card no longer exists"
                )
            elif current.get("card_sha256") != fingerprint:
                audit.error(
                    "evidence.stale",
                    item_location + ".card_sha256",
                    "card content changed after retrieval",
                )

    state_sha256 = sha256_file(state_path) if state_path.is_file() else ""
    review: dict[str, Any] = {}
    if review_path is not None:
        review = read_json(review_path, audit, "review")
        if review.get("schema_version") != REVIEW_SCHEMA:
            audit.error(
                "review.schema", "review.schema_version", f"expected {REVIEW_SCHEMA}"
            )
        if review.get("state_sha256") != state_sha256:
            audit.error(
                "review.state", "review.state_sha256", "does not match state content"
            )
        if review.get("verdict") not in {"approve", "reject"}:
            audit.error("review.verdict", "review.verdict", "must be approve or reject")
        if review.get("verdict") == "reject":
            audit.error(
                "review.reject", "review.verdict", "review rejected the retrieval state"
            )

    ready = (
        not audit.errors
        and bool(decision_statuses)
        and all(status == "covered" for status in decision_statuses.values())
    )
    details = {
        "state_sha256": state_sha256,
        "decision_statuses": dict(sorted(decision_statuses.items())),
        "index": index_meta,
        "review_sha256": (
            sha256_file(review_path) if review_path and review_path.is_file() else None
        ),
        "receipt_sha256s": dict(sorted(receipt_sha256s.items())),
    }
    return state, details, audit, ready


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser(
        prog="retrieval_state",
        allow_abbrev=False,
        description=__doc__,
    )
    result.add_argument("state")
    result.add_argument("--review")
    result.add_argument("--receipt")
    result.add_argument("--require-ready", action="store_true")
    return result


def main(argv: list[str] | None = None) -> int:
    try:
        args = parser().parse_args(sys.argv[1:] if argv is None else argv)
        state_path = Path(args.state).expanduser().resolve()
        review_path = Path(args.review).expanduser().resolve() if args.review else None
        _, details, audit, ready = validate_state(state_path, review_path)
        if args.require_ready and not ready and not audit.errors:
            audit.error(
                "state.not_ready", "state.decisions", "all decisions must be covered"
            )
        if args.receipt:
            if not ready or audit.errors:
                audit.error(
                    "receipt.not_ready",
                    "--receipt",
                    "ready receipt requires a ready state",
                )
            else:
                atomic_create_json(
                    Path(args.receipt),
                    {
                        "schema_version": READY_SCHEMA,
                        "state": str(state_path),
                        **details,
                    },
                )
        payload = {
            "ok": not audit.errors,
            "ready": ready and not audit.errors,
            "errors": audit.errors,
            "warnings": [],
            **details,
        }
        print(json.dumps(payload, ensure_ascii=False, indent=2))
        return 0 if not audit.errors else 1
    except (OSError, ValueError, json.JSONDecodeError, AnnotationError) as exc:
        print(
            json.dumps(
                {"error": {"type": exc.__class__.__name__, "message": str(exc)}},
                ensure_ascii=False,
            ),
            file=sys.stderr,
        )
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
