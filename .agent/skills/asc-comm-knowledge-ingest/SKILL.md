---
name: asc-comm-knowledge-ingest
description: 将 asc-comm 的源码、文档与人工材料整理为带 OKF 头的知识卡，并同步目录导航。新建知识卡、批量标注 API 文档、更新索引页或提交前收尾时使用。不自动 commit、push 或提 PR。
---

# Knowledge Ingest

提供两个确定性入口：

- `create`：以排他方式创建单张知识卡，默认 draft，不覆盖已有文件。
- `sync-indexes`：按目录现有文件重建 `index.md` 的直接子项列表，保留人工摘要。

## 运行

在仓库根目录执行：

```bash
python3 .agent/skills/asc-comm-knowledge-ingest/scripts/knowledge_ingest.py create \
  --path docs/zh/guide/concept/x.md \
  --title '概念标题' --description '可独立理解的摘要' \
  --tag roles.communication --body-file /tmp/body.md --dry-run

# 需要中文检索名时，在卡片上声明稳定别名；查询脚本不感知具体 API
python3 .agent/skills/asc-comm-knowledge-ingest/scripts/knowledge_ingest.py create \
  --path docs/zh/guide/concept/x.md --title '概念标题' --description '摘要' \
  --tag roles.communication --alias '等待完成' --body-file /tmp/body.md --dry-run

python3 .agent/skills/asc-comm-knowledge-ingest/scripts/knowledge_ingest.py sync-indexes --path docs/zh
```

## 按变化类型选流程

- 首次接入来源：读[新来源接入](references/source-onboarding.md)。
- 同一分支从旧 commit 推进：读[增量同步](references/incremental-sync.md)。
- 切换 CANN 大版本、目标架构或基线分支：读[版本升级](references/version-upgrade.md)。

## 质量约束

- `platforms` 必须与正文和来源证明的实际范围一致；没有证据时保持 `draft` 与空列表，不猜架构。
- 一概念一 canonical 卡；交叉引用已有卡，不复制第二份同义内容。
- 正文只写可复用结论、条件、失效边界和验证方法，不复制大段上游原文。
- 来源固定、脚本成功或 lint 通过，都不自动等同于人工复核。

## 收尾门禁

1. `sync-indexes` 后确认直接子项完整。
2. 运行 `python3 .agent/skills/asc-comm-knowledge-lint/scripts/knowledge_lint.py`。
3. 重建索引：`python3 .asc_harness/modules/apis/scripts/knowledge.py build`。
4. 执行目标 query，确认新卡可召回。
5. 若本次新增了文档页或补全了声明关联，抬高 `evals/coverage_baseline.json` 的
   `annotated` / `documented_declarations`，再跑 `bash check.sh` 确认 `doc_coverage` 通过。
   基线只升不降；未抬高时门禁会提示 NOTE，但不会自动放宽。

## 边界

- 只写 `docs/` 与 `examples/` 下的知识卡和 `index.md`；不修改 `include/`、`src/` 或事实库 CSV。
- 不整体覆盖上游文件；已存在同路径时 `create` 失败。
- 不自动 commit、push、提 PR 或发布 Skill。
