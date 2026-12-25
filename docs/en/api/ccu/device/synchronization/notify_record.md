# notify_record

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:45:05.724Z pushedAt=2026-12-23T09:31:20.240Z nl=2 -->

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

The header file is `#include <ccu/ccu_api/asc_ccu.h>`.

Inside a CCU kernel, this API sends a completion signal to the peer die through a channel, setting the notify flag bit corresponding to `mask` in the peer synchronization register to 1, so that the peer's [notify_wait](notify_wait.md) can read the completion signal. The execution-time signal is transmitted through the channel as a die-to-die signal packet: within the same device across dies, it travels over the inter-die interconnect (HCCS); across devices or nodes, it travels over the RDMA network.

> [!NOTE] Note
> Applicable scenarios: same-node cross-device and cross-node. The signal is delivered to the peer through the channel.

## Prototype

```cpp
namespace asc {
namespace ccu {
ccu_result notify_record(ChannelHandle channel, uint32_t remote_notify_idx, uint16_t mask = 1);
} // namespace ccu
} // namespace asc
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| channel | Input | Communication channel handle, of type [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md). |
| remote_notify_idx | Input | Peer notify slot index, ranging from 0 to 7, pre-agreed by both communication parties at the protocol layer. The framework does not automatically pair them. |
| mask | Input | 16-bit event mask that specifies the peer notify flag to set. The default value is `1`, that is, bit0. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; otherwise, it returns a failure value.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_SUPPORT` | Calling this API inside the loop body of a hardware loop is not supported. |

## Constraints

- It cannot be called inside a hardware loop body. Calling it returns `ccu_result::CCU_E_NOT_SUPPORT`. The loop body is replicated into multiple copies for parallel execution, and each copy executes `notify_record` once, making the set-bit semantics ambiguous.
- All channels in the same kernel must belong to the same die. Channels of different dies cannot be mixed into the same kernel. This constraint is uniformly checked by `<<<>>>`, and `ccu_result::CCU_E_PARA` is returned when it is violated.
- The `remote_notify_idx` of `notify_record` and the `local_notify_idx` of `notify_wait` have the same value: the slot number is agreed to be consistent by both communication parties at the protocol layer. The framework does not verify whether the two sides are consistent, nor does it automatically pair them.
- `notify_record` and `notify_wait` use the same `mask`.
- A single [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md) provides at most 8 notify slots, so `remote_notify_idx` ranges from 0 to 7.

## Examples

```cpp
// For simplicity, the return value reception and error handling are omitted.
using namespace asc::ccu;

// User-defined kernel input structure, passed through the kernelArg of <<<>>> after the Host side establishes the link.
struct my_kernel_arg {
    ChannelHandle channel;
};

// Scenario: after die A completes the write operation, it notifies die B that the data can be read.
// Inside the CCU kernel function body of die A.
__ccu_host__ void sender_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first convert to the user input structure.
    // ... Execute the write operation to write data to the peer memory ...

    // Notify die B that bit0 of notify slot 3 is complete.
    notify_record(params->channel, /*remote_notify_idx=*/3, 0x1);
    return;
}

// Inside the CCU kernel function body of die B, corresponding to the kernel of die A.
__ccu_host__ void receiver_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first convert to the user input structure.
    // Wait for the signal from die A, bit0 of local notify slot 3.
    notify_wait(params->channel, /*local_notify_idx=*/3, 0x1);

    // After this, the data written by die A can be safely read.
    return;
}
```
