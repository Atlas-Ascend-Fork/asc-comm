# 测试用例

`-t` 接受用例名或场景名。`-p` 按前缀选择。`d2d_read` 表示发起端读取对端数据，`d2d_write` 表示发起端向对端写入，`bidir` 表示有反向流量。最少设备数表示执行该用例中至少一个变体所需的逻辑设备数量。用 `--plan --devices 0,1,2,3 -j` 查看每个变体的方向、参与者和默认参数。

[通信能力矩阵](capabilities.md) · [架构与测量方法](design.md)

## Host 传输（`host`）

| 用例 | 最少设备数 | 测试内容 |
|---|---|---|
| `h2d_runtime` | 1 | Host → NPU |
| `d2h_runtime` | 1 | NPU → Host |
| `h2d_bidir_runtime` | 1 | Host → NPU with reverse traffic |
| `d2h_bidir_runtime` | 1 | NPU → Host with reverse traffic |
| `h2all_runtime` | 2 | Host → NPU |
| `all2h_runtime` | 2 | NPU → Host |
| `h2all_bidir_runtime` | 2 | Host → NPU with reverse traffic |
| `all2h_bidir_runtime` | 2 | NPU → Host with reverse traffic |

## 本地访存（`local`）

| 用例 | 最少设备数 | 测试内容 |
|---|---|---|
| `local_copy_runtime` | 1 | Device-local copy |
| `local_copy_direct_simt` | 1 | Device-local copy |
| `local_read_direct_simt` | 1 | Device-local read |
| `local_write_direct_simt` | 1 | Device-local write |
| `local_copy_direct_mte` | 1 | Device-local copy |
| `local_read_direct_mte` | 1 | Device-local read |

## 点对点（`p2p`）

| 用例 | 最少设备数 | 测试内容 |
|---|---|---|
| `d2d_read_direct_simt` | 2 | Remote read |
| `d2d_write_direct_simt` | 2 | Remote write |
| `d2d_bidir_read_direct_simt` | 2 | Bidirectional read |
| `d2d_bidir_write_direct_simt` | 2 | Bidirectional write |
| `d2d_read_direct_mte` | 2 | Remote read |
| `d2d_write_direct_mte` | 2 | Remote write |
| `d2d_bidir_read_direct_mte` | 2 | Bidirectional read |
| `d2d_bidir_write_direct_mte` | 2 | Bidirectional write |
| `d2d_read_channel_simd` | 2 | Remote read |
| `d2d_write_channel_simd` | 2 | Remote write |
| `d2d_bidir_read_channel_simd` | 2 | Bidirectional read |
| `d2d_bidir_write_channel_simd` | 2 | Bidirectional write |
| `d2d_read_channel_simt` | 2 | Remote read |
| `d2d_write_channel_simt` | 2 | Remote write |
| `d2d_bidir_read_channel_simt` | 2 | Bidirectional read |
| `d2d_bidir_write_channel_simt` | 2 | Bidirectional write |
| `d2d_read_wq_simd` | 2 | Remote read |
| `d2d_write_wq_simd` | 2 | Remote write |
| `d2d_bidir_read_wq_simd` | 2 | Bidirectional read |
| `d2d_bidir_write_wq_simd` | 2 | Bidirectional write |
| `d2d_read_wq_simt` | 2 | Remote read |
| `d2d_write_wq_simt` | 2 | Remote write |
| `d2d_bidir_read_wq_simt` | 2 | Bidirectional read |
| `d2d_bidir_write_wq_simt` | 2 | Bidirectional write |
| `same_direction` | 2 | Push vs pull in one data direction |
| `ub_memory` | 2 | UB_MEM block scaling |
| `ccu_transfer` | 2 | CCU directed and bidirectional |

## 多端与通道扩展（`multi`）

| 用例 | 最少设备数 | 测试内容 |
|---|---|---|
| `all2one_read_channel_simd` | 3 | Multiple initiators |
| `one2all_read_channel_simd` | 3 | One initiator |
| `all2one_read_direct_simt` | 3 | Multiple initiators |
| `one2all_read_direct_simt` | 3 | One initiator |
| `all2one_write_channel_simd` | 3 | Multiple initiators |
| `one2all_write_channel_simd` | 3 | One initiator |
| `all2one_write_direct_simt` | 3 | Multiple initiators |
| `one2all_write_direct_simt` | 3 | One initiator |
| `channel_scaling` | 2 | Channels per peer |

## 提交与完成（`queue`）

| 用例 | 最少设备数 | 测试内容 |
|---|---|---|
| `submit_completion` | 2 | Immediate vs deferred |
| `batch_vs_normal` | 2 | Batch vs deferred requests |
| `completion_density` | 2 | CQE per request vs tail |
| `queue_pressure` | 2 | Requests per drain |
| `work_queue` | 2 | Work queue publication |
| `wq_cooperation` | 2 | Deferred write by thread, warp or group |

## 时延与控制开销（`latency`）

| 用例 | 最少设备数 | 测试内容 |
|---|---|---|
| `d2d_latency_direct_simt` | 2 | Dependent pointer chain |
| `notify_ack` | 2 | Remote sequence acknowledgment |
| `control_overhead` | 1 | Empty event, process barrier and 32-byte requests |

## 路径对比（`comparison`）

| 用例 | 最少设备数 | 测试内容 |
|---|---|---|
| `aicpu_ts` | 1 | Local SDMA and remote UDMA |
| `access_paths` | 2 | Direct vs channel |
| `engine_comparison` | 2 | UB_CTP across engines |
| `api_comparison` | 2 | Channel vs work queue |
| `pm_comparison` | 2 | SIMD vs SIMT per API |
