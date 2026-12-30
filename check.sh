#!/usr/bin/env bash
# ----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software: you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License").
# Please refer to the License for details. You may not use this file except in compliance with the License.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
# INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
# See LICENSE in the root of the software repository for the full text of the License.
# ----------------------------------------------------------------------------------------------------------
#!/usr/bin/env bash
# asc-comm 知识资源统一质量门禁。
# 退出码：0 全部通过；1 至少一项失败；2 环境/脚本不可用。
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT" || exit 2

API=.asc_harness/modules/apis/scripts/access.py
KNOWLEDGE=.asc_harness/modules/apis/scripts/knowledge.py
HW=.asc_harness/modules/facts
LINT=.agent/skills/asc-comm-knowledge-lint/scripts/knowledge_lint.py
E2E=.asc_harness/modules/apis/evals/run_e2e.py
INGEST=.agent/skills/asc-comm-knowledge-ingest/scripts/knowledge_ingest.py
COVERAGE_GATE=.asc_harness/modules/apis/scripts/check_coverage.py
PY_COMPAT=.asc_harness/modules/apis/scripts/check_py_compat.py
DOCEVAL=.asc_harness/modules/apis/evals/run_doc_eval.py

failed=0
run() {
  local label="$1"
  shift
  if "$@" >/tmp/asc-comm-check.log 2>&1; then
    echo "PASS  $label"
  else
    echo "FAIL  $label"
    sed 's/^/      /' /tmp/asc-comm-check.log | tail -20
    failed=1
  fi
}

run "doc_index_build"  python3 "$KNOWLEDGE" build
run "api_contract"     python3 "$API" lint
run "retrieval_eval"   python3 "$API" eval
run "api_unit"         python3 "$API" test
run "retrieval_audit"  python3 -m unittest discover -s .asc_harness/modules/apis/tests -p 'test_retrieval_audit.py'
run "trust_tier"        python3 -m unittest discover -s .asc_harness/modules/apis/tests -p 'test_trust_tier.py'
run "doc_index"        python3 "$KNOWLEDGE" lint
run "index_verify"     python3 "$KNOWLEDGE" verify
run "doc_coverage"    python3 "$COVERAGE_GATE"
run "doc_retrieval"    python3 "$DOCEVAL"
run "hw_bundle"        python3 "$HW/check_bundle.py"
run "hw_checks"        python3 "$HW/query.py" check --json
run "hw_sources"       python3 "$HW/query.py" sources --verify-root .
run "hw_unit"          python3 -m unittest discover -s "$HW/tests" -p 'test_*.py'
run "unified_lint"     python3 "$LINT"
run "ruff"            ruff check .agent/skills .asc_harness
run "ruff_format"     ruff format --check .agent/skills .asc_harness
run "py_compat"       python3 "$PY_COMPAT"
run "nav_jetty_zh"    python3 "$INGEST" sync-indexes --path docs/zh/api/aicore/asccomm_work_queue --check
run "nav_jetty_en"    python3 "$INGEST" sync-indexes --path docs/en/api/aicore/asccomm_work_queue --check
run "provider_exports" python3 .asc_harness/provider.py exports
run "provider_unit"    python3 -m unittest discover -s .asc_harness/tests -p 'test_*.py'
run "e2e_smoke"        python3 "$E2E"

if [ "$failed" -ne 0 ]; then
  echo "RESULT FAIL"
  exit 1
fi
echo "RESULT PASS"
exit 0
