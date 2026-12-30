# 快速上手

## 第一次使用

在仓库根目录执行：

```bash
Q=.asc_harness/modules/facts/query.py

# 1. 看有哪些架构、各领域覆盖多少
python3 $Q discover

# 2. 查某个组件的规格
python3 $Q specs --arch 3510 --component SQ

# 3. 查某个接口受哪些约束影响
python3 $Q constraints --api wq.simt.ring_doorbell

# 4. 查一条事实的出处
python3 $Q evidence --key 3510-wqebb-size

# 5. 不知道该查哪张表时全文检索
python3 $Q search DWQE
```

首次查询会自动构建 SQLite 缓存到 `~/.cache/asc-comm-knowledge/hardware/`，
之后按数据指纹复用。数据或 schema 变化时自动重建，不需要手动干预。

## 五分钟理解模型

事实分十个领域，其中六个有数据：

| 领域 | 回答什么 | 当前条数 |
| --- | --- | --- |
| 规格 `spec` | 数值是多少 | 3510: 18（2201 无 Jetty 规格） |
| 约束 `constraint` | 用的时候有什么限制 | 3510: 7 |
| 特性 `feature` | 支不支持 | 3510: 8 |
| 通路 `path` | 数据怎么走 | 0（待登记） |
| 变更 `change` | 迁移时变了什么 | 0（待登记） |
| 分歧 `conflict` | 文档说法不一致时采信哪份 | 0（待登记） |

**0 行表示本库尚未登记，不表示该架构没有这个能力。** 查询空领域返回退出码 3。

## 三条硬规则

1. **每条事实必须有出处**：`source_path` + `source_line` + `source_quote`。
   用 `sources --verify-root .` 可以逐条对照本地源码复核。
2. **数值要带口径**：`value_text` 保留原文写法（`256 MiB`、`2 GiB - 1`），
   `spec_condition` 说明在什么协议或执行模型下成立。回答时不能省略条件。
3. **证据等级要说明**：`verified` 可逐字复核，`partial` 是推导值或口径不全，
   `unverified` 来源矛盾。`partial` 不能当确定结论。

## 常见问题

**为什么 `specs --component WQE` 和 `specs --component SQ` 结果不同？**
组件是树形结构，`WQE` 的 parent 是 `SQ`。按组件过滤是精确匹配，不含下级。
需要看子树时用 SQL：`SELECT * FROM v_spec WHERE component_key IN ('SQ', 'WQE', 'WQEBB')`。

**为什么 `compare` 里看不到某条差异？**
`compare` 按 (组件, 指标, 条件集合) 归组。两个架构在同一条件下有不同取值才算差异；
只有一边登记的规格列在 `only_<arch>` 里。协议族不同的规格不会互相比较。

**缓存目录在哪？**
Linux/macOS 是 `~/.cache/asc-comm-knowledge/hardware/`，
Windows 是 `%LOCALAPPDATA%\asc-comm-knowledge\cache\hardware\`。
可用 `ASC_HARDWARE_DB` 直接指定数据库文件。
