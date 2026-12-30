---
name: asc-comm-knowledge-lint
description: 对 asc-comm 知识资源执行只读、离线、可重复的治理检查，覆盖 API Doxygen 标注契约、文档 OKF 头、硬件事实 bundle 与来源可复核性。修改知识资源后、提交前门禁或用户要反馈知识库问题时使用。只读报告，不自动修复。
---

# Knowledge Lint

把现有三个检查入口串成一条命令，输出统一的通过/失败结论和机器可读结果。

## 运行

在仓库根目录执行：

```bash
python3 .agent/skills/asc-comm-knowledge-lint/scripts/knowledge_lint.py
python3 .agent/skills/asc-comm-knowledge-lint/scripts/knowledge_lint.py --json
```

## 检查项

| 检查 | 命令 | 断言什么 |
| --- | --- | --- |
| API 契约 | `access.py lint` | profile 必填字段、override_id 唯一性、架构合法性、枚举取值、paired_api 可解析、内部符号不泄露 |
| 文档头 | `knowledge.py lint` | OKF slim 头五字段、tag/dependency 结构、reference.api 必须关联到声明 |
| 硬件 bundle | `check_bundle.py` + `query.py check` | CSV 列对齐、外键、verified 必须带行号与原文、domain 覆盖一致 |
| 来源复核 | `query.py sources --verify-root .` | 每条 source_document 指向的本地文件存在，行号与摘录逐字对得上 |
| Skill 规范 | `check_skills()` | 每个 `SKILL.md` 的 front matter 含 name/description，name 与目录名一致，本地链接可解析 |

退出码：`0` 全部通过；`1` 至少一项失败；`2` 命令、脚本或仓库不可用。

仓库根目录的 `bash check.sh` 把本门禁与检索评测、单测、端到端冒烟串成一条命令，是提交前的统一入口。

## 边界

- 只读，不修改 `docs/`、`include/`、`examples/` 或事实库 CSV。
- 不替代检索评测；`access.py eval` 与硬件 `query.py check` 分别验证召回与事实正确性。
- P1（警告）完整报告但不阻断，P0（错误）阻断。
