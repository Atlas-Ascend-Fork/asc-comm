# 模式：性能优化

适用：Jetty 通信路径的时延或带宽不达标。

## 先定位瓶颈

不要先猜优化手段。按下面的顺序确认瓶颈在哪一层：

| 瓶颈层 | 观测 | 对应事实 |
| --- | --- | --- |
| 提交开销 | 单次 `write_nbi` 耗时高 | WQE 组装成本、`wqe_cost` 字段 |
| 发布开销 | `ring_doorbell` 占比高 | DWQE 128B 搬运、SIMT 门铃 lane 约束 |
| 完成等待 | `drain` 占比高 | CQE 生成规则、`get_cq_ci` 轮询 |
| 队列容量 | 频繁 `drain_until` | `sq_depth` / `cq_depth` 与 WQEBB 用量 |
| 传输上限 | 大包被拆分 | `max_transfer_bytes`、URMA 256MB / ROCE 2GB-1 |

## 查询命令

```bash
API_Q=.asc_harness/modules/apis/scripts/access.py
HW=.asc_harness/modules/facts

python3 $API_Q catalog --profile jetty_write --format json   # 浏览 profile 成员
python3 $API_Q lookup wq.simd.write_nbi              # wqe_cost / publish_mode / completion 在 lookup 里
python3 $API_Q lookup wq.simd.ring_doorbell --read
python3 $HW/query.py specs --arch 3510 --metric sq_depth,cq_depth,max_transfer_bytes --json
python3 $HW/query.py compare --a 3510 --b 2201 --json
```

## 优化手段与适用边界

- **批量提交**：`do_commit=false` 攒批，最后一次性 `ring_doorbell`。代价是完成延迟增加，且必须保证 drain 前已发布。
- **多 SGE**：`write_nbi<SGE_NUM>` 用一次 WQE 描述多段，减少提交次数。受 `max_sges` 约束。
- **值内联**：`write_value_nbi` 省掉本地数据缓冲读取，适合小 marker。
- **SIMT 协作**：warp 内分工组装 WQE，注意门铃只能由满足 lane 约束的线程发起。

## 输出要求

给出优化建议时附：命中的 `override_id`、依赖的规格条目及其 `source_key`、该优化在当前架构上是否成立（`compare` 结果）。
