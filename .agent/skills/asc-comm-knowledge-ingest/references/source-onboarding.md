# 新来源接入

首次把一份源码、文档或人工材料纳入知识库时走本流程。已接入来源在同一分支上推进走[增量同步](incremental-sync.md)。

## 判断来源类型

| 来源类型 | 处理方式 | 落点 |
| --- | --- | --- |
| `include/` 下的公开头文件 | 补 Doxygen 结构标注（`@override_id` / `@archs` / profile 字段） | 头文件本身，索引自动派生 |
| `docs/` 下的 API 页 | 用 `annotate_docs.py` 生成 OKF slim 头 | 文档页本身 |
| 源码常量 / `static_assert` | 登记为事实库规格或约束 | `.asc_harness/modules/facts/data/{spec,constraint}/` |
| 指南、最佳实践 | 用 `knowledge_ingest.py create` 建卡 | `docs/zh/guide/` 下 |
| 样例代码 | 加成对 `//! [override_id]` marker | 样例文件本身 |

## 接入步骤

1. **确认边界**：当前只做 Jetty 层（`asccomm_work_queue`）。其他层按约定不标注，不要顺手扩展。
2. **登记来源**：在 `.asc_harness/modules/facts/data/provenance/source_document.csv` 增加一行，`source_key` 全局唯一，`path` 必须是仓库相对路径。
3. **逐条录入**：每条事实带 `evidence`（verified / partial / unverified）、`source_key`、`source_line`、`source_quote`。verified 必须给出可逐字复核的行号与原文。
4. **验证来源**：`python3 <hw>/query.py sources --verify-root .` 必须 100% 通过。
5. **跑门禁**：`bash check.sh`。

## 证据等级判定

- `verified`：源码 `constexpr` / `static_assert` 或对外 API 注释明确记载，可逐字复核。
- `partial`：有来源，但属于推导值或口径不全（如运行时从 channel 读取的值）。
- `unverified`：来源之间矛盾，或没有可复核出处。

不要为了凑数把 partial 写成 verified。事实库的价值在于每条都能回溯。
