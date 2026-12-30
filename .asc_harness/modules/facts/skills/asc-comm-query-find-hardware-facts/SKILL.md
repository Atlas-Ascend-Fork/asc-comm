---
name: asc-comm-query-find-hardware-facts
description: 查询昇腾 NPU 通信相关硬件事实并给出出处：队列深度、WQE/SGE 格式与容量、单次传输上限、协议与操作码支持、门铃与完成约束、架构迁移变化。规划通信 Buffer、核对 Jetty 接口边界或排查容量类故障时使用。
---

# 昇腾 NPU 通信硬件事实查询

本 Skill 与通信硬件事实真源（16 张表 + 7 个只读视图，CSV → SQLite）同 bundle 维护。
经 asc-harness 挂载后，事实库位于工作区 `.asc_harness/resources/asc-comm/`，
通过只读脚本查询，不凭记忆报数字。查询默认按数据指纹复用本地缓存，
首次查询缺失时自动构建。

## 统一只读查询入口

从工作区根目录调用（仓内等价路径为
`.asc_harness/modules/facts/query.py`）：

```bash
# 挂载后的工作区
python3 .asc_harness/resources/asc-comm/query.py <子命令>

# 仓内
python3 .asc_harness/modules/apis/scripts/access.py facts <子命令>
```

| 命令 | 用途 | 主要参数 |
| --- | --- | --- |
| `discover` | 总览：架构、覆盖率、组件、指标 | — |
| `specs` | 规格数值 | `--arch`、`--component`、`--metric`、`--evidence`、`--query` |
| `compare` | 并排比较两个架构的规格 | `--a`、`--b`、`--metrics`、`--diff-only` |
| `constraints` | 硬件约束与受影响接口 | `--arch`、`--component`、`--category`、`--api` |
| `features` | 特性支持矩阵 | `--arch`、`--feature` |
| `search` | 跨领域全文检索 | `--query` |
| `evidence` | 一条事实的出处 | `--key`、`--kind` |
| `sources` | 来源清单，可对照本地原文复核 | `--key`、`--verify-root` |
| `dictionary` | 表与字段字典 | `--table` |
| `sql` | 只读 SQL | SQL 语句 |
| `check` / `build` | 校验与重建（维护用） | — |

所有子命令支持 `--json` 和 `--database`。

第一次使用看 [references/quickstart.md](references/quickstart.md)；
按问题选命令与 SQL 写法见 [references/command-cookbook.md](references/command-cookbook.md)；
表关系与常用 JOIN 见 [references/database-reference.md](references/database-reference.md)；
领域划分与组件关系见 [references/model-overview.md](references/model-overview.md)。

## 回答硬约束

1. **带口径与证据等级**：同时给出条件与 `evidence`（`verified` / `partial` / `unverified`），
   区分"查不到"与"明确不支持"。
2. **条件显式化**：规格在什么协议/执行模型下成立，从 `spec_condition` 读取，不从备注推断。
3. **数值沿用原文 `value_text` 并附出处**：重要参数附 `source_path:source_line` 与 `source_quote`。
4. **只有 `include/` 下的 public 声明算对外接口**。`constraint_api` 引用的 `override_id`
   在构建时实时扫描 `include/` 校验。

## 交接契约

- 输入字段 目标架构（如 3510）、查询主题（资源规格或协议支持或约束）、接口查询目标（可选 override_id）
- 输出字段 硬件事实（数值与单位及口径）、适用范围（架构与条件）、采信与出处（证据等级与来源文档行号）
- 公共契约来源 本仓 `.asc_harness/modules/facts/` 通信硬件事实库（`facts.v1` 契约）
- 契约版本 随来源（`bundle.json` 声明的 `facts.v1` 与数据库指纹）

## 独立验收

- 输入 目标架构、查询条件及可读的本地事实库缓存（或可写缓存目录）。
- 交付 返回匹配的规格/约束/特性数值、单位、适用口径与可核对出处。
- 缺项 缓存不可用或本地事实库未命中时，明确报告已检索的条件与缺口，不推测未登记参数。
- 边界 只读查询，不修改源 CSV，不推测未记载参数；不承担 API 语义查询（改用 `asc-comm-query-find-apis`）。

## 数据与扩展

一张表一个 CSV，放在 `data/<领域>/`。新增事实按
`identity → topology → vocabulary → spec → constraint → feature` 的顺序补 CSV，
然后跑 `query.py build --force`。完整约定见 [数据文件说明](../../data/README.md)
与 [事实库说明](../../README.md)。

评测分三层：检索层与问题层进 CI，端到端由人工或 LLM 判定。
新增事实时，除了补 CSV，还要在 `.asc_harness/modules/facts/tests/questions.json` 补一条对应问题。
