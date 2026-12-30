# asc-comm provider 契约与 Skill 归属

## 两个目录的分工

| 目录 | 读者 | 内容 | 是否对 asc-harness 导出 |
| --- | --- | --- | --- |
| `.asc_harness/modules/` | 使用 asc-comm 的算子开发者与 Agent | API 查询、硬件事实、通信方法论 Skill | 是，由 `provider.json` 声明 |
| `.agent/skills/` | asc-comm 仓自身的开发者与 Agent | 知识录入（`asc-comm-knowledge-ingest`）、知识治理（`asc-comm-knowledge-lint`） | 否 |

该分工对齐 asc-devkit：`.agent/skills/` 放仓自身的开发规范、UT 生成、文档检查类 Skill；`.asc_harness/modules/skills/` 放对外交付的能力 Skill。

## 导出清单（`provider.json`）

| 字段 | 值 | 说明 |
| --- | --- | --- |
| `provider_id` | `asc-comm` | asc-harness 以此 ID 登记 provider |
| `resources.asc-comm` | `modules/facts` | 硬件事实 bundle，挂载为工作区 `.asc_harness/resources/asc-comm` |
| `resources.asc-comm-skills` | `modules/skills` | 对外 Skill 根，挂载为 `asc-comm-skills` |
| `skills` | 5 项 | 见下表 |
| `build_cache` | `modules/facts/build_db.py` | 预建 SQLite，写入 `ASC_HARNESS_CACHE_DIR` |
| `checks` | 4 项 | bundle 契约、事实检查、来源复核、API lint |

| Skill | category | 归属 | 位置 |
| --- | --- | --- | --- |
| `asc-comm-query-find-apis` | query | `asc-comm-skills` | `modules/skills/query/asc-comm-query-find-apis` |
| `asc-comm-query-find-hardware-facts` | query | `asc-comm`（随 bundle） | `modules/facts/skills/asc-comm-query-find-hardware-facts` |
| `asc-comm-design-jetty-operator` | design | `asc-comm-skills` | `modules/skills/design/asc-comm-design-jetty-operator` |
| `asc-comm-diagnose-jetty` | debug | `asc-comm-skills` | `modules/skills/debug/asc-comm-diagnose-jetty` |
| `asc-comm-optimize-jetty` | optimize | `asc-comm-skills` | `modules/skills/optimize/asc-comm-optimize-jetty` |

硬件事实 Skill 随 bundle 走，与 cannbot-knowledge 的 `hardware_bundle/skills/` 布局一致，便于将来整体迁入。

## 契约约束

- `provider.py exports` 在输出前完整校验清单：`schema_version`、`provider_id`、资源路径不越出仓库、每个 Skill 的目录名与 frontmatter `name` 一致且含 `SKILL.md`、`build_cache` / `checks` 的每一项都是 `python3 <repo-relative .py>`。
- Skill 之间只通过公开 CLI 或 `skill:<id>` 交互，不互相 import 内部模块。
- 上层 Skill（design / debug / optimize）不内嵌 `references/`、`scripts/`；需要的资料通过相对链接指向 `modules/apis/` 与 `modules/facts/`。
- 派生索引、SQLite 数据库与缓存不提交仓库。

## 本地门禁

```sh
bash check.sh                                    # 20 项，含 provider_exports / provider_unit
python3 .asc_harness/provider.py exports          # 仅校验导出清单
python3 .agent/skills/asc-comm-knowledge-lint/scripts/knowledge_lint.py  # 含 Skill 结构与链接
```
