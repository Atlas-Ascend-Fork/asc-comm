-- ----------------------------------------------------------------------------------------------------------
-- Copyright (c) 2026 Huawei Technologies Co., Ltd.
-- This program is free software: you can redistribute it and/or modify it under the terms and conditions of
-- CANN Open Software License Agreement Version 2.0 (the "License").
-- Please refer to the License for details. You may not use this file except in compliance with the License.
-- THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED,
-- INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT, MERCHANTABILITY, OR FITNESS FOR A PARTICULAR PURPOSE.
-- See LICENSE in the root of the software repository for the full text of the License.
-- ----------------------------------------------------------------------------------------------------------
-- ----------------------------------------------------------------------------
-- asc-comm 通信硬件事实库 · 数据库模式
-- ----------------------------------------------------------------------------
-- 本文件是通信事实库唯一的结构定义，同时是数据字典：每张表上方有表级注释，
-- 每个字段行尾有字段注释。build_db.py 按本文件建库，并把注释抄录进
-- data_dictionary 表。
--
-- 阅读约定
--   主键      除 schema_meta 外，主键都是名为 <表名>_id 的整数。对外稳定可读的
--             标识是各表的 code、spec_key 等字段；data/ 下的 CSV 只写稳定标识。
--   证据      每张事实表都有 evidence、source_key、source_line 三列。
--               verified    源码 constexpr / static_assert 明确记载，可逐字复核
--               partial     有来源，但属于推导值或口径不全
--               unverified  来源之间矛盾或没有可复核出处
--   口径      数值一律换算成规范单位（字节、个），value_text 保留原文写法。
--   缺失≠零   查不到表示“来源未记载”，不写 0 值占位。
-- ----------------------------------------------------------------------------

-- 来源登记 ---------------------------------------------------------------
CREATE TABLE source_document (
  source_key    TEXT PRIMARY KEY,                -- 稳定短标识，如 asccomm-inner-def
  title         TEXT NOT NULL,                   -- 文档或源码文件标题
  doc_kind      TEXT NOT NULL CHECK (doc_kind IN
                 ('source-constant', 'source-assert', 'api-doc', 'guide', 'sample')), -- 来源类型
  repo          TEXT,                            -- 托管仓库名
  path          TEXT NOT NULL,                   -- 仓库内路径
  commit_hash   TEXT,                            -- 采集时的提交号
  notes         TEXT                             -- 备注
);

-- 架构 -------------------------------------------------------------------
CREATE TABLE npu_arch (
  arch          TEXT PRIMARY KEY,                -- 架构号，如 3510
  dav_name      TEXT,                            -- 编译器架构名，如 dav-3510
  product       TEXT,                            -- 代表产品名
  notes         TEXT                              -- 备注
);

-- 组件 -------------------------------------------------------------------
CREATE TABLE component (
  node_key      TEXT PRIMARY KEY,                -- 稳定标识，如 SQ、CQ、WQE
  name          TEXT NOT NULL,                   -- 中文名
  component_type TEXT NOT NULL,                  -- queue / descriptor / engine
  parent_key    TEXT REFERENCES component(node_key), -- 上级组件；空表示顶层
  description   TEXT                             -- 职责说明
);

-- 词表 -------------------------------------------------------------------
-- 指标词表：规格的度量维度。
CREATE TABLE metric (
  metric        TEXT PRIMARY KEY,                -- 指标编码，如 wqebb_size
  name          TEXT NOT NULL,                   -- 中文名
  dimension     TEXT NOT NULL,                   -- 量纲：data_size / count / data_rate
  description   TEXT                             -- 含义
);

-- 生效条件词表。
CREATE TABLE condition (
  condition_key TEXT PRIMARY KEY,                -- 条件编码，如 protocol_ub_ctp
  name          TEXT NOT NULL,                   -- 中文名
  description   TEXT                             -- 条件含义
);

