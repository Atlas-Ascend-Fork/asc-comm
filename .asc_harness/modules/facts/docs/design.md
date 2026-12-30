# 建模说明

本文说明通信硬件事实库为什么建成现在这个样子：要回答哪些问题，分成哪些领域，
每个领域里有哪些关键取舍。表和字段的逐项含义用 `query.py dictionary` 查询。

## 模型要回答的问题

写通信算子或核对 Jetty 接口边界时，下面这些问题需要查硬件参数才能回答：

- 这个架构的 SQ/CQ 深度是多少？一个 WQEBB 多大？单 WQE 最多几个 SGE？
- 单次 WRITE/READ 最多多少字节？URMA 和 ROCE 的上限是否相同？
- 某个协议或操作码在这个架构上能不能用？
- SIMT 发门铃需要多少 lane？为什么？违反了会怎样？
- 数据从 UB 到 SQ 走哪条通路？经不经过中转？
- 从旧架构迁到新架构，哪些能力被删除或限制了？
- 两份文档对同一个参数说法不一致时，采信哪一份？

模型把这些事实整理成一个 SQLite 数据库，并且让每一条都能追溯到源码或文档的某一行。

## 总体结构

数据库有 16 张表、7 个只读视图，分十个领域：

```
身份       npu_arch                                    事实属于哪个架构
拓扑       component                                   架构由哪些通信组件组成
词表       metric, condition                           规格和约束在什么条件下成立
规格       spec_value, spec_condition                  带来源的硬件数值
约束       hardware_constraint, constraint_api         必须满足什么，影响哪些接口
特性       feature, arch_feature                       能不能做
通路       data_path                                   数据怎么走
变更       arch_change                                 迁移时变了什么
分歧       doc_conflict                                文档说法不一致的地方
来源       source_document                             每条事实的出处
元数据     schema_meta, data_dictionary                构建时生成
```

领域之间是分层的：身份、拓扑、词表是骨架，其余领域都挂在骨架上。来源登记独立于所有领域，
任何一条事实都必须能指回一个 `source_key`。

## 关键取舍

### 用自然键还是代理键

cannbot-knowledge 的 `hardware_bundle` 在 CSV 里写业务编码，构建时映射成整数主键，
数据库内部通过 `npu_arch_id`、`component_id` 关联。asc-comm 直接把业务编码作为 TEXT 主键。

选后者的理由是通信域的编码本身稳定且可读：架构号 `3510`、组件 `SQ`、规格 `3510-wqebb-size`。
直接做主键省掉一层映射，查询时不需要 JOIN 就能看懂结果，diff 和 review 也更直接。
代价是编码变更时需要迁移数据，但这类变更本来就应该走一次显式的数据修订。

### 列表列独立成表

规格的生效条件、约束与接口的关联，都是一对多关系。cannbot-knowledge 把它们写成主表里的
分隔字符串（如 `conditions` 用 `+` 连接），构建时展开到关联表。asc-comm 让
`spec_condition` 和 `constraint_api` 各自独立成 CSV。

这样做的收益是数据扁平：一行就是一个关系，不需要在构建时解析分隔符，也不会出现
“分隔符写错导致整行入库失败但错误信息指向别处”的问题。

### 未登记与不支持的区分

`query.py discover` 用 `v_domain_coverage` 对每个已登记架构列出六个领域的行数，
没有数据显示 0。查询空领域时返回退出码 3（未命中）。

这个区分很重要：`path` 领域 0 行表示“本库尚未登记该架构的数据通路”，
不表示“该架构没有数据通路”。事实库不能把缺失说成否定。

### 证据等级

每条事实带 `evidence`，取值 `verified` / `partial` / `unverified`：

- `verified`：源码 `constexpr` / `static_assert` 或对外 API 注释明确记载，可逐字复核
- `partial`：有来源，但属于推导值或口径不全（如运行时从 channel 读取的值）
- `unverified`：来源之间矛盾，或没有可复核出处

`checks.sql` 强制 `verified` 的规格必须给出 `source_line` 和 `source_quote`。
回答用户问题时必须带证据等级，不能把 `partial` 说成确定结论。

## 与 cannbot-knowledge 的差异

| 维度 | cannbot-knowledge | asc-comm | 原因 |
| --- | --- | --- | --- |
| 覆盖范围 | 计算全领域（Cube/Vector/Fixpipe、dtype、吞吐） | 只保留通信子集 | 避免重复维护计算域事实 |
| 主键 | 业务编码 + 构建时整数 id | 业务编码直接做 TEXT 主键 | 通信域编码稳定，省掉映射层 |
| 列表列 | 主表分隔字符串，构建时展开 | 独立成表、独立成 CSV | 数据扁平，便于 diff |
| 规模 | 47 表 + 24 视图 + 36 CSV | 16 表 + 7 视图 + 14 CSV | 按通信域裁剪 |

数据模型按同一套 `facts.v1` 契约组织，迁入时只需调整 `bundle.json` 的
`repository` / `subpath`，并接入共享的 `skill-spec.json` 校验。
