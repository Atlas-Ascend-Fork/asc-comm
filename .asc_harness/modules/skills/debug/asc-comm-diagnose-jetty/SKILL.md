---
name: asc-comm-diagnose-jetty
description: 按症状定位 Jetty / asccomm_work_queue 通信故障。用户报告调用报错、Trap、挂死、数据不可见或结果不符时使用。按接口契约、硬件约束、调用序列三层排查，输出带源码位置与证据等级的诊断结论。只读诊断，不修改代码。
---

# Jetty 故障诊断

## 排查原则

按“接口契约 → 硬件约束 → 调用序列”三层推进。前一层不成立时不要跳到下一层，否则容易把契约误用误判成硬件问题。

## 第一层：核对接口契约

用 [API 查询技能]($ASC_WORKSPACE/.agents/skills/asc-comm-query-find-apis/SKILL.md) 读完整注释与声明：

```bash
API_Q=$ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/scripts/access.py
python3 $API_Q lookup <override_id> --read
```

确认四件事：

- `@param` 方向与语义是否与实参匹配
- 返回值取值及其含义
- `@note` 里声明的前置条件与副作用
- `paired_api` 要求的配套调用是否都做了

## 第二层：核对硬件约束

用[硬件事实技能]($ASC_WORKSPACE/.asc_harness/resources/asc-comm/skills/asc-comm-query-find-hardware-facts/SKILL.md)：

```bash
HW=$ASC_WORKSPACE/.asc_harness/resources/asc-comm
python3 $HW/query.py constraints --arch <架构号> --json
python3 $HW/query.py specs --arch <架构号> --json
python3 $HW/query.py conflicts --arch <架构号> --json
```

重点看：地址对齐、长度上限、队列深度、SGE 数量、门铃 lane 约束、门铃位宽。

## 第三层：核对调用序列

| 症状 | 优先检查 |
| --- | --- |
| `drain` 超时 | 发布前是否 `ring_doorbell`；只有请求了 CQE 的任务才能被 drain 等到 |
| 写入后数据不可见 | 是否漏了 `set_wqe_buff`；`asccomm_peer` 与 work queue 是否用同一通道和 `channel_idx` |
| 门铃后对端无响应 | 门铃值是否按位宽截断（3510 CQ 为 24 位掩码，2201 SQ PI 为 16 位取模）；SIMT 下有效 lane 是否满足约束 |
| 返回参数错误 | `@param` 方向与实参是否匹配；GM/UB 地址空间是否用对 |
| SIMT 下 trap | group size 是否小于 16；门铃是否由不满足 lane 约束的线程发起 |

## 输出格式

诊断结论必须包含：

1. **症状复述**：用户报告的现象与已尝试的操作。
2. **命中的契约**：`override_id` 与 `path:line`。
3. **违反的约束**：约束条目 `constraint_key` 与 `source_key`，附 `evidence` 等级。
4. **根因判断**：说明是契约误用、约束违反还是序列错误。
5. **修正建议**：给出修正后的调用序列，标注每一步依据的接口。

查不到时明确说“本库未登记”，并给出已检索的条件。不要用“不支持”代替“未登记”。

## 边界

- 只读诊断，不修改代码、不跑真机测试。
- 不替代性能分析；时延或带宽问题转[性能优化模式]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/modes/performance-optimization/MODE.md)。
- 架构号未确定时先按[平台识别]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/references/platform-identification.md)确认，不要猜。
