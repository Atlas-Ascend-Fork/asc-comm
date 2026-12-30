# 数据文件

数据保存在这里，一张表一个 CSV，按领域分目录。`schema.sql` 定义表结构，`build_db.py` 把 CSV 装进 SQLite 并校验，`query.py` 负责查询。改数据只改 CSV，不手工改数据库。

## 写法约定

**用自然键，不用编号。** CSV 里写架构号（`3510`）、组件的 `node_key`（`SQ`、`CQ`、`WQE`）、来源的 `source_key`、指标与条件编码。业务编码直接作为 TEXT 主键，不出现代理 id。

**每条事实必须有出处。** `provenance/source_document.csv` 登记来源文档与仓库路径，事实表通过 `source_key` + `source_quote` 引用。`source_quote` 摘录原文，是事实的主锚点；`source_line` 只是加速定位的提示，源码改动导致行号漂移时，复核会按摘录在全文重新定位，不因行号变化判定事实失效。只有存在性声明（如某架构支持某 opcode）没有可摘录的原句，才以行号为唯一锚点，此时要求该行号在范围内且该行有内容。

**条件显式化。** 规格在什么前提下成立（如 `protocol_ub_ctp`、`exec_model_simt`）写进 `spec/spec_condition.csv`，不塞进备注列。

**缺失≠零。** 查不到表示"来源未记载"，`value_numeric` 留空、`value_text` 写明原因（如 `runtime`），不写 0 值占位。

## 表与文件对应

| 目录 | 文件 | 对应的表 | 内容 |
| --- | --- | --- | --- |
| `identity/` | `npu_arch.csv` | `npu_arch` | 架构号、dav 名、代表产品 |
| `topology/` | `component.csv` | `component` | 通信组件树 |
| `vocabulary/` | `metric.csv` | `metric` | 指标编码，如 `wqebb_size`、`max_sges` |
| | `condition.csv` | `condition` | 条件编码 |
| `spec/` | `spec_value.csv` | `spec_value` | 规格数值 |
| | `spec_condition.csv` | `spec_condition` | 规格生效条件 |
| `constraint/` | `hardware_constraint.csv` | `hardware_constraint` | 硬件约束 |
| | `constraint_api.csv` | `constraint_api` | 约束到 `override_id` 的关联 |
| `feature/` | `feature.csv` | `feature` | 特性编码 |
| | `arch_feature.csv` | `arch_feature` | 各架构支持情况 |
| `path/` | `data_path.csv` | `data_path` | 存储单元之间的数据通路 |
| `change/` | `arch_change.csv` | `arch_change` | 跨架构迁移变更 |
| `caveat/` | `doc_conflict.csv` | `doc_conflict` | 文档之间的分歧登记 |
| `provenance/` | `source_document.csv` | `source_document` | 来源清单 |

`schema_meta`、`data_dictionary` 构建时生成，无需数据文件。

`path/`、`change/`、`caveat/` 目前是带表头的空 CSV：表结构已就位，后续填充只改 CSV，
不需要改 schema 或构建脚本。`query.py discover` 的 `v_domain_coverage` 会把这些领域
显示为 0 行，用来区分"未登记"与"已登记为空"。

## 新增一条事实

1. 在 `provenance/source_document.csv` 登记来源（已有则复用）。
2. 如需新指标或条件，先补 `vocabulary/`。
3. 在 `spec/spec_value.csv` 加一行，`spec_key` 用 `<架构>-<含义>` 的稳定命名，`source_quote` 摘录原文（必填，事实的主锚点），`source_line` 写当前源文件行号（仅用于加速定位）。
4. 如有限定前提，在 `spec/spec_condition.csv` 加关联行。
5. 跑 `python3 build_db.py --force`，构建会执行全部校验。
