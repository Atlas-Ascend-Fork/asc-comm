---
name: asc-comm-optimize-jetty
description: 审计 Jetty 通信路径的同步正确性并定位性能瓶颈。用户报告时延或带宽不达标、需要判断优化手段是否适用时使用。先定位瓶颈层，再查对应规格，输出带证据的优化建议。只读分析，不修改代码。
---

# Jetty 性能优化

## 先定位瓶颈层

不要先猜优化手段。按下表确认瓶颈在哪一层，每层对应的查询不同。

| 瓶颈层 | 观测 | 查什么 |
| --- | --- | --- |
| 提交开销 | 单次 `write_nbi` 耗时高 | `wqe_cost`、WQE 组装成本 |
| 发布开销 | `ring_doorbell` 占比高 | DWQE 128B 搬运、SIMT 门铃 lane 约束 |
| 完成等待 | `drain` 占比高 | CQE 生成规则、`get_cq_ci` 轮询 |
| 队列容量 | 频繁 `drain_until` | `sq_depth` / `cq_depth` 与 WQEBB 用量 |
| 传输上限 | 大包被拆分 | `max_transfer_bytes`（URMA 256MB / ROCE 2GB-1） |

## 同步正确性审计

性能问题常常先表现为同步错误。优化前先确认这三条：

1. **WQE 搬运与门铃的顺序**：搬运走 `PIPE_MTE3`，门铃前必须保证 WQE 已落 DDR，否则对端读到旧数据。
2. **`do_commit=false` 的发布**：攒批后必须 `ring_doorbell` 才发布；`drain` 只等已发布的 CQE。
3. **SIMT 门铃 lane**：第一个 warp 的 lane 0~15 必须同时活跃，group size 小于 16 会 trap。

## 查询命令

```bash
API_Q=$ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/scripts/access.py
HW=$ASC_WORKSPACE/.asc_harness/resources/asc-comm

python3 $API_Q catalog --profile jetty_write --format json   # 浏览 profile 成员
python3 $API_Q lookup wq.simd.write_nbi              # wqe_cost / publish_mode / completion 在 lookup 里
python3 $API_Q lookup wq.simd.ring_doorbell --read
python3 $HW/query.py specs --arch 3510 --metric sq_depth,cq_depth,max_transfer_bytes,max_sges --json
python3 $HW/query.py compare --a 3510 --b 2201 --json
python3 $HW/query.py paths --arch 3510 --json
```

## 优化手段与适用边界

| 手段 | 收益 | 代价与边界 |
| --- | --- | --- |
| 批量提交（`do_commit=false` + 一次 `ring_doorbell`） | 减少门铃次数 | 完成延迟增加；必须保证 drain 前已发布 |
| 多 SGE（`write_nbi<SGE_NUM>`） | 一次 WQE 描述多段，减少提交次数 | 受 `max_sges` 约束；SGE 数组要按 lane 分工填充 |
| 值内联（`write_value_nbi`） | 省掉本地缓冲读取 | 只适合小 marker，有长度上限 |
| SIMT warp 协作 | 分工组装 WQE | 门铃只能由满足 lane 约束的线程发起 |
| 复用 UB 工作区 | 减少重复分配 | 每轮必须由构造函数重新填充，不能残留状态 |

## 输出要求

优化建议必须包含：

1. **瓶颈层判断**：说明依据哪条观测。
2. **命中的接口**：`override_id` 与 `path:line`。
3. **依赖的规格**：`spec_key` 与 `source_key`，附 `evidence` 等级。
4. **架构适用性**：该优化在目标架构是否成立，附 `compare` 结果。
5. **预期收益与代价**：明确说明这是推断，需真机验证。

## 边界

- 只读分析，不修改代码、不跑真机测试。
- 不给绝对时延数字；本库没有实测性能数据。
- 正确性问题转[故障诊断]($ASC_WORKSPACE/.agents/skills/asc-comm-diagnose-jetty/SKILL.md)。
