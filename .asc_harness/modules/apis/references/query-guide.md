# API 查询指南

本指南面向 `scripts/access.py`，说明每类问题该用哪个命令、参数怎么组合、结果怎么读。
标注契约本身见 [jetty-api-rule.md](jetty-api-rule.md)，机读定义见
[`jetty-api-schema.json`](../schema/jetty-api-schema.json)。

## 1. 命令速查

以下命令在仓库根目录使用 `python3 .asc_harness/modules/apis/scripts/access.py`。

| 目的 | 命令 |
| --- | --- |
| 看布局、覆盖率和 schema 版本 | `status` |
| 看候选的可信度层级 | search 结果的 `trust_tier`：`human-reviewed` > `machine-confirmed` > `unverified`，仅影响排序 |
| 读机读契约 | `rules [--profile ID]` |
| 浏览接口目录 | `catalog [--model simd\|simt] [--profile ID] [--format text\|json]` |
| 关键词与结构化联合检索 | `search [QUERY] [--model M] [--arch A] [--api PAT] [--profile ID] [--header SUB] [--k N] [--format text\|json]` |
| 精确查重载并直出切片 | `lookup <api_name\|override_id> [--read]` |
| 中文语义查文档小节 | `docs <QUERY> [--k N]` |
| 分页读取选中文档 | `read <path> [--start-line N] [--sha256 H]` |
| 看文档标题骨架，决定读哪段 | `outline <path>` |
| 校验标注 | `lint [--format text\|json]` |
| 跑检索回归 | `eval [--k N] [--verbose]` |
| 跑单元测试 | `test` |
| 看索引真实覆盖（目录 / 类型 / 架构） | `knowledge.py discover` |
| 按目录看标注缺口 | `knowledge.py coverage` |
| 中文语义检索带 IDF 排序 | `knowledge.py search --query '超时' --match text` |
| 记录一次检索的参数与命中 | `knowledge.py audit --query write_nbi --k 5` |
| 补搜平台未定位的草稿卡 | `knowledge.py search --query <API> --include-unlocated --status draft` |
| 绑定决策并落盘哈希回执 | `knowledge.py search --query drain --decision d1 --receipt /tmp/audit/r1.json` |
| 校验证据链并生成 ready 回执 | `retrieval_state.py state.json --require-ready --receipt ready.json` |
| 绑定实际观测结果 | `retrieval_outcome.py manifest.json --require-complete --receipt outcome.json` |
| 校验派生索引与源一致 | `knowledge.py verify` |

`knowledge.py` 的索引写入 `.cache/knowledge-index.json`，带源文件指纹；源文件变化后查询会报 stale 并要求重新 `build`。

## 2. 文档标注器

`annotate_docs.py` 从 `include/` 的 Doxygen 标注和文档自身结构生成 OKF slim 头：

```bash
python3 .asc_harness/modules/apis/scripts/annotate_docs.py           # dry-run
python3 .asc_harness/modules/apis/scripts/annotate_docs.py --write   # 写回
```

规则：

- 只处理 `docs/{zh,en}/api/aicore/asccomm_work_queue/` 下的 API 页；已带头部的页面跳过。
- `dependencies[].override_id` 是文档与声明之间的权威关联，架构范围由索引从头文件推导，不写入文档头。
- 无法关联到任何 `@override_id` 的页面（如数据结构页 `urma_jetty.md`）会被跳过，避免生成 `reference.api` 空壳。

## 3. 按问题选命令

| 问题 | 命令 |
| --- | --- |
| 我知道方法名，想看它的重载和参数 | `lookup WriteNbi` |
| 我知道 override_id，想看完整注释和声明 | `lookup wq.simt.write_nbi --read` |
| 我想看某个 profile 下全部接口 | `catalog --profile jetty_write` |
| 我想找所有 write 开头的接口 | `search --api 'write_*'` |
| 我想找某个头文件下的接口 | `search --header asccomm_work_queue_simt` |
| 我想找某架构可用的接口 | `search --arch 3510` |
| 我不确定接口叫什么，只知道功能 | `search doorbell` 或 `docs 门铃` |
| 我想知道某个字段每个 profile 怎么要求 | `rules` 或 `rules --profile jetty_write` |
| 我想确认标注有没有写错 | `lint` |

## 4. 结构化过滤器

`search` 有三个结构化过滤器，可以单独使用（此时关键词可省略）或与关键词组合：

| 过滤器 | 语义 | 例子 |
| --- | --- | --- |
| `--api` | 方法名、完整 `override_id` 或 `override_id` 末段匹配，支持 `*` 通配；构造函数的 method 是类名 | `--api 'write_*'`、`--api 'peer_*'` |
| `--profile` | 按 profile id 精确过滤 | `--profile jetty_write` |
| `--header` | 按头文件路径子串过滤 | `--header asccomm_work_queue_simt` |

纯过滤查询（不带关键词）返回全部匹配项，按 `override_id` 排序。
带关键词时按相关性排序，返回前 `--k` 条（默认 10）。

## 5. 读结果

每条结果都带源码位置：

```json
{
  "path": "include/aicore/asccomm_work_queue/asccomm_work_queue.h",
  "location": "include/aicore/asccomm_work_queue/asccomm_work_queue.h:163-186",
  "start_line": 163,
  "end_line": 186,
  "rule_ref": ".asc_harness/modules/apis/references/jetty-api-rule.md#L43"
}
```

