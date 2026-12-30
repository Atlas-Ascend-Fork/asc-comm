# Agent 使用指南

这份指南面向直接使用通信硬件事实库的 Agent，讲怎样把问题变成一次查询、怎样读结果，
以及怎样给出可以核对的回答。

## 工作过程

1. 弄清用户问的是哪个架构、哪个组件、哪个协议或执行模型。
2. 优先用现成的子命令查。命令覆盖不了时再写 SQL。
3. 读结果时注意口径、证据等级和生效条件。
4. 回答里带上出处。

不确定怎么查时，先运行 `discover` 看有哪些架构、指标、条件和组件，
再运行 `dictionary` 看表和字段的含义。

## 把用户的说法对应到查询条件

| 用户的问题 | 查询命令 |
| --- | --- |
| 某个组件的规格或数值 | `specs --arch 3510 --component SQ` |
| 某个接口受哪些硬件约束影响 | `constraints --api wq.simt.ring_doorbell` |
| 某个协议或操作码支不支持 | `features --arch 3510 --feature protocol_ub_ctp` |
| 数据从哪到哪、走哪条通路 | `paths --arch 3510 --src UB --dst SQ` |
| 迁移到新架构后哪些能力变了 | `changes --from 3510 --to 2201` |
| 两份文档说法不一致时采信哪份 | `conflicts --arch 3510` |
| 不知道该查哪张表 | `search --query DWQE` |

## 读结果

JSON 输出里每个字段都有明确含义：

- `value_numeric` / `value_text`：规范单位下的数值与原文写法。回答时优先引用 `value_text`，
  因为它保留原始口径（如 `256 MiB`、`2 GiB - 1`）。
- `unit`：单位，取值 `B` / `count` / `bits`。
- `evidence`：`verified` / `partial` / `unverified`。`partial` 的值不能当确定结论。
- `source_path` / `source_line` / `source_quote`：可逐字复核的出处。
- `conditions`：规格生效的前提，如 `protocol_ub_ctp`、`exec_model_simt`。

## 回答

回答必须包含：数值与单位、适用范围（架构与条件）、证据等级、出处。

示例：

```
3510 上 WQEBB 是 64 字节（ASCCOMM_URMA_WQE_BB_SIZE = 64U，asccomm_inner_def.h:89，verified）。
DWQE 是 128 字节，占 2 个 WQEBB（ASCCOMM_URMA_DWQE_BB_CNT，同文件 :91）。
```

## 退出码

| 退出码 | 含义 | Agent 应该怎么做 |
| --- | --- | --- |
| 0 | 查到结果 | 继续读结果 |
| 3 | 未命中 | 报告“本库未登记”，不要推测；可以建议改写查询条件 |
| 1 | 校验或构建失败 | 报告失败原因，不要继续查询 |
| 2 | 数据文件或参数问题 | 报告问题，检查 CSV 与命令参数 |

未命中（3）与构建失败（1）必须区分：前者是正常的“查不到”，后者是库本身有问题。
