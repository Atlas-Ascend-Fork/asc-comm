---
name: asc-comm-query-find-apis
description: 检索 asc-comm 中带 OKF 标注的 Jetty / asccomm_work_queue 公开 API、指南与样例知识。用户询问接口声明、参数语义、提交与完成语义、架构边界、配套接口，或按方法名/override_id/profile 定位接口时使用。头文件 Doxygen 注释是唯一真源，实时扫描 include/，不建 SQLite 索引。
---

# asc-comm API 查询

本 Skill 只读消费仓内标注资源，不修改 `docs/`、`include/` 或 `examples/`。
索引是派生数据，默认写入 `.cache/knowledge-index.json`，不提交仓库。

## 适用分工

| 查询需求 | 使用路径 |
| --- | --- |
| Jetty / asccomm_work_queue API 声明、重载、参数语义、提交与完成语义、架构边界 | 本 Skill 的 `search` / `lookup` / `catalog` |
| 队列深度、WQE 尺寸、传输上限、协议支持等硬件事实 | 改查 [asc-comm-query-find-hardware-facts]($ASC_WORKSPACE/.asc_harness/resources/asc-comm/skills/asc-comm-query-find-hardware-facts/SKILL.md) |
| 指南、最佳实践、样例的中文语义 | 本 Skill 的 `docs` 子命令 |

## 推荐查询流程

在挂载后的工作区根目录执行（`ASC_WORKSPACE` 指向 asc-harness 工作区）：

```bash
API_Q=$ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/scripts/access.py
python3 $API_Q status
python3 $API_Q catalog [--model simd|simt] [--profile <id>] [--format text|json]
python3 $API_Q search doorbell [--model simd] [--api 'write_*'] [--profile jetty_write] [--k 5]
python3 $API_Q lookup wq.simd.write_nbi [--read]
python3 $API_Q docs 延迟提交
python3 $API_Q read docs/zh/api/aicore/asccomm_work_queue/drain.md
python3 $API_Q outline docs/zh/api/aicore/asccomm_work_queue/simt_urma_jetty.md
API_K=$ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/scripts
python3 $API_K/knowledge.py discover
python3 $API_K/knowledge.py search --query '超时' --match text
```

复杂任务（算子实现、故障诊断、性能优化）把检索过程绑定到决策：每次查询用 `--decision` 绑定决策 id、`--receipt` 落盘哈希回执；
全部查询完成后，用 `retrieval_state.py` 校验证据链并生成 ready 回执；结论落地后，用 `retrieval_outcome.py` 把实际观测结果与 ready 回执绑定。

```bash
AUDIT=$ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/scripts
python3 $AUDIT/knowledge.py search --query drain --decision d1 --receipt /tmp/audit/r1.json --json
python3 $AUDIT/retrieval_state.py /tmp/audit/state.json --require-ready --receipt /tmp/audit/ready.json
python3 $AUDIT/retrieval_outcome.py /tmp/audit/manifest.json --require-complete --receipt /tmp/audit/outcome.json
```

轻量 API 问答不需要创建审计文件；审计只对需要留痕的复杂任务生效。

结构化过滤：`--api` 支持方法名、完整 `override_id` 或末段，支持 `*` 通配；
`--profile` 按 profile id 过滤；`--header` 按头文件路径子串过滤。三者可单独使用或与关键词组合。

未命中时 `lookup` 返回 `mode: not_found` 和改写建议，退出码为 3。

`lookup` / `search` 的每条结果都带源码位置：

```json
{
  "path": "include/aicore/asccomm_work_queue/asccomm_work_queue.h",
  "location": "include/aicore/asccomm_work_queue/asccomm_work_queue.h:163-186",
  "start_line": 163,
  "end_line": 186,
  "rule_ref": ".asc_harness/modules/apis/references/jetty-api-rule.md#L43"
}
```

`lookup --read` 按同一区间返回带行号的源码切片，并附 `read_offset` / `read_limit` 供按需续读。
CJK 查询会自动附带文档小节命中（`doc_hits`）；需要中文语义时用 `docs` 子命令。

`docs` 命中给出位置后，用 `read <path> [--start-line N] [--sha256 H]` 分页读取正文；
续读必须带上一页返回的 `file_sha256`，内容变化会报错并要求从第 1 行重读。

## 标注与校验

文档侧 OKF 头由 `annotate_docs.py` 从 Doxygen 标注生成，已带头的页面跳过：

```bash
python3 $API_K/annotate_docs.py           # dry-run
python3 $API_K/annotate_docs.py --write   # 写回
```

标注格式见 [references/annotation-format.md]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/references/annotation-format.md)，
字段契约见 [schema/jetty-api-schema.json]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/schema/jetty-api-schema.json) 与
[references/jetty-api-rule.md]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/references/jetty-api-rule.md)。
按问题选命令、参数组合与结果读法见 [references/query-guide.md]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/references/query-guide.md)。
按问题选一个主要模式，见 [模式总览]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/modes/README.md)：