- `location` 覆盖从 Doxygen 注释块起始到声明结束的完整区间，不是只有签名那一行。
- `lookup --read` 按同一区间返回带行号的源码切片，并附 `read_offset` / `read_limit` 供按需续读。
- `rule_ref` 指向规则文档里该 profile 所在的表格行，用来核对必填/禁止字段。
- `paired_api` 是该接口需要配合的接口，`tparams` 是模板参数及其约束，`notes` 是 `@note` 内容。

`knowledge.py search` 的每条结果另带 `local_path`，是当前机器上的绝对路径，可直接传给 `read`。
回执里只保存相对 `path` 和 `card_sha256`，不含 `local_path`，因此回执可以跨机器重放。

## 6. 中文查询

API 注释是英文。中文术语的召回靠知识卡的 `aliases` 字段，脚本不做人工映射表；
新增接口时在卡片上声明别名即可，不需要改脚本。`docs` 与 `knowledge.py search` 都会读取
别名：查询命中别名时，`docs` 优先返回该页的功能说明小节。CJK 查询会自动附带文档小节命中
（`doc_hits`），需要中文语义时用 `docs` 子命令。

检索范围覆盖 API 参考、通信算子开发指南、编程模型和 CCU 直调样例，
所以「通算融合」「重叠」「选型」这类跨接口问题能直接命中指南与样例。

## 7. 检索审计与补搜

### 默认架构

`--arch` 可以省略。省略时按以下顺序取值：显式 `--arch` > 环境变量 `ASCCOMM_KNOWLEDGE_ARCH` >
仓库根 `.asc_harness/knowledge.env` 里的同名键。三者都没有时不猜架构。
回执的 `request.arch` 记录**实际生效**的架构（包括从缺省值回填的情况），所以重放结果与首次查询一致。

Jetty / asccomm_work_queue 只在 3510 上提供。用 2201 查 Jetty 接口返回未命中是预期结果，
不要为了召回放宽到其他架构；2201 的结论查事实库的 `arch_feature` 与 `arch_change`。

### 补搜平台未定位的草稿

精确 API 名在目标架构的 stable 文档里零命中时，可以单独补搜平台未定位的草稿卡：

```bash
python3 knowledge.py search --query <API> --match literal --include-unlocated --status draft --json
```

`--include-unlocated` 只匹配 **没有 arch 且 status 为 draft** 的文档，不能和 `--arch` 同时使用，
且必须带 `--status draft`（或不带 status）。它提供的是待核验线索，不能混进原架构的结果。

### 复杂任务的检索审计

需要交接留痕的复杂任务（算子实现、故障诊断、性能优化）按下面的顺序留下证据链：

1. 每次查询带 `--decision <决策 id>`，用 `--receipt <路径>` 落盘哈希回执。回执包含请求、
   索引指纹和结果，**拒绝覆盖已有文件**。
2. 把决策写成 `state.json`：`target` 记录实体和平台，`decisions` 每项含 `id`、`question`、
   `status`（covered / conflicting / insufficient / gap）、`receipts` 和 `evidence`。
   covered / conflicting 必须有 evidence，每条 evidence 的 `path` 与 `card_sha256` 必须出现在绑定回执中。
3. `retrieval_state.py state.json --require-ready --receipt ready.json` 会重放每个回执、
   校验索引指纹与证据哈希；全部 covered 才生成 ready 回执。
4. 结论落地后，`manifest.json` 记录每个决策的 outcome（verified / rejected / inconclusive / not_run）、
   观测信号和产物哈希；`retrieval_outcome.py manifest.json --require-complete --receipt outcome.json`
   校验后生成 outcome 回执。

任何一步失败都会给出结构化错误码（如 `receipt.replay`、`evidence.required`、`artifact.sha256`），
不会静默通过。轻量 API 问答不创建审计文件。

### 沿链接读到的相关知识

`read` 或正文链接打开的页面不会自动进入已有回执。要把这张卡作为某个决策的证据，
用它的准确标题或独特术语、同一 `--decision`、同一架构再查一次并落新回执，
命中后引用返回的 `path` 与 `card_sha256`。手填未出现在回执中的路径会被 `evidence.required` 拒绝，
修改旧回执追加命中也会在重放时失败。

头文件、实现和实验产物不是知识卡，不写入 state 的卡片 evidence；它们的路径、commit、
已读范围写在决策说明里，只有真实执行的编译或运行结果才记入 outcome。

## 8. 未命中与退出码

| 退出码 | 含义 |
| --- | --- |
| 0 | 成功 |
| 1 | lint/eval 未达阈值 |
| 2 | fixture 问题 |
| 3 | 未命中（`lookup` 返回 `mode: not_found` 与改写建议） |
| 4 | 扫描错误 |

未命中时不要编造接口。可以建议：试更短的名字、用完整 `override_id`、
或改用 `search <关键词> --profile <id>`。

## 9. 边界

- 只有 `include/` 下的 public 声明算对外接口。`private:` / `protected:` 成员自动跳过。
- `src/` 下的实现不参与索引。
- 本 Skill 不承担硬件事实查询（队列深度、WQE 尺寸、传输上限），
  那部分在 [asc-comm-query-find-hardware-facts](../../asc-comm-query-find-hardware-facts/SKILL.md)。
