# 维护手册

本文说明怎样新增、修改和校验事实库数据。

## 新增一条规格

1. 在 `data/provenance/source_document.csv` 登记来源（已有则复用）。`path` 写仓库内相对路径，
   `doc_kind` 取 `source-constant` / `source-assert` / `api-doc` / `guide` / `sample`。
2. 如需新指标或条件，先补 `data/vocabulary/`。
3. 在 `data/spec/spec_value.csv` 加一行。`spec_key` 用 `<架构>-<含义>` 的稳定命名，
   `source_line` 写源文件行号，`source_quote` 摘录原文。
4. 如有限定前提，在 `data/spec/spec_condition.csv` 加关联行。
5. 在 `data/constraint/constraint_api.csv` 补约束与接口的关联（如果这条规格影响某个 API）。
6. 跑 `python3 query.py build --force`，构建会执行全部校验。

## 新增一条约束

`hardware_constraint.csv` 的 `category` 取值：`capacity` / `publish` / `ordering` / `lifetime`。
`summary` 写约束内容，`rationale` 写为什么有这条约束。

约束必须通过 `constraint_api.csv` 挂到具体的 `override_id` 上。构建时会实时扫描 `include/`
校验这些 ID 仍然存在，接口改名或删除后构建会失败并指出失效的条目。

## 新增一个架构

按 `identity → topology → vocabulary → spec → constraint → feature` 的顺序补 CSV。
`npu_arch.csv` 必须登记 `dav_name`，`checks.sql` 会校验。

## 填充预留领域

`path/`、`change/`、`caveat/` 目前是带表头的空 CSV。填充时：

- `data_path.csv`：`status` 取 `direct` / `via` / `unsupported`。`via` 必须给 `via_key`，
  其他状态必须留空。`src_key` 与 `dst_key` 不能相同。
- `arch_change.csv`：`impact` 取 `removed` / `unsupported` / `restricted` / `affected`。
  `verified` 必须给 `source_line` 和 `source_quote`。
- `doc_conflict.csv`：`resolution` 取 `adopt_a` / `adopt_b` / `union` / `pending`。
  `source_a` 与 `source_b` 不能相同。

填充后需要同步更新 `tests/questions.json` 里对应问题的预期（F09 / F10 / F11 目前断言“未命中”）。

## 校验

```bash
python3 query.py check          # 对已有数据库跑全部校验
python3 query.py build --force  # 重建并校验
```

构建时依次执行：外键检查 → `PRAGMA integrity_check` → `checks.sql` 全部规则 → API 引用检查。

`checks.sql` 里每一段以 `-- check: 名称` 开头，后面是一条必须返回 0 行的 SELECT。
任何一行输出都表示校验没有通过。

## 目录

```
modules/facts/
├── bundle.json             Bundle 契约（facts.v1）
├── schema.sql              表结构与数据字典来源
├── checks.sql              构建后校验
├── build_db.py             CSV → SQLite
├── query.py                查询入口（15 个子命令）
├── data/                   一张表一个 CSV
├── docs/                   建模、使用、维护说明
└── tests/                  单元测试与问题集
```
