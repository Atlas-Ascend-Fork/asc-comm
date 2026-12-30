# 模型概览

## 十个领域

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

身份、拓扑、词表是骨架，其余领域都挂在骨架上。来源登记独立于所有领域，
任何一条事实都必须能指回一个 `source_key`。

## 组件树

通信域当前登记的组件：

| 组件 | 类型 | 上级 | 职责 |
| --- | --- | --- | --- |
| `JETTY` | engine | — | Jetty 通信引擎 |
| `SQ` | queue | — | 发送队列 |
| `CQ` | queue | — | 完成队列 |
| `WQE` | descriptor | `SQ` | 工作队列条目 |
| `WQEBB` | descriptor | `WQE` | WQE 的最小占用单位，64 字节 |
| `DWQE` | descriptor | `SQ` | 门铃 WQE，128 字节 |
| `SGE` | descriptor | `WQE` | 散布表项 |
| `PEER` | engine | — | 对端实体 |
| `WQ_INFO` | engine | — | 工作队列元信息 |

用 `query.py discover` 看实际登记的组件树。

## 三个关键概念

### 规格与条件

`spec_value` 的一条记录是一个带来源的数值。数值在什么前提下成立写在 `spec_condition` 里，
不在主表的备注列。例如「单次 WRITE 上限 256 MiB」限定在 URMA 族，ROCE 族是另一个值。

### 约束与接口

`hardware_constraint` 的一条记录是一条使用限制。它通过 `constraint_api` 挂到具体的 `override_id` 上，
回答「哪个接口受这条约束影响」。构建时会实时扫描 `include/` 校验这些 ID 仍然存在。

### 未登记与不支持

`path` / `change` / `conflict` 三个领域目前是带表头的空 CSV。`discover` 的 `v_domain_coverage`
会把它们显示为 0 行。查询返回退出码 3。

**0 行表示本库尚未登记，不表示该架构没有这个能力。** 这是事实库最重要的语义边界。

## 与 cannbot-knowledge 的关系

数据模型按同一套 `facts.v1` 契约组织，领域划分、证据等级、来源溯源和 CSV → SQLite
构建方式都与其对齐。差异在覆盖范围（只保留通信子集）、主键（业务编码直接做 TEXT 主键）
和列表列（独立成表、独立成 CSV）。详见 [建模说明](../../../docs/design.md)。