-- 规格 -------------------------------------------------------------------
-- 规格数值：一条带来源的硬件事实。
CREATE TABLE spec_value (
  spec_key      TEXT PRIMARY KEY,                -- 稳定标识，如 3510-wqebb-size
  arch          TEXT NOT NULL REFERENCES npu_arch(arch), -- 所属架构
  component_key TEXT NOT NULL REFERENCES component(node_key), -- 所属组件
  metric        TEXT NOT NULL REFERENCES metric(metric), -- 指标编码
  value_numeric REAL,                            -- 规范单位下的数值
  value_text    TEXT,                            -- 原文写法
  unit          TEXT,                            -- 单位，如 B
  evidence      TEXT NOT NULL CHECK (evidence IN ('verified', 'partial', 'unverified')), -- 证据等级
  source_key    TEXT NOT NULL REFERENCES source_document(source_key), -- 来源编码
  source_line   INTEGER,                         -- 源文件行号
  source_quote  TEXT,                            -- 原文摘录
  notes         TEXT                              -- 备注
);

-- 规格生效条件：一条规格在什么协议或执行模型下成立。
CREATE TABLE spec_condition (
  spec_key      TEXT NOT NULL REFERENCES spec_value(spec_key), -- 规格编码
  condition_key TEXT NOT NULL REFERENCES condition(condition_key), -- 条件编码
  PRIMARY KEY (spec_key, condition_key)
);

-- 约束 -------------------------------------------------------------------
-- 硬件约束：容量、发布、顺序、生命周期方面的使用限制。
CREATE TABLE hardware_constraint (
  constraint_key TEXT PRIMARY KEY,               -- 稳定标识
  arch          TEXT NOT NULL REFERENCES npu_arch(arch), -- 所属架构
  component_key TEXT REFERENCES component(node_key), -- 主要组件；空表示跨组件
  category      TEXT NOT NULL,                   -- capacity / publish / ordering / lifetime
  summary       TEXT NOT NULL,                   -- 约束内容
  rationale     TEXT,                            -- 为什么有这条约束
  evidence      TEXT NOT NULL CHECK (evidence IN ('verified', 'partial', 'unverified')), -- 证据等级
  source_key    TEXT NOT NULL REFERENCES source_document(source_key), -- 来源编码
  source_line   INTEGER,                        -- 源文件行号
  source_quote  TEXT                            -- 原文摘录
);

-- 约束与接口的关联：constraint_key 通过 override_id 挂到已标注的 API。
CREATE TABLE constraint_api (
  constraint_key TEXT NOT NULL REFERENCES hardware_constraint(constraint_key), -- 约束编码
  override_id    TEXT NOT NULL,                  -- 对应 asc-comm API 的 override_id
  PRIMARY KEY (constraint_key, override_id)
);

-- 特性 -------------------------------------------------------------------
-- 特性词表：协议、操作码、执行模型。
CREATE TABLE feature (
  feature_key   TEXT PRIMARY KEY,                -- 特性编码，如 protocol_ub_ctp
  name          TEXT NOT NULL,                   -- 中文名
  description   TEXT                            -- 特性说明
);

-- 各架构的特性支持矩阵。
CREATE TABLE arch_feature (
  arch          TEXT NOT NULL REFERENCES npu_arch(arch), -- 架构号
  feature_key   TEXT NOT NULL REFERENCES feature(feature_key), -- 特性编码
  support       TEXT NOT NULL CHECK (support IN ('supported', 'unsupported', 'unknown')), -- 支持状态
  evidence      TEXT NOT NULL CHECK (evidence IN ('verified', 'partial', 'unverified')), -- 证据等级
  source_key    TEXT NOT NULL REFERENCES source_document(source_key), -- 来源编码
  source_line   INTEGER,                        -- 源文件行号
  notes         TEXT,                           -- 备注
  PRIMARY KEY (arch, feature_key)
);


