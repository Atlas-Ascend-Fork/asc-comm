# Test cases

Use `-t` to select tests by name or group and `-p` to select them by prefix. In `d2d_read`, the initiator reads from the peer. In `d2d_write`, the initiator writes to the peer. The term `bidir` indicates reverse traffic. The minimum device count is the number of logical devices needed to run at least one variant. Use `--plan --devices 0,1,2,3 -j` to inspect the direction, participants and defaults for each variant.

[Capability matrix](capabilities.md) · [Architecture and measurement](design.md)

## Host transfers (`host`)

| Test | Minimum devices | Measurement |
|---|---|---|
| `h2d_runtime` | 1 | Host → NPU |
| `d2h_runtime` | 1 | NPU → Host |
| `h2d_bidir_runtime` | 1 | Host → NPU with reverse traffic |
| `d2h_bidir_runtime` | 1 | NPU → Host with reverse traffic |
| `h2all_runtime` | 2 | Host → NPU |
| `all2h_runtime` | 2 | NPU → Host |
| `h2all_bidir_runtime` | 2 | Host → NPU with reverse traffic |
| `all2h_bidir_runtime` | 2 | NPU → Host with reverse traffic |

## Local memory access (`local`)

| Test | Minimum devices | Measurement |
|---|---|---|
| `local_copy_runtime` | 1 | Device-local copy |
| `local_copy_direct_simt` | 1 | Device-local copy |
| `local_read_direct_simt` | 1 | Device-local read |
| `local_write_direct_simt` | 1 | Device-local write |
| `local_copy_direct_mte` | 1 | Device-local copy |
| `local_read_direct_mte` | 1 | Device-local read |

## Peer transfers (`p2p`)

| Test | Minimum devices | Measurement |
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

## Multiple peers and channel scaling (`multi`)

| Test | Minimum devices | Measurement |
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

## Submission and completion (`queue`)

| Test | Minimum devices | Measurement |
|---|---|---|
| `submit_completion` | 2 | Immediate vs deferred |
| `batch_vs_normal` | 2 | Batch vs deferred requests |
| `completion_density` | 2 | CQE per request vs tail |
| `queue_pressure` | 2 | Requests per drain |
| `work_queue` | 2 | Work queue publication |
| `wq_cooperation` | 2 | Deferred write by thread, warp or group |

## Latency and control overhead (`latency`)

| Test | Minimum devices | Measurement |
|---|---|---|
| `d2d_latency_direct_simt` | 2 | Dependent pointer chain |
| `notify_ack` | 2 | Remote sequence acknowledgment |
| `control_overhead` | 1 | Empty event, process barrier and 32-byte requests |

## Path comparisons (`comparison`)

| Test | Minimum devices | Measurement |
|---|---|---|
| `aicpu_ts` | 1 | Local SDMA and remote UDMA |
| `access_paths` | 2 | Direct vs channel |
| `engine_comparison` | 2 | UB_CTP across engines |
| `api_comparison` | 2 | Channel vs work queue |
| `pm_comparison` | 2 | SIMD vs SIMT per API |
