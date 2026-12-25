# Overview

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T08:09:57.339Z pushedAt=2026-12-23T09:31:20.205Z nl=2 -->

[AICPU_TS](../../../guide/programming_model/abstract_hardware_architecture.md#communication-engine) CommRW provides data-plane C APIs for communication threads and communication channels, used to describe local memory operations, cross-channel data transfer, notification synchronization, and batch submission operations. The installed public header file path is `"aicpu_ts/asccomm/asccomm_primitives.h"`. Type definitions such as `asccomm_data_type`, `asccomm_reduce_op`, and `asccomm_batch_transfer_desc` are defined in `"aicpu_ts/asccomm/asccomm_res_defs.h"`; the base definitions of `ThreadHandle` and `ChannelHandle` are provided by `hcomm_res_defs.h` of the runtime environment. After including `"aicpu_ts/asccomm/asccomm_primitives.h"`, all the above types can be used directly.

## API Type

- [Local operations](./local_operations/README.md): Local copy and local reduction operations on a Thread.
- [Remote operations](./remote_operations/README.md): Channel-based read/write, reduction read/write, write with notification, and batch descriptor transfer operations.
- [Synchronization and barrier](./synchronization_and_barrier/README.md): Thread Notify and Channel Notify synchronization, as well as Fence and Drain operations.
- [Other operations](./other_operations/README.md): Batch mode control, default timeout setting for Notify wait, and timeout setting for Thread resource acquisition.
