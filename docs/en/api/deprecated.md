# Deprecated APIs

<!-- md-trans-meta sourceCommit=59850a290690ad7daa827da03e5a5c0680bd6e91 translatedAt=2026-12-22T08:53:38.533Z pushedAt=2026-12-23T09:31:20.253Z nl=2 -->

The following APIs are marked as deprecated starting from CANN 9.3.0 and will be removed in versions after December 31, 2027. You are advised to stop using these APIs and migrate to the corresponding replacement APIs.

## AIN API

AIN API naming has been adjusted. The namespace is changed from `AscendC` to `asc`, and the original API names are marked as deprecated (starting from 9.3.0, with removal planned in versions after December 31, 2027). Use the corresponding new APIs.

- `Ain (deprecated)` class

    The `Ain` class is marked as deprecated. Use the [ain](./aicore/ain/ain.md) class.

- `Put (deprecated)` API

    This API is marked as deprecated. Use the [put](./aicore/ain/put.md) API.

- `PutValue (deprecated)` API

    This API is marked as deprecated. Use the [put_value](./aicore/ain/put_value.md) API.

- `Get (deprecated)` API

    This API is marked as deprecated. Use the [get](./aicore/ain/get.md) API.

- `Flush (deprecated)` API

    This API is marked as deprecated. Use the [flush](./aicore/ain/flush.md) API.

- `FlushAsync (deprecated)` API

    This API is marked as deprecated. Use the [flush_async](./aicore/ain/flush_async.md) API.

- `Wait (deprecated)` API

    This API is marked as deprecated. Use the [wait](./aicore/ain/wait.md) API.

- `Signal (deprecated)` API

    This API is marked as deprecated. Use the [signal](./aicore/ain/signal.md) API.

- `ReadSignal (deprecated)` API

    This API is marked as deprecated. Use the [read_signal](./aicore/ain/read_signal.md) API.

- `WaitSignal (deprecated)` API

    This API is marked as deprecated. Use the [wait_signal](./aicore/ain/wait_signal.md) API.

- `AinBarrierSession (deprecated)` class

    The `AinBarrierSession` class is marked as deprecated. Use the [ain_barrier_session](./aicore/ain/ain_barrier_session.md) class.

- `Sync (deprecated)` API

    This API is marked as deprecated. Use the [sync](./aicore/ain/sync.md) API.

- `GetPeerPointer (deprecated)` API

    This API is marked as deprecated. Use the [get_peer_pointer](./aicore/ain/get_peer_pointer.md) API.

## CommRW API

CommRW API naming has been adjusted. The original API names are marked as deprecated (starting from 9.3.0, with removal planned in versions after December 31, 2027). Use the corresponding new APIs.

- `Init (deprecated)` API

    This API is marked as deprecated. Use the [init](./aicore/asccomm/init.md) API.

- `MakeBatchHandle (deprecated)` API

    This API is marked as deprecated. Use the [make_batch_handle](./aicore/asccomm/make_batch_handle.md) API.

- `GetHandleRef (deprecated)` API

    This API is marked as deprecated. Use the [get_handle_ref](./aicore/asccomm/get_handle_ref.md) API.

- `WriteNbi (deprecated)` API

    This API is marked as deprecated. Use the [write_nbi](./aicore/asccomm/write_nbi.md) API.

- `WriteValueNbi (deprecated)` API

    This API is marked as deprecated. Use the [write_value_nbi](./aicore/asccomm/write_value_nbi.md) API.

- `WriteReduceNbi (deprecated)` API

    This API is marked as deprecated. Use the [write_reduce_nbi](./aicore/asccomm/write_reduce_nbi.md) API.

- `WriteWithNotifyNbi (deprecated)` API

    This API is marked as deprecated. Use the [write_with_notify_nbi](./aicore/asccomm/write_with_notify_nbi.md) API.

- `AtomicFAA (deprecated)` API

    This API is marked as deprecated. Use the [atomic_faa_nbi](./aicore/asccomm/atomic_faa_nbi.md) API.

- `AtomicCAS (deprecated)` API

    This API is marked as deprecated. Use the [atomic_cas_nbi](./aicore/asccomm/atomic_cas_nbi.md) API.

- `ReadNbi (deprecated)` API

    This API is marked as deprecated. Use the [read_nbi](./aicore/asccomm/read_nbi.md) API.

- `Commit (deprecated)` API

    This API is marked as deprecated. Use the [commit](./aicore/asccomm/commit.md) API.

- `BatchCommit (deprecated)` API

    This API is marked as deprecated. Use the [batch_commit](./aicore/asccomm/batch_commit.md) API.

- `Drain (deprecated)` API

    This API is marked as deprecated. Use the [drain](./aicore/asccomm/drain.md) API.

- `Lock (deprecated)` API

    This API is marked as deprecated. Use the [lock](./aicore/asccomm/lock.md) API.

- `Unlock (deprecated)` API

    This API is marked as deprecated. Use the [unlock](./aicore/asccomm/unlock.md) API.

## CCU API

The following CCU APIs are marked as deprecated (starting from 9.3.0, with removal planned in versions after December 31, 2027). Use the corresponding new APIs.

- `asccomm_ccu_host_kernel_launch (deprecated)` API

    This API is marked as deprecated. Directly use `<<<>>>` to deliver the kernel.

- `HcommCcuHostKernelLaunch (deprecated)` API

    This API is marked as deprecated. Directly use `<<<>>>` to deliver the kernel.

- `HcommCcuGetLaunchHashTag (deprecated)` API

    This API is marked as deprecated. Use the [asccomm_ccu_get_launch_hash_tag](./ccu/host/asccomm_ccu_get_launch_hash_tag.md) API.

## MC² API

The following MC² APIs are marked as deprecated (starting from 9.3.0, with removal planned in versions after December 31, 2027).

- `AlltoAllvWrite (deprecated)` API

    This API is marked as deprecated.