-- 数据通路（预留） ---------------------------------------------------------
-- 存储单元之间的数据通路：能否直达、走哪条流水、方向与带宽口径。
CREATE TABLE data_path (
  path_key      TEXT PRIMARY KEY,                -- 稳定标识
  arch          TEXT NOT NULL REFERENCES npu_arch(arch), -- 所属架构
  src_key       TEXT NOT NULL REFERENCES component(node_key), -- 源组件
  dst_key       TEXT NOT NULL REFERENCES component(node_key), -- 目的组件
  status        TEXT NOT NULL CHECK (status IN ('direct', 'via', 'unsupported')), -- 直达 / 经中转 / 不支持
  via_key       TEXT REFERENCES component(node_key), -- 中转组件；直达时为空
  pipeline      TEXT,                            -- 流水线
  evidence      TEXT NOT NULL CHECK (evidence IN ('verified', 'partial', 'unverified')), -- 证据等级
  source_key    TEXT NOT NULL REFERENCES source_document(source_key), -- 来源编码
  source_line   INTEGER,                         -- 源文件行号
  source_quote  TEXT,                            -- 原文摘录
  notes         TEXT                             -- 备注
);

-- 架构 migration 变更（预留） ---------------------------------------------
-- 从一个架构迁移到另一个架构时，通信能力发生了什么变化。
CREATE TABLE arch_change (
  change_key    TEXT PRIMARY KEY,                -- 稳定标识
  from_arch     TEXT NOT NULL REFERENCES npu_arch(arch), -- 源架构
  to_arch       TEXT NOT NULL REFERENCES npu_arch(arch), -- 目标架构
  area          TEXT NOT NULL,                   -- 变更领域：queue / protocol / descriptor / doorbell
  summary       TEXT NOT NULL,                   -- 变更内容
  impact        TEXT NOT NULL CHECK (impact IN ('removed', 'unsupported', 'restricted', 'affected')), -- 影响类型
  evidence      TEXT NOT NULL CHECK (evidence IN ('verified', 'partial', 'unverified')), -- 证据等级
  source_key    TEXT NOT NULL REFERENCES source_document(source_key), -- 来源编码
  source_line   INTEGER,                         -- 源文件行号
  source_quote  TEXT,                            -- 原文摘录
  notes         TEXT                             -- 备注
);

-- 文档分歧登记（预留） ------------------------------------------------------
-- 来源文档之间说法不一致的地方，以及本库的取舍。
CREATE TABLE doc_conflict (
  conflict_key  TEXT PRIMARY KEY,                -- 稳定标识
  arch          TEXT NOT NULL REFERENCES npu_arch(arch), -- 所属架构
  topic         TEXT NOT NULL,                   -- 分歧主题
  source_a      TEXT NOT NULL REFERENCES source_document(source_key), -- 来源 A
  source_b      TEXT NOT NULL REFERENCES source_document(source_key), -- 来源 B
  statement_a   TEXT NOT NULL,                   -- 来源 A 的说法
  statement_b   TEXT NOT NULL,                   -- 来源 B 的说法
  resolution    TEXT NOT NULL CHECK (resolution IN ('adopt_a', 'adopt_b', 'union', 'pending')), -- 采信结论
  rationale     TEXT,                            -- 取舍理由
  notes         TEXT                             -- 备注
);

-- 元数据 -----------------------------------------------------------------
CREATE TABLE schema_meta (
  key           TEXT PRIMARY KEY,                -- 元数据键
  value         TEXT NOT NULL                    -- 元数据值
);

-- 数据字典：从本文件的表与字段注释生成，查询入口是 query.py dictionary。
CREATE TABLE data_dictionary (
  table_name    TEXT NOT NULL,                -- 表或视图名
  column_name   TEXT,                         -- 字段名；空串表示表级说明
  ordinal       INTEGER NOT NULL,             -- 字段序号；表级为 0
  comment       TEXT NOT NULL,                -- 注释原文
  PRIMARY KEY (table_name, column_name)
);

-- 视图 -------------------------------------------------------------------
-- 规格视图：把组件名、指标名、来源路径拼在一起，query.py specs 直接查这里。
CREATE VIEW v_spec AS
SELECT s.spec_key, s.arch, c.name AS component, s.component_key,
       m.name AS metric_name, s.metric, s.value_numeric, s.value_text, s.unit,
       s.evidence, sd.path AS source_path, s.source_line, s.source_quote, s.notes
