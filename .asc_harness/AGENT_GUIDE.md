# asc-comm 通信能力使用指南（Agent 用）

回答 Jetty / asccomm_work_queue 相关问题前，先按问题类型选入口。所有入口都是只读命令，在 asc-comm 仓根执行。

## 按问题选入口

| 问题类型 | 入口 | 命令 |
| --- | --- | --- |
| 某个接口的声明、参数、提交与完成语义 | [asc-comm-query-find-apis](modules/skills/query/asc-comm-query-find-apis/SKILL.md) | `python3 .asc_harness/modules/apis/scripts/access.py lookup wq.simd.write_nbi --read` |
| 按功能关键词或 profile 找接口 | 同上 | `python3 .asc_harness/modules/apis/scripts/access.py search doorbell --profile jetty_write` |
| 队列深度、WQE 尺寸、传输上限、协议支持 | [asc-comm-query-find-hardware-facts](modules/facts/skills/asc-comm-query-find-hardware-facts/SKILL.md) | `python3 .asc_harness/modules/facts/query.py specs --arch 3510 --metric sq_depth` |
| 某接口受哪些硬件约束影响 | 同上 | `python3 .asc_harness/modules/facts/query.py constraints --api wq.simt.ring_doorbell` |
| 规划通信算子实现方案 | [asc-comm-design-jetty-operator](modules/skills/design/asc-comm-design-jetty-operator/SKILL.md) | 读 Skill 后按 Buffer → 流水 → 同步点 → 接口选型顺序推进 |
| 调用报错、Trap、挂死、数据不可见 | [asc-comm-diagnose-jetty](modules/skills/debug/asc-comm-diagnose-jetty/SKILL.md) | 读 Skill 后按接口契约 → 硬件约束 → 调用序列三层排查 |
| 时延或带宽不达标 | [asc-comm-optimize-jetty](modules/skills/optimize/asc-comm-optimize-jetty/SKILL.md) | 读 Skill 后先定位瓶颈层，再查对应规格 |
| 中文指南、样例的语义 | API 查询 Skill 的 `docs` 子命令 | `python3 .asc_harness/modules/apis/scripts/access.py docs 延迟提交` |

## 约束

- 只有 `include/` 下的 public 声明是对外接口；`src/` 实现与 `private` / `protected` 成员不参与查询。
- 架构号未确定时先按[平台识别](modules/apis/references/platform-identification.md)确认，不猜。
- 本目录只标注 Jetty 层；Jetty 2201 不支持。
- 每条结论附 `path:line` 或 `rule_ref`；查不到时明确报告已检索条件，不编造。
- 复杂任务（算子实现、故障诊断、性能优化）用 `--decision` / `--receipt` 绑定检索证据链，见 [API 查询 Skill](modules/skills/query/asc-comm-query-find-apis/SKILL.md)。
