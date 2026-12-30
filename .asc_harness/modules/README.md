# `.asc_harness/modules/` 能力模块

本目录存放 asc-comm 对外交付的通信能力模块。硬件事实由本仓维护（对齐 cannbot-knowledge 的 `hardware_bundle` 自包含布局），API 查询与通信方法论由本仓直供。

| 模块 | 契约版本 | 职责 | 入口 |
| --- | --- | --- | --- |
| [`apis/`](apis/README.md) | `apis.v1` | 实时扫描 `include/` 的 Jetty 公开 API 与 Doxygen 标注；文档检索、评测与检索审计 | [apis/README.md](apis/README.md) |
| [`facts/`](facts/README.md) | `facts.v1` | 通信硬件事实 bundle：CSV 数据、来源、SQLite 构建、查询与检查；内含配套 Query Skill | [facts/README.md](facts/README.md) |
| [`skills/`](skills/README.md) | `skill-spec.v1` | 对外交付的 4 个 Skill（1 Query + 1 Design + 1 Debug + 1 Optimize）；硬件事实 Query 随 facts bundle | [skills/README.md](skills/README.md) |

## 快速体检

```sh
python3 .asc_harness/modules/apis/scripts/access.py status
python3 .asc_harness/modules/facts/query.py discover
python3 .asc_harness/provider.py exports
```