- 还没确定具体接口：走 [API 选型]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/modes/api-selection/MODE.md)，确定执行模型 → 操作类型 → 数据形态 → 提交时机。
- 要实现通信算子：走 [算子实现]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/modes/operator-implementation/MODE.md)，先定类级契约与布局，再核对容量约束。
- 调用报错或挂死：走 [故障诊断]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/modes/failure-diagnosis/MODE.md)，按接口契约 → 硬件约束 → 调用序列三层排查。
- 时延或带宽不达标：走 [性能优化]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/modes/performance-optimization/MODE.md)，先定位瓶颈层再查对应规格。
- 概念或能力边界问题：走 [技术问答]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/modes/operator-qa/MODE.md)，先区分概念题与契约题。

平台与架构号的对应关系见[平台识别]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/references/platform-identification.md)；
复杂任务的检索与补证顺序见[查询工作流]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/references/query-workflows.md)。

`schema` 决定每个 profile 的必填/禁止字段。每条 public 声明需 `@override_id`、`@archs`、`@ingroup`；
profile 决定其余必填/禁止字段（如 `jetty_write` 必填 `publish_mode` / `completion` / `wqe_cost`）。
`@completion` 用 `主值[:子值]` 同时表达完成方式与通知机制；副作用与注意事项复用 Doxygen 原生 `@note`。

**只有 `include/` 下的 public 声明算对外接口**。`private:` / `protected:` 成员自动跳过，
`src/` 下的实现不参与索引。

修改标注后运行：

```bash
python3 $API_Q lint
python3 $API_Q eval
python3 $API_Q test
```

`api_lint.py` 校验 profile 字段契约、ID 唯一性、架构号合法性、枚举取值、`@paired_api` 引用可解析、
内部符号不泄露。`eval_retrieval.py` 报告 recall@k 与 MRR。

`knowledge.py lint` 校验文档 OKF 头与 `dependencies[].override_id` 关联，`coverage` 按目录报告缺口，
`discover` 列出索引真实覆盖；索引带源文件指纹，源文件变化后查询会报 stale。

## 交接契约

- 输入字段 目标架构（架构号如 3510）、接口查询目标（具名 API 或 override_id 或功能关键词或结构化过滤条件）、调用场景（可选的 profile 与头文件路径）
- 输出字段 命中接口清单（api_name 与 override_id 及所属 Profile）、声明与注释切片（头文件相对路径与行号范围及 L0/L2 契约）、常驻规则引用（rule_ref）、缺口说明（未命中接口或版本缺失提示）
- 公共契约来源 `include/` 下头文件的 Doxygen 结构标注与 `schema/jetty-api-schema.json`
- 契约版本 随来源（目标 asc-comm 提交号与标注 schema 版本）

## 独立验收

- 输入 目标架构、具名接口或检索条件，以及本地 asc-comm 检出。
- 交付 实际执行的只读命令、命中的 override_id 与头文件路径及行号、基于真实声明切片提取的签名与契约结论，以及对应 rule_ref。
- 缺项 目标架构或接口未命中时，明确报告已检索条件与改写建议。
- 边界 只读查询；不替代硬件事实库、不扫描 `src/` 实现、不索引 `private`/`protected` 成员；本 Skill 不调用其他 Skill。

## 评测分层

对齐 asc-devkit 的做法，评测分三层，前两层进 CI，第三层人工或 LLM 判定：

| 层 | 文件 | 断言什么 | 怎么跑 |
| --- | --- | --- | --- |
| 检索层 | `evals/retrieval.json` | 问题能否命中正确的 `override_id`；结构化过滤的总数是否准确 | `access.py eval` |
| 文档检索层 | `evals/doc_retrieval.json` | 中文语义查询能否把目标文档页排到首位 | `evals/run_doc_eval.py` |
| 问题层 | 硬件事实库的 `.asc_harness/modules/facts/tests/questions.json` | 自然语言问题对应的具体数值和出处行号是否正确 | 硬件事实 Skill 的 `query.py check` + 单测 |
| 端到端 | `evals/end_to_end.json` | 模型实际调用工具后，回答是否包含关键事实并正确溯源 | 人工或 LLM 判定 |

检索层通过不代表事实正确：recall=1.0 只说明"找到了"，问题层才验证"找到的数值对不对"。

`evals/run_doc_eval.py` 跑文档层检索评测（中文术语 → 英文标识符映射后的排序质量）。
`evals/run_e2e.py` 校验端到端用例结构并对可执行意图做真实冒烟（10 条用例全跑），语义正确性仍需人工或 LLM 判定。
仓库根目录 `bash check.sh` 是提交前的统一门禁，串起全部检查。
