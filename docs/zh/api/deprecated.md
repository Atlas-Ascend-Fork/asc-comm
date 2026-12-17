# 废弃接口

以下接口自CANN9.3.0版本起已标记为废弃，并将在2027年12月31日之后的版本中移除。建议用户不再使用这些接口，迁移至对应的替换接口。

## AIN API

AIN接口命名已调整，命名空间由`AscendC`调整为`asc`，原接口名已标记为废弃（自9.3.0起，计划2027年12月31日之后的版本移除），请使用对应新接口。

- `Ain（废弃）`类

    `Ain`类已标记为废弃，请使用[ain](./aicore/ain/ain.md)类。

- `Put（废弃）`接口

    此接口已标记为废弃，请使用[put](./aicore/ain/put.md)接口。

- `PutValue（废弃）`接口

    此接口已标记为废弃，请使用[put_value](./aicore/ain/put_value.md)接口。

- `Get（废弃）`接口

    此接口已标记为废弃，请使用[get](./aicore/ain/get.md)接口。

- `Flush（废弃）`接口

    此接口已标记为废弃，请使用[flush](./aicore/ain/flush.md)接口。

- `FlushAsync（废弃）`接口

    此接口已标记为废弃，请使用[flush_async](./aicore/ain/flush_async.md)接口。

- `Wait（废弃）`接口

    此接口已标记为废弃，请使用[wait](./aicore/ain/wait.md)接口。

- `Signal（废弃）`接口

    此接口已标记为废弃，请使用[signal](./aicore/ain/signal.md)接口。

- `ReadSignal（废弃）`接口

    此接口已标记为废弃，请使用[read_signal](./aicore/ain/read_signal.md)接口。

- `WaitSignal（废弃）`接口

    此接口已标记为废弃，请使用[wait_signal](./aicore/ain/wait_signal.md)接口。

- `AinBarrierSession（废弃）`类

    `AinBarrierSession`类已标记为废弃，请使用[ain_barrier_session](./aicore/ain/ain_barrier_session.md)类。

- `Sync（废弃）`接口

    此接口已标记为废弃，请使用[sync](./aicore/ain/sync.md)接口。

- `GetPeerPointer（废弃）`接口

    此接口已标记为废弃，请使用[get_peer_pointer](./aicore/ain/get_peer_pointer.md)接口。

## CommRW API

CommRW接口命名已调整，原接口名已标记为废弃（自9.3.0起，计划2027年12月31日之后的版本移除），请使用对应新接口。

- `Init（废弃）`接口

    此接口已标记为废弃，请使用[init](./aicore/asccomm/init.md)接口。

- `MakeBatchHandle（废弃）`接口

    此接口已标记为废弃，请使用[make_batch_handle](./aicore/asccomm/make_batch_handle.md)接口。

- `GetHandleRef（废弃）`接口

    此接口已标记为废弃，请使用[get_handle_ref](./aicore/asccomm/get_handle_ref.md)接口。

- `WriteNbi（废弃）`接口

    此接口已标记为废弃，请使用[write_nbi](./aicore/asccomm/write_nbi.md)接口。

- `WriteValueNbi（废弃）`接口

    此接口已标记为废弃，请使用[write_value_nbi](./aicore/asccomm/write_value_nbi.md)接口。

- `WriteReduceNbi（废弃）`接口

    此接口已标记为废弃，请使用[write_reduce_nbi](./aicore/asccomm/write_reduce_nbi.md)接口。

- `WriteWithNotifyNbi（废弃）`接口

    此接口已标记为废弃，请使用[write_with_notify_nbi](./aicore/asccomm/write_with_notify_nbi.md)接口。

- `AtomicFAA（废弃）`接口

    此接口已标记为废弃，请使用[atomic_faa_nbi](./aicore/asccomm/atomic_faa_nbi.md)接口。

- `AtomicCAS（废弃）`接口

    此接口已标记为废弃，请使用[atomic_cas_nbi](./aicore/asccomm/atomic_cas_nbi.md)接口。

- `ReadNbi（废弃）`接口

    此接口已标记为废弃，请使用[read_nbi](./aicore/asccomm/read_nbi.md)接口。

- `Commit（废弃）`接口

    此接口已标记为废弃，请使用[commit](./aicore/asccomm/commit.md)接口。

- `BatchCommit（废弃）`接口

    此接口已标记为废弃，请使用[batch_commit](./aicore/asccomm/batch_commit.md)接口。

- `Drain（废弃）`接口

    此接口已标记为废弃，请使用[drain](./aicore/asccomm/drain.md)接口。

- `Lock（废弃）`接口

    此接口已标记为废弃，请使用[lock](./aicore/asccomm/lock.md)接口。

- `Unlock（废弃）`接口

    此接口已标记为废弃，请使用[unlock](./aicore/asccomm/unlock.md)接口。

## CCU API

以下CCU接口已标记为废弃（自9.3.0起，计划2027年12月31日之后的版本移除），请使用对应新接口。

- `asccomm_ccu_host_kernel_launch（废弃）`接口

    此接口已标记为废弃，请直接使用`<<<>>>`下发kernel。

- `HcommCcuHostKernelLaunch（废弃）`接口

    此接口已标记为废弃，请直接使用`<<<>>>`下发kernel。

- `HcommCcuGetLaunchHashTag（废弃）`接口

    此接口已标记为废弃，请使用[asccomm_ccu_get_launch_hash_tag](./ccu/host/asccomm_ccu_get_launch_hash_tag.md)接口。

## MC2 API

以下MC2接口已标记为废弃（自9.3.0起，计划2027年12月31日之后的版本移除）。

- `AlltoAllvWrite（废弃）`接口

    此接口已标记为废弃。
