-- ----------------------------------------------------------------------------------------------------------
-- Copyright (c) 2026 Huawei Technologies Co., Ltd.
-- This program is free software, you can redistribute it and/or modify it under the terms and conditions of
-- CANN Open Software License Agreement Version 2.0 (the "License").
-- Please refer to the License for details. You may not use this file except in compliance with the License.
-- THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR
-- IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
-- See LICENSE in the root of the software repository for the full text of the License.
-- ----------------------------------------------------------------------------------------------------------

-- ============================================================================
-- asc-comm 通信硬件事实库 · 数据校验
-- ============================================================================
-- 每一段以 “-- check: 名称” 开头，后面是一条必须返回 0 行的 SELECT。
-- 任何一行输出都表示校验没有通过：第一列是校验名称，第二列是出问题的记录。
--
-- 这里的校验补充 schema.sql 的外键与 CHECK：查的是跨表关系与口径一致性。
-- ============================================================================

-- check: 规格必须登记来源，且 verified 的规格必须给出可复核的行号
SELECT 'spec-source-required' AS check_name, s.spec_key AS detail
  FROM spec_value s
 WHERE s.source_key IS NULL
    OR (s.evidence = 'verified' AND (s.source_line IS NULL OR s.source_quote IS NULL));

-- check: 数值型规格必须非负，且 value_numeric 与 value_text 不能同时为空
SELECT 'spec-value-consistent' AS check_name, s.spec_key AS detail
  FROM spec_value s
 WHERE (s.value_numeric IS NOT NULL AND s.value_numeric < 0)
    OR (s.value_numeric IS NULL AND s.value_text IS NULL);

-- check: 架构必须登记 dav_name
SELECT 'arch-dav-required' AS check_name, a.arch AS detail
  FROM npu_arch a
 WHERE a.dav_name IS NULL OR a.dav_name = '';

-- check: 特性支持为 supported 时必须有行号；unknown 时不得标 verified
SELECT 'feature-evidence-consistent' AS check_name, f.arch || '/' || f.feature_key AS detail
  FROM arch_feature f
 WHERE (f.support = 'supported' AND f.source_line IS NULL)
    OR (f.support = 'unknown' AND f.evidence = 'verified');

-- check: 约束必须登记来源
SELECT 'constraint-source-required' AS check_name, k.constraint_key AS detail
  FROM hardware_constraint k
 WHERE k.source_key IS NULL;

-- check: 覆盖率视图与基表行数一致
SELECT 'coverage-consistent' AS check_name, kind || '/' || arch AS detail
  FROM v_domain_coverage
WHERE (kind = 'spec' AND "rows" <> (SELECT COUNT(*) FROM spec_value WHERE arch = v_domain_coverage.arch))
    OR (kind = 'constraint' AND "rows" <> (SELECT COUNT(*) FROM hardware_constraint WHERE arch = v_domain_coverage.arch))
    OR (kind = 'feature' AND "rows" <> (SELECT COUNT(*) FROM arch_feature WHERE arch = v_domain_coverage.arch))
    OR (kind = 'path' AND "rows" <> (SELECT COUNT(*) FROM data_path WHERE arch = v_domain_coverage.arch))
    OR (kind = 'change' AND "rows" <> (SELECT COUNT(*) FROM arch_change WHERE from_arch = v_domain_coverage.arch))
    OR (kind = 'conflict' AND "rows" <> (SELECT COUNT(*) FROM doc_conflict WHERE arch = v_domain_coverage.arch));

-- check: 数据通路的源与目的不能相同，via 状态必须给出中转组件
SELECT 'path-consistent' AS check_name, p.path_key AS detail
  FROM data_path p
 WHERE p.src_key = p.dst_key
    OR (p.status = 'via' AND p.via_key IS NULL)
    OR (p.status <> 'via' AND p.via_key IS NOT NULL);

-- check: 架构变更的源与目的不能相同，verified 必须给出可复核的行号
SELECT 'change-consistent' AS check_name, c.change_key AS detail
  FROM arch_change c
 WHERE c.from_arch = c.to_arch
    OR (c.evidence = 'verified' AND (c.source_line IS NULL OR c.source_quote IS NULL));

-- check: 文档分歧的两份来源不能相同
SELECT 'conflict-consistent' AS check_name, f.conflict_key AS detail
  FROM doc_conflict f
 WHERE f.source_a = f.source_b;

-- check: 每个已登记的来源至少被一条事实引用，避免留下无法追溯的空来源
SELECT 'source-referenced' AS check_name, d.source_key AS detail
  FROM source_document d
 WHERE d.source_key NOT IN (SELECT source_key FROM spec_value WHERE source_key IS NOT NULL)
   AND d.source_key NOT IN (SELECT source_key FROM hardware_constraint WHERE source_key IS NOT NULL)
   AND d.source_key NOT IN (SELECT source_key FROM arch_feature WHERE source_key IS NOT NULL)
   AND d.source_key NOT IN (SELECT source_key FROM data_path WHERE source_key IS NOT NULL)
   AND d.source_key NOT IN (SELECT source_key FROM arch_change WHERE source_key IS NOT NULL)
   AND d.source_key NOT IN (SELECT source_a FROM doc_conflict)
   AND d.source_key NOT IN (SELECT source_b FROM doc_conflict);
