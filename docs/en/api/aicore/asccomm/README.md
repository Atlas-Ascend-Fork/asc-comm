# AI Core CommRW API

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:30:00.112Z pushedAt=2026-12-23T09:31:20.165Z nl=2 -->

Point-to-point communication interfaces on the AI Core side: tasks for read, write, write-with-notify, atomic operations and write-with-reduce can be submitted through `ChannelHandle`, and batch submission is supported via `batch_handle` (the `COMM_PROTOCOL_UB_CTP` protocol supports single-channel or multi-channel batches; the `COMM_PROTOCOL_ROCE` protocol supports single-channel batches only).

- [Device-Side API](./_dump_node_device.md)
  - [asccomm](./asccomm.md)
  - [init](./init.md)
  - [make_batch_handle](./make_batch_handle.md)
  - [get_handle_ref](./get_handle_ref.md)
  - [lock](./lock.md)
  - [unlock](./unlock.md)
  - [read_nbi](./read_nbi.md)
  - [write_nbi](./write_nbi.md)
  - [write_value_nbi](./write_value_nbi.md)
  - [write_with_notify_nbi](./write_with_notify_nbi.md)
  - [atomic_faa_nbi](./atomic_faa_nbi.md)
  - [atomic_cas_nbi](./atomic_cas_nbi.md)
  - [write_reduce_nbi](./write_reduce_nbi.md)
  - [commit](./commit.md)
  - [batch_commit](./batch_commit.md)
  - [drain](./drain.md)
- [Host-Side API](./_dump_node_host.md)
  - [make_multi_channel_handle](./make_multi_channel_handle.md)
  - [destroy_multi_channel_handle](./destroy_multi_channel_handle.md)
- [Data Structure](./_dump_node_data_structures.md)
  - [CommProtocol](./CommProtocol.md)
  - [wqe_entry](./wqe_entry.md)
  - [buf_desc](./buf_desc.md)
  - [asccomm_reduce_op](./asccomm_reduce_op.md)
