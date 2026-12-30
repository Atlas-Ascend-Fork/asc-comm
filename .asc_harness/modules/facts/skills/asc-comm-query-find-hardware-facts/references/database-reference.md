# 数据库结构参考

表和字段的权威定义在 `schema.sql` 的注释里，运行 `query.py dictionary --table <表名>`
可以直接查。本文说明表之间怎么关联、常用 JOIN 怎么写。

## 实体关系

```
npu_arch (arch)
    ├── component (node_key, parent_key)          组件树，自引用
    ├── spec_value (spec_key) ──┬── spec_condition ── condition
    │                           └── source_document
    ├── hardware_constraint ──┬── constraint_api ── override_id (include/ 的标注)
    │                          └── source_document
    ├── arch_feature ── feature
    ├── data_path ──┬── component (src/dst/via)
    │               └── source_document
    ├── arch_change ── source_document
    └── doc_conflict ── source_document (source_a / source_b)

v_spec            = spec_value ⨝ component ⨝ metric ⨝ source_document
v_constraint      = hardware_constraint ⟕ component ⨝ source_document
v_data_path       = data_path ⨝ component(src) ⨝ component(dst) ⟕ component(via) ⨝ source_document
v_arch_change     = arch_change ⨝ source_document
v_doc_conflict    = doc_conflict ⨝ source_document(a) ⨝ source_document(b)
v_coverage        = 各领域按架构计数（只列有数据的行）
v_domain_coverage = 每个架构 × 六个领域（未登记显示 0）
```

## 常用查询

### 某个接口涉及的全部硬件约束

```sql
SELECT k.constraint_key, k.category, k.summary, k.rationale, k.evidence,
       sd.path AS source_path, k.source_line
  FROM hardware_constraint k
  JOIN constraint_api ca ON ca.constraint_key = k.constraint_key
  JOIN source_document sd ON sd.source_key = k.source_key
 WHERE ca.override_id = 'wq.simt.ring_doorbell'
 ORDER BY k.category, k.constraint_key
```

### 某个组件下的全部规格（含生效条件）

```sql
SELECT s.spec_key, s.metric, s.value_numeric, s.value_text, s.unit, s.evidence,
       GROUP_CONCAT(sc.condition_key, '+') AS conditions,
       sd.path AS source_path, s.source_line
  FROM spec_value s
  LEFT JOIN spec_condition sc ON sc.spec_key = s.spec_key
  JOIN source_document sd ON sd.source_key = s.source_key
 WHERE s.arch = '3510' AND s.component_key = 'SQ'
 GROUP BY s.spec_key
 ORDER BY s.metric
```

### 两个架构在同一条件下的规格对比

```sql
SELECT a.metric,
       MAX(CASE WHEN a.arch = '3510' THEN a.value_text END) AS arch_3510,
       MAX(CASE WHEN a.arch = '2201' THEN a.value_text END) AS arch_2201,
       GROUP_CONCAT(DISTINCT sc.condition_key) AS conditions
  FROM spec_value a
  LEFT JOIN spec_condition sc ON sc.spec_key = a.spec_key
 WHERE a.arch IN ('3510', '2201')
 GROUP BY a.metric, sc.condition_key
ORDER BY a.metric
```

`query.py compare --a 3510 --b 2201` 是这条 SQL 的封装，并且会额外列出
「只有一边登记」的规格。

注意：Jetty / asccomm_work_queue 只在 3510 上提供，2201 没有 Jetty 规格数据。
因此这条对比对 2201 会返回「只有 3510 登记」的结果，这是预期行为，表示该架构
不支持 Jetty，而不是数据缺失。2201 的 Jetty 结论查 `arch_feature`（`protocol_ub_ctp`
为 `unsupported`）和 `arch_change`（`jetty-api-availability`）。

### 证据等级分布

```sql
SELECT 'spec' AS kind, arch, evidence, COUNT(*) AS n FROM spec_value GROUP BY arch, evidence
UNION ALL
SELECT 'constraint', arch, evidence, COUNT(*) FROM hardware_constraint GROUP BY arch, evidence
UNION ALL
SELECT 'feature', arch, evidence, COUNT(*) FROM arch_feature GROUP BY arch, evidence
ORDER BY kind, arch, evidence
```

### 未登记事实的组件

```sql
SELECT c.node_key, c.name, c.component_type,
       (SELECT COUNT(*) FROM spec_value s WHERE s.component_key = c.node_key) AS specs,
       (SELECT COUNT(*) FROM hardware_constraint k WHERE k.component_key = c.node_key) AS constraints
  FROM component c
 WHERE c.node_key NOT IN (SELECT component_key FROM spec_value)
 ORDER BY c.node_key
```

## 注意事项

- `value_numeric` 是 REAL，`runtime` 这类非数值事实会留空，用 `value_text` 判断。
- `source_line` 从 1 开始，指源文件的物理行号，不是相对偏移。
- `condition` 表的 `always` 表示不依赖协议或执行模型；未关联任何条件的规格在
  `spec_condition` 里没有行，语义上等同 `always`，但为了 `compare` 的归组一致性，
  新增规格时应显式登记 `always`。
