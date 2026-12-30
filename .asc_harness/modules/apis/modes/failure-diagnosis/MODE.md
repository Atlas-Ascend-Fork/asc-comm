# 模式：故障诊断

适用：Jetty 调用返回错误、Trap、挂死，或结果不符合预期。

## 分层定位

按“接口契约 → 硬件约束 → 调用序列”三层排查，前一层不成立时不要跳到下一层。

### 1. 核对接口契约

用 `lookup <override_id> --read` 读完整注释与声明，确认：

- 参数方向与语义（`@param [in]` / `[out]` / `[in,out]`）
- 返回值取值及其含义
- `@note` 里声明的副作用与前置条件
- `paired_api` 要求的配套调用是否都做了

### 2. 核对硬件约束

查[硬件事实库](../../../asc-comm-query-find-hardware-facts/SKILL.md)：

```bash
HW=.asc_harness/modules/facts
python3 $HW/query.py constraints --arch 3510 --json
python3 $HW/query.py specs --arch 3510 --metric sq_depth,wqebb_size --json
python3 $HW/query.py conflicts --arch 3510 --json
```

重点看：地址对齐、长度上限、队列深度、SGE 数量、门铃 lane 约束。

### 3. 核对调用序列

常见序列错误：

| 现象 | 优先检查 |
| --- | --- |
| `drain` 超时 | 发布前是否 `ring_doorbell`；只请求了 CQE 的任务才能被 drain 等到 |
| 写入后数据不可见 | 是否漏了 `set_wqe_buff`；`asccomm_peer` 与 work queue 是否用同一通道和 `channel_idx` |
| 门铃后对端无响应 | 门铃值是否按 `0xFFFFFF` 截断；SIMT 下有效 lane 是否满足约束 |
| 返回参数错误 | `@param` 方向与实参是否匹配；GM/UB 地址空间是否用对 |

## 输出要求

给出结论时附：命中的 `override_id` 与 `path:line`、违反的约束条目及其 `source_key`、修正后的调用序列。
