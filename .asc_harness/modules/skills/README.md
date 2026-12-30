# 对外交付的通信 Skill

本目录保存通过 asc-harness 对外交付的通信能力 Skill，每个 Skill 独立可用。配套的 API 查询脚本、契约与参考资料在 [`../apis/`](../apis/README.md)，硬件事实与配套 Query Skill 在 [`../facts/`](../facts/README.md)。

仓自身的知识录入与治理 Skill 不在此目录，见仓根 `.agent/skills/`。

| 分类 | Skill | 职责 |
| --- | --- | --- |
| [query](query/) | `asc-comm-query-find-apis` | 检索 Jetty 公开 API 声明、参数语义、profile 契约与中文文档 |
| [design](design/) | `asc-comm-design-jetty-operator` | 规划通信算子：Buffer 划分、流水组织、同步点、接口选型、容量预算 |
| [debug](debug/) | `asc-comm-diagnose-jetty` | 按接口契约 → 硬件约束 → 调用序列定位通信故障 |
| [optimize](optimize/) | `asc-comm-optimize-jetty` | 审计同步正确性，定位时延 / 带宽瓶颈 |

硬件事实 Query Skill `asc-comm-query-find-hardware-facts` 随 [`../facts/`](../facts/skills/asc-comm-query-find-hardware-facts/SKILL.md) bundle 分发，不在本目录重复存放。

## 约束

- 目录名与 frontmatter `name` 一致，`asc-comm-` 前缀加动词短语。
- Skill 之间通过公开 CLI 交互，不互相 import 内部模块。
- 本目录的 Skill 不内嵌 `references/`、`scripts/`；资料通过相对链接指向 `../apis/` 与 `../facts/`。
- 每个 `SKILL.md` 声明适用边界、`## 交接契约` 与 `## 独立验收`。
- 结构与本地链接由 `python3 .agent/skills/asc-comm-knowledge-lint/scripts/knowledge_lint.py` 校验。
