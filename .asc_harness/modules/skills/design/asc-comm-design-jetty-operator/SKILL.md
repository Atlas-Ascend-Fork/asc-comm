---
name: asc-comm-design-jetty-operator
description: 规划基于 Jetty / asccomm_work_queue 的通信算子实现方案。需要确定 Buffer 划分、流水组织、同步点、接口选型与容量预算时使用。输出可落地的设计清单，每条结论附接口契约或硬件事实出处。只做设计，不写实现代码。
---

# Jetty 通信算子设计

## 设计前必须确定的事实

这五项决定方案能否成立，缺一项就不要开始写代码。

1. **执行模型**：SIMD（`asc::urma_jetty`）还是 SIMT（`asc::simt::urma_jetty`）。决定头文件、命名空间和 `override_id` 前缀。
2. **对端解析方式**：`asccomm_peer` 构造（从 channel 列表解析）还是 `peer_attach`（复用已解析实体）。
3. **队列元数据来源**：`sq_depth` / `cq_depth` / `num_wqebb_bytes` 都是运行时从 channel 上下文读取的（`asccomm_aiv_urma_work_queue.h:99-102`），不能硬编码。
4. **UB 布局**：`peer_entity` 48B + `work_queue_info` 104B + WQE 暂存区，各自偏移与对齐。
5. **完成语义**：每个任务是否请求 CQE；`drain` 与 `get_cq_ci` 如何配合。

## 查询顺序

```bash
API_Q=$ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/scripts/access.py
HW=$ASC_WORKSPACE/.asc_harness/resources/asc-comm

# 1. 类级契约
python3 $API_Q lookup wq.simd.init --read
python3 $API_Q lookup wq.simt.attach --read

# 2. 操作目录与成本
python3 $API_Q catalog --model simd --profile jetty_write --format json
python3 $API_Q lookup wq.simd.write_nbi              # wqe_cost 在 lookup 里

# 3. 容量与约束
python3 $HW/query.py specs --arch 3510 --metric sq_depth,cq_depth,max_sges,max_wqe_bytes --json
python3 $HW/query.py constraints --arch 3510 --json

# 4. 结构体布局
python3 $HW/query.py specs --arch 3510 --metric struct_size --json
```

## Buffer 划分

按下面的顺序分配 UB，每段单独对齐：

| 段 | 大小 | 依据 |
| --- | --- | --- |
| `peer_entity` | 48B | `asccomm_work_queue_impl_layout.h` 的 `static_assert` |
| `work_queue_info` | 104B | 同上 |
| WQE 暂存区 | 见 `max_wqe_bytes` | `jetty_write` profile |
| 业务数据缓冲 | 按传输量 | `max_transfer_bytes` |

多 peer 场景下这三块 UB 可以跨 peer 复用，但每轮必须由构造函数重新填充，不能残留上一 peer 的状态。

## 流水与同步

- WQE 在 `PIPE_S` 组装，搬运走 `PIPE_MTE3`，两者之间需要 `sync_action<PIPE_S, PIPE_MTE3>`。
- 搬运到 SQ 后才能发门铃；门铃前需要保证 WQE 已落 DDR。
- SIMT 下门铃要求第一个 warp 的 lane 0~15 同时活跃，group size 小于 16 会 trap。

## 接口选型决策

| 需求 | 接口 | 代价 |
| --- | --- | --- |
| 单段连续写 | `write_nbi` | 一次 WQE，最省 |
| 多段不连续 | `write_nbi<SGE_NUM>` | 受 `max_sges` 约束 |
| 小标记值 | `write_value_nbi` | 省掉本地缓冲读取 |
| 需要通知对端 | `write_with_notify_nbi` | 额外通知开销 |
| 攒批提交 | `do_commit=false` + `ring_doorbell` | 完成延迟增加 |

## 输出要求

设计文档必须包含：

1. 执行模型与对端解析方式，附 `override_id`。
2. UB 布局表，每段附字节数与来源。
3. 调用序列，标注每步依据的接口与同步点。
4. 容量预算：最大并发 WQE 数、SGE 数、传输字节数，附规格条目 `spec_key`。
5. 已知边界：哪些结论只在特定架构成立，附架构号。

## 边界

- 只做设计，不生成实现代码。
- 不替代真机验证；设计里的性能预期是推断，不是实测。
- 架构号未确定时先按[平台识别]($ASC_WORKSPACE/.asc_harness/resources/asc-comm-apis/references/platform-identification.md)确认。
