# 模式：算子实现

适用：基于 Jetty 实现一个通信算子（自定义 AllReduce、点对点流水、融合通信算子等）。

## 实现前必须确定的事实

1. **执行模型**：SIMD 还是 SIMT。决定头文件、命名空间和 `override_id` 前缀。
2. **对端解析方式**：`asccomm_peer` 构造（从 channel 列表解析）还是 `peer_attach`（复用已解析实体）。
3. **队列元数据布局**：`asccomm_work_queue_info` 的 104 字节布局，`sq_depth` / `cq_depth` / `num_wqebb_bytes` 从哪里来。
4. **Buffer 划分**：UB 里 peer_entity(48B) + work_queue_info(104B) + WQE 暂存区各自的偏移与对齐。
5. **完成语义**：每个任务是否请求 CQE；`drain` 与 `get_cq_ci` 的配合。

## 查询顺序

```bash
API_Q=.asc_harness/modules/apis/scripts/access.py
HW=.asc_harness/modules/facts

# 1. 看类级契约
python3 $API_Q lookup wq.simd.init --read
python3 $API_Q lookup wq.simt.attach --read

# 2. 看要用的操作
python3 $API_Q catalog --model simd --profile jetty_write

# 3. 核对容量与约束
python3 $HW/query.py specs --arch 3510 --metric sq_depth,cq_depth,max_sges --json
python3 $HW/query.py constraints --arch 3510 --json

# 4. 看布局断言
python3 $HW/query.py specs --arch 3510 --metric struct_size --json   # peer_entity 48B / work_queue_info 104B
```

## 参考样例

- `examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/`：SIMD 单 peer 完整序列
- `examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/`：SIMT warp 协作与延迟发布

用 `search --api <method>` 可以直接反查样例中的调用位置（返回 `path:start_line-end_line`）。
