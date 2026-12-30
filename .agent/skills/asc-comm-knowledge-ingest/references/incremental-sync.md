# 增量同步

已接入的来源在同一分支上从旧 commit 推进到新 commit 时走本流程。首次接入走[新来源接入](source-onboarding.md)，分支或大版本切换走[版本升级](version-upgrade.md)。

## 流程

1. **确认旧基线**：从上次同步的记录确认旧 commit。 asc-comm 当前用 PR 分支推进，基线是上一个已合入的标注提交。
2. **盘点变更**：`git diff --name-status <old>..<new>`，按文件类型映射到处理动作。

| 变更文件 | 动作 |
| --- | --- |
| `include/**/*.h` | 重新跑 `access.py lint`；新增公开声明必须补 `@override_id` |
| `docs/**/asccomm_work_queue/*.md` | 重新跑 `annotate_docs.py`；已带头的页面会被跳过，需人工合并 |
| `examples/**` | 检查 marker 是否仍然成对、引用的 `override_id` 是否还存在 |
| `src/**` 中的常量或断言 | 核对事实库对应条目的行号与摘录是否漂移 |

3. **处理漂移**：`sources --verify-root .` 会报出所有行号或原文对不上的条目。逐条回源码核对后更新 `source_line` 与 `source_quote`，不要只改行号不看内容。
4. **回归**：`bash check.sh` 全绿才算同步完成。

## 注意

- 上游删除内容不自动删除知识卡；标记为 deprecated 或在正文说明失效边界。
- 来源冲突时并存记录两方说法与各自 revision，不静默覆盖。