FROM spec_value s
JOIN component c ON c.node_key = s.component_key
JOIN metric m ON m.metric = s.metric
JOIN source_document sd ON sd.source_key = s.source_key;

-- 约束视图：附带组件名与来源路径。
CREATE VIEW v_constraint AS
SELECT k.constraint_key, k.arch, c.name AS component, k.component_key, k.category, k.summary,
       k.rationale, k.evidence, sd.path AS source_path, k.source_line
FROM hardware_constraint k
LEFT JOIN component c ON c.node_key = k.component_key
JOIN source_document sd ON sd.source_key = k.source_key;

-- 覆盖率视图：按架构统计规格、约束、特性各有多少行。
CREATE VIEW v_coverage AS
SELECT 'spec' AS kind, arch, COUNT(*) AS rows FROM spec_value GROUP BY arch
UNION ALL
SELECT 'constraint', arch, COUNT(*) FROM hardware_constraint GROUP BY arch
UNION ALL
SELECT 'feature', arch, COUNT(*) FROM arch_feature GROUP BY arch
UNION ALL
SELECT 'path', arch, COUNT(*) FROM data_path GROUP BY arch
UNION ALL
SELECT 'change', from_arch, COUNT(*) FROM arch_change GROUP BY from_arch
UNION ALL
SELECT 'conflict', arch, COUNT(*) FROM doc_conflict GROUP BY arch;

-- 全领域覆盖率：对每个已登记架构列出六个领域的行数，未登记的领域显示 0。
-- 与 v_coverage 的区别：v_coverage 只列有数据的行，本视图用于回答"这个架构哪些领域还是空白"。
CREATE VIEW v_domain_coverage AS
WITH domains(kind) AS (
  VALUES ('spec'), ('constraint'), ('feature'), ('path'), ('change'), ('conflict')
)
SELECT a.arch, d.kind,
       CASE d.kind
         WHEN 'spec'      THEN (SELECT COUNT(*) FROM spec_value WHERE arch = a.arch)
         WHEN 'constraint' THEN (SELECT COUNT(*) FROM hardware_constraint WHERE arch = a.arch)
         WHEN 'feature'   THEN (SELECT COUNT(*) FROM arch_feature WHERE arch = a.arch)
         WHEN 'path'      THEN (SELECT COUNT(*) FROM data_path WHERE arch = a.arch)
         WHEN 'change'    THEN (SELECT COUNT(*) FROM arch_change WHERE from_arch = a.arch)
         WHEN 'conflict'  THEN (SELECT COUNT(*) FROM doc_conflict WHERE arch = a.arch)
       END AS rows
  FROM npu_arch a
 CROSS JOIN domains d;

-- 数据通路面：附带组件名与来源路径。
CREATE VIEW v_data_path AS
SELECT p.path_key, p.arch, s.name AS src, p.src_key, d.name AS dst, p.dst_key,
       p.status, v.name AS via, p.pipeline, p.evidence, sd.path AS source_path,
       p.source_line, p.source_quote, p.notes
  FROM data_path p
  JOIN component s ON s.node_key = p.src_key
  JOIN component d ON d.node_key = p.dst_key
  LEFT JOIN component v ON v.node_key = p.via_key
  JOIN source_document sd ON sd.source_key = p.source_key;

-- 架构变更视图：附带来源路径。
CREATE VIEW v_arch_change AS
SELECT c.change_key, c.from_arch, c.to_arch, c.area, c.summary, c.impact,
       c.evidence, sd.path AS source_path, c.source_line, c.source_quote, c.notes
  FROM arch_change c
  JOIN source_document sd ON sd.source_key = c.source_key;

-- 文档分歧视图：附带两份来源的路径。
CREATE VIEW v_doc_conflict AS
SELECT f.conflict_key, f.arch, f.topic, f.statement_a, f.statement_b, f.resolution,
       f.rationale, sa.path AS source_path_a, sb.path AS source_path_b, f.notes
  FROM doc_conflict f
  JOIN source_document sa ON sa.source_key = f.source_a
  JOIN source_document sb ON sb.source_key = f.source_b;
