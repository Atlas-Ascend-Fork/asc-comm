# write_variable_with_notify

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:47:16.562Z pushedAt=2026-12-23T09:31:20.244Z nl=2 -->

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

Within a CCU kernel, this API combines "writing the variable value to the remote end" and "triggering the remote notify signal" into a single atomic operation. The hardware guarantees the completion order of "write the value first, then send the notification". The consumer waits for the signal through [notify_wait](notify_wait.md) and then reads the newly written value through `asc::ccu::get_res_by_channel<variable>(channel, remote_var_idx)`.

> [!CAUTION] Caution
> Do not split this API into two independent calls of "writing a variable" and "notify_record". The hardware layer does not guarantee the arrival order of two independent operations. When the consumer receives the notify signal and then reads the remote variable, there is a risk of reading a stale value. Only this API can guarantee the order at the hardware layer.

## Prototype

```cpp
namespace asc {
namespace ccu {
ccu_result write_variable_with_notify(ChannelHandle channel, variable var,
                                    uint32_t remote_var_idx, uint32_t remote_notify_idx,
                                    uint16_t mask = 1);
} // namespace ccu
} // namespace asc
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| channel | Input | Communication channel handle, which is the channel resource obtained through the link establishment process. The type is [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md). |
| var | Input | Local `variable` object whose current value is written to the remote end. |
| remote_var_idx | Input | Remote variable slot index. The consumer references the same slot through `get_res_by_channel<variable>(channel, remote_var_idx)`. |
| remote_notify_idx | Input | Remote notify slot index. It must use the same value as the `local_notify_idx` of the consumer's `notify_wait`. |
| mask | Input | 16-bit event mask that specifies the remote notify flag bits to set. The default value is `1`, that is, bit0. It must be consistent with the `mask` of the consumer's `notify_wait`. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; otherwise, returns a failure value.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_NOT_FOUND` | The variable handle corresponding to `var` is not created in the current kernel. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_SUPPORT` | Calling this API inside the loop body of a hardware loop is not supported. |

## Constraints

- It cannot be called inside the loop body of a hardware loop. `ccu_result::CCU_E_NOT_SUPPORT` is returned when it is called.
- All channels in the same kernel must belong to the same die. Channels of different dies cannot be mixed into the same kernel. This constraint is uniformly checked by `<<<>>>`, and `ccu_result::CCU_E_PARA` is returned when it is violated.
- `remote_var_idx` and `remote_notify_idx` are both channel-level slot numbers, passed in by the kernels on both ends respectively. The framework neither assigns the numbers nor checks whether the two ends are consistent. You must ensure that both ends use the same numbers; otherwise, the consumer will be blocked permanently.

## Examples

```cpp
// To simplify the example, the reception of return values and error handling are omitted.
using namespace asc::ccu;

// User-defined kernel input parameter structure, passed in through the kernelArg of <<<>>> after the link is established on the host side.
struct my_kernel_arg {
    ChannelHandle channel;
};

// Scenario: The producer sends the progress value to the consumer, and the consumer reads it after receiving the notification.
// Inside the producer CCU kernel function body (die A)
__ccu_host__ void producer_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first convert to the user input parameter structure.
    variable progress;
    progress = 100;  // Assign the immediate value 100.

    // Atomic operation: write to peer variable slot 2 + notify bit0 of peer notify slot 3.
    write_variable_with_notify(params->channel, progress,
                               /*remote_var_idx=*/2, /*remote_notify_idx=*/3, 0x1);
    return;
}

// Inside the consumer CCU kernel function body (die B)
__ccu_host__ void consumer_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first convert to the user input parameter structure.
    // Wait for the signal from die A.
    notify_wait(params->channel, /*local_notify_idx=*/3, 0x1);

    // Safely read the value written by die A (ensuring that the write is complete).
    variable received = get_res_by_channel<variable>(params->channel, /*var_idx=*/2);
    return;
}
```
