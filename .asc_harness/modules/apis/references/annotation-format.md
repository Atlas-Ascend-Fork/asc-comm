# asc-comm 知识标注格式（Demo）

本 Demo 采用“单源标注 + 派生索引”的方式：正文仍保存在 `docs/`、`include/` 和 `examples/`，索引由脚本从标注推导，不复制第二份知识卡。

## 1. Markdown OKF slim 头

参与检索的 Markdown 顶部使用五字段加两个可选字段的 Frontmatter：
`verified` 记录真实复核事件，`status` 记录生命周期，两者相互独立。

```yaml
---
okftype: reference.api
description: 提交Hcomm普通写任务，或将写任务添加到BatchHandle。
tag:
  - roles: [data_movement]
  - operations: [write]
dependencies:
  - path: docs/zh/guide/hcomm_usage.md
    kind: related
version: '>=9.2.0'
status: stable
verified:
  - by: human:sujianjia
    at: '2026-12-28T00:00:00Z'
---
```

字段规则：

| 字段 | 必填 | 说明 |
| --- | --- | --- |
| `okftype` | 是 | `reference.api`、`guide`、`practice`、`runbook`、`example`、`concept` |
| `description` | 是 | 一句话摘要，用于候选展示 |
| `tag` | 是 | 至少包含 `roles`；可包含 `operations`、`traits` |
| `dependencies` | 否 | 文档关联；`kind` 支持 `related`、`requires`、`constrained_by`、`example` |
| `version` | 是 | 生命周期区间，不表示芯片架构 |
| `status` | 否，默认 `draft` | `draft` / `stable`；生命周期与复核无关 |
| `verified` | 否 | 复核事件列表；`by` 为 `human:<id>`、`process:<id>` 或 `<producer>/<version>`；`at` 为真实时间。没有事件即 `unverified`，不得为凑数补写 |
| `aliases` | 否 | 稳定的检索别名列表，如 `门铃`、`等待完成`。查询命中别名时加权；新增接口只需在知识卡声明别名，脚本不感知具体 API |

## 2. 头文件 Doxygen 标注

在具体重载或模板调用形态的 Doxygen 块中补充：

```cpp
/*!
 * @brief Add a Write task to a batch handle.
 *
 * @override_id hcomm_write_nbi__batch_gm_gm_u32
 * @archs 3510
 * @param [in,out] batchHandle The batch handle to add the task to.
 */
```

规则：

- `@override_id` 全仓唯一；
- 模板参数、句柄类型和数据宽度进入 ID，避免不同调用形态混淆；
- `@archs` 使用架构号，多个架构用空格分隔；
- 每个标注块后必须能找到以分号结束的函数声明。

## 3. 样例成对 marker

用一对 marker 标出展示范围，不改样例逻辑：

```cpp
//! [hcomm_write_nbi__channel_gm_gm_u64]
GM_ADDR writeSrc = ...;
hcomm_.WriteNbi(channel_, writeDst, writeSrc, DATA_SIZE);
//! [hcomm_write_nbi__channel_gm_gm_u64]
```

规则：

- 首尾 ID 列表一致；
- ID 必须存在于某个 `@override_id`；
- marker 标出的是展示范围，不要求片段独立编译。

## 4. Demo 覆盖范围

当前 Demo 已标注：

- API 文档：`docs/zh/api/aicore/hcomm/WriteNbi.md`
- 指南文档：`docs/zh/guide/build_and_test.md`
- 样例 README：`examples/aicore/hcomm/01_hcomm_write_read_nbi/README.md`
- 头文件重载：`include/aicore/hcomm/hcomm.h` 中两个 `WriteNbi` 重载
- 样例源码：`examples/aicore/hcomm/01_hcomm_write_read_nbi/hcomm_write_read_nbi_kernel.cpp`

后续迁移到 cannbot-knowledge 时，可按以下映射生成目标卡片：

| asc-comm `okftype` | cannbot-knowledge `type` |
| --- | --- |
| `reference.api` | `apis` |
| `guide` | `guides` |
| `practice` | `optimizations` |
| `runbook` | `runbooks` |
| `example` | `examples` |
| `concept` | `concepts` |
