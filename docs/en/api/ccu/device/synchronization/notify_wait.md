# notify_wait

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:45:40.836Z pushedAt=2026-12-23T09:31:20.241Z nl=2 -->

## Supported Products

<!-- npu="950" id1 -->
- Ascend 950PR&950DT products: Supported
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3 products: Not supported
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2 products: Not supported
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2 inference products: Not supported
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas inference products: Not supported
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas training products: Not supported
<!-- end id6 -->

## Function Description

Header file: `#include <ccu/ccu_api/asc_ccu.h>`

Blocks and waits for the notify flags corresponding to `mask` in the local synchronization register until all of them are set to 1, then continues execution. These flags are set by [notify_record](notify_record.md) on the peer die through the channel.

> [!NOTE] Note
> Applicable scenarios: both intra-node cross-device and cross-node. The signal is delivered to the peer end through the channel.

## Prototype

```cpp
namespace asc {
namespace ccu {
ccu_result notify_wait(ChannelHandle channel, uint32_t local_notify_idx, uint16_t mask = 1);
} // namespace ccu
} // namespace asc
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| channel | Input | Communication channel handle, of type [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md). |
| local_notify_idx | Input | Local-end notify slot index, with a value range of 0 to 7. It is pre-agreed by both communicating parties at the protocol layer and is not automatically paired by the framework. |
| mask | Input | 16-bit event mask that specifies the local notify flags to wait for. The default value is `1`, that is, bit0. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; otherwise, it returns a failure value.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |

## Constraints

- `notify_wait` can be called inside the body of a hardware loop.
- All channels in the same kernel must belong to the same die. Channels of different dies cannot be mixed into the same kernel. This constraint is uniformly checked by `<<<>>>`, and `ccu_result::CCU_E_PARA` is returned when it is violated.
- The `remote_notify_idx` of `notify_record` and the `local_notify_idx` of `notify_wait` are numerically identical: the slot numbers are agreed to be consistent by both communicating parties at the protocol layer. The framework does not verify whether the two sides are consistent, nor does it automatically pair them.
- `notify_record` and `notify_wait` use the same `mask`.
- A single [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md) provides up to 8 notify slots, so `local_notify_idx` ranges from 0 to 7.
- The local `notify_wait` must be paired with the [notify_record](notify_record.md) sent by the remote die through the corresponding channel, which sets the local notify flag. The remote side may send the notification before or after the local side starts waiting. Calling `notify_record` on the local side only notifies the remote side and cannot substitute for the remote side sending the notification that the local side is waiting for. If the remote side never sends a matching notification, this API blocks indefinitely, which may cause a hardware-level deadlock.

## Examples

```cpp
// For simplicity, the return value reception and error handling are omitted.
using namespace asc::ccu;

// User-defined kernel input parameter structure, passed through the kernelArg of <<<>>> after the Host side establishes the link.
struct my_kernel_arg {
    ChannelHandle channel;
};

// Scenario: die B waits for die A to complete the write operation before reading the data.
// Within the CCU kernel function body of die B.
__ccu_host__ void receiver_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*. Cast it to the user input parameter structure first.
    // Wait for the signal from die A, bit0 of local-end notify slot 3.
    // Corresponds to notify_record(channel, /*remote_notify_idx=*/3, 0x1) on the die A side.
    notify_wait(params->channel, /*local_notify_idx=*/3, 0x1);

    // After this, the data written by die A can be safely read.
    remote_addr remote;
    local_addr dst;
    variable len;
    event evt;
    read(params->channel, dst, remote, len, evt);
    event_wait(evt);
    return;
}
```
