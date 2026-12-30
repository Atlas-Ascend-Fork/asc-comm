# `modules/apis/` — Jetty API 查询

实时解析 `include/` 下 Jetty / asccomm_work_queue 公开头文件的声明与 Doxygen 标注，不建 SQLite 索引。头文件注释是唯一真源，接口签名变化后无需同步任何映射表。

## 目录

| 路径 | 内容 |
| --- | --- |
| [`scripts/access.py`](scripts/access.py) | 统一 CLI：`status` / `catalog` / `search` / `lookup` / `docs` / `read` / `outline` / `rules` / `lint` / `eval` / `test` / `facts` |
| [`scripts/api_scanner.py`](scripts/api_scanner.py) | 头文件扫描与声明解析 |
| [`scripts/api_lint.py`](scripts/api_lint.py) | profile 字段契约、ID 唯一性、架构号、枚举、`@paired_api` 引用校验 |
| [`scripts/knowledge.py`](scripts/knowledge.py) | 文档 OKF 头校验、派生索引、覆盖报告与文档检索 |
| [`scripts/retrieval_state.py`](scripts/retrieval_state.py) · [`retrieval_outcome.py`](scripts/retrieval_outcome.py) | 决策级检索审计链 |
| [`schema/jetty-api-schema.json`](schema/jetty-api-schema.json) | profile 必填 / 禁止字段契约 |
| [`references/`](references/) | 标注格式、API 规则表、查询指南、平台识别、查询工作流 |
| [`modes/`](modes/README.md) | 按问题类型的查询模式：API 选型、算子实现、故障诊断、性能优化、技术问答 |
| [`evals/`](evals/) | 检索评测、文档检索评测、端到端冒烟 |
| [`tests/`](tests/) | 扫描器、检索审计、信任分层单测 |

配套 Skill：[`asc-comm-query-find-apis`](../skills/query/asc-comm-query-find-apis/SKILL.md)。

## 常用命令

```sh
API=.asc_harness/modules/apis/scripts/access.py
python3 $API status
python3 $API catalog [--model simd|simt] [--profile <id>] [--format text|json]
python3 $API search doorbell [--api 'write_*'] [--profile jetty_write] [--k 5]
python3 $API lookup wq.simd.write_nbi [--read]
python3 $API docs 延迟提交
python3 $API read docs/zh/api/aicore/asccomm_work_queue/drain.md
python3 $API facts specs --arch 3510 --metric sq_depth
python3 $API lint && python3 $API eval && python3 $API test
```

## 边界

- 只扫 `include/` 下的 public 声明；`private:` / `protected:` 成员与 `src/` 实现不参与。
- 只标注 Jetty 层；Jetty 2201 不支持。
- 查询结果的 `rule_ref` 指向 [`references/jetty-api-rule.md`](references/jetty-api-rule.md) 的具体表格行。
