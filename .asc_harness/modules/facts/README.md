# 昇腾 NPU 通信硬件事实库

把昇腾各架构与通信相关的硬件事实整理成只读 SQLite 数据库：队列深度、WQE/SGE 格式与容量、单次传输上限、地址对齐、协议与操作码支持矩阵、架构迁移时的变化。每条事实带来源文档、行号和原文摘录。

当前覆盖 3510（52 条规格、32 条约束、12 条特性、3 条数据通路、1 条架构变更、2 条文档分歧）和 2201（2 条与 3510 的差异规格、1 条特性）。
3510 的事实主要来自源码常量、对外 API 注释和人工整理的芯片约束文档；人工来源的事实统一标为 `partial`。

数据来源、建模方法和校验规则对齐 asc-devkit 的 `modules/facts/` 与 cannbot-knowledge 的 `hardware_bundle`。

## 能回答什么

| 问题 | 例子 |
| --- | --- |
| 队列容量 | SQ 深度是多少 WQEBB，CQ 深度是多少 CQE |
| WQE 格式 | 一个 WQEBB 多少字节，SGE 描述符多少字节，单 WQE 最多几个 SGE |
| 传输上限 | 单次 WRITE 最多多少字节，READ 是否同限 |
| 协议支持 | UB_CTP 在哪些架构可用，还支持哪些协议 |
| 操作码支持 | WRITE / READ / FAA / CAS 在各架构的支持情况 |
| 门铃与完成 | SIMT 发布需要多少 lane，DWQE 占用几个 WQEBB |
| 传输与并发 | CTP SEND 单 WQE 上限，单 U DIE 的 RCT 并发上限，单 RTP 可绑定的 Jetty/JFS 数 |
| 内存与 PCIe | UMMU 页表粒度，Segment 注册与注销顺序，PCIe CPL timeout 建议，SDMA 是否支持 D2D 跨片写 |
| 使用约束 | 哪些接口受"每 CQ 单消费者"约束影响 |

## 快速开始

```bash
# 总览：架构、覆盖率、组件、指标
python3 query.py discover

# 按组件查规格
python3 query.py specs --component WQE

# 查某个接口涉及的硬件约束
python3 query.py constraints --api wq.simt.ring_doorbell

# 查一条事实的出处
python3 query.py evidence --key 3510-wqebb-size

# 全文检索
python3 query.py search --query DWQE

# 重新构建并校验
python3 build_db.py --force && python3 query.py check
```

统一入口 `scripts/access.py facts <子命令>` 与 `query.py` 等价，参数原样转发。

## 命令

| 命令 | 用途 | 主要参数 |
| --- | --- | --- |
| `discover` | 总览：架构、覆盖率、组件、指标 | — |
| `specs` | 规格数值 | `--arch`、`--component`、`--metric`、`--evidence`、`--query` |
| `constraints` | 硬件约束与受影响接口 | `--arch`、`--component`、`--category`、`--api` |
| `features` | 特性支持 | `--arch`、`--feature` |
| `paths` | 存储单元之间的数据通路 | `--arch`、`--src`、`--dst`、`--status` |
| `changes` | 跨架构迁移变更 | `--from`、`--to`、`--area` |
| `conflicts` | 文档之间的分歧登记 | `--arch`、`--topic` |
| `search` | 全文检索 | `--query` |
| `evidence` | 一条事实的出处 | `--key`、`--kind` |
| `sources` | 来源清单；`--verify-root` 对照本地原文逐条复核行号与摘录 | `--key`、`--verify-root` |
| `dictionary` | 数据字典 | `--table` |
| `sql` | 只读 SQL | SQL 语句 |
| `check` | 重跑全部校验 | — |
| `build` | 强制重建 | `--output`、`--force` |

所有子命令支持 `--json` 和 `--database`。

## 数据模型

```
source_document   来源登记（源码常量 / static_assert / 对外 API 注释）
npu_arch          架构
component         通信组件树（SQ / CQ / WQE / WQEBB / DWQE / SGE / peer）
metric, condition 词表
spec_value        规格数值，带 evidence / source_key / source_line / source_quote
spec_condition    规格生效条件
hardware_constraint 硬件约束（capacity / publish / ordering / lifetime）
constraint_api    约束 → override_id
feature, arch_feature 特性支持矩阵
data_path          存储单元之间的数据通路（直达 / 经中转 / 不支持）
arch_change        跨架构迁移变更，标注 removed / unsupported / restricted / affected
doc_conflict       文档之间的分歧登记与采信结论
schema_meta, data_dictionary 构建时生成
```

每张事实表都有 `evidence` 字段，取值：

- `verified`：源码 constexpr / static_assert 明确记载，可逐字复核
- `partial`：有来源，但属于推导值或口径不全
- `unverified`：来源之间矛盾或没有可复核出处

## 写数据

一张表一个 CSV，放在 `data/<领域>/`，文件名即表名。改数据只改 CSV，不手工改数据库。

约定：

- **用自然键，不用编号。** 架构号（`3510`）、组件 `node_key`、来源 `source_key` 直接作为 TEXT 主键。
- **每条事实必须有出处。** `provenance/source_document.csv` 登记来源文档与仓库路径，事实表通过 `source_key` + `source_line` 引用。
- **条件显式化。** 规格在什么前提下成立写进 `spec_condition`，不塞进备注列。
- **缺失≠零。** 查不到表示"来源未记载"，不写 0 值占位；运行时读取的值写 `value_text=runtime` 且 `value_numeric` 留空。

## 校验

构建时依次跑：外键检查 → `PRAGMA integrity_check` → `checks.sql` 的全部规则 → API 引用检查。

API 引用检查会实时扫描 `include/` 下的标注，确保 `constraint_api.override_id` 都真实存在。接口改名或删除后，事实库构建会失败并指出失效的条目。

## 目录

```
modules/facts/
├── README.md
├── schema.sql              # 表结构与数据字典来源
├── checks.sql              # 构建后校验
├── build_db.py             # CSV → SQLite
├── query.py                # 查询入口
├── data/
│   ├── README.md
│   ├── identity/           # 架构
│   ├── topology/           # 通信组件树
│   ├── vocabulary/         # 指标、条件
│   ├── spec/               # 规格数值与生效条件
│   ├── constraint/         # 约束与接口关联
│   ├── feature/            # 特性支持
│   ├── path/               # 数据通路
│   ├── change/             # 架构迁移变更
│   ├── caveat/             # 文档分歧
│   └── provenance/         # 来源清单
├── sources/               # 人工维护的事实来源原文
├── bundle.json             # Bundle 契约（facts.v1），供上层 Provider 发现与接入
└── tests/                  # 构建与查询测试
```

## 与 asc-devkit 的差异

asc-devkit 的事实库覆盖计算、搬运、同步全领域。asc-comm 只保留通信相关子集，并做了两处简化：

1. **自然键直接做主键。** asc-devkit 的 CSV 写业务编码、构建时映射成整数 id；asc-comm 的业务编码本身稳定，直接作为 TEXT 主键，省掉 id 映射层。
2. **列表列独立成表。** asc-devkit 把 `conditions`、`api` 等列表写在主表的分隔字符串里，构建时展开；asc-comm 让 `spec_condition`、`constraint_api` 各自独立成 CSV，数据更扁平，也便于 diff 和 review。

扩展新架构或新事实时，按 `identity → topology → vocabulary → spec → constraint → feature` 的顺序补 CSV，然后跑 `build_db.py --force`。
