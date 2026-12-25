# get_res_by_channel

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:36:16.568Z pushedAt=2026-12-23T09:31:20.232Z nl=2 -->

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

Obtains the handle to a channel-shared `variable` slot within a CCU kernel.

This slot is a shared `variable` that has already been reserved on the local end when the channel establishes a link and is paired one-to-one with the remote end by slot number. This API does not consume additional general-purpose registers; it only wraps the existing slot into an operable `variable` object.

Typical scenario: the remote rank writes a value into shared `variable` slot N of the local channel through [write_variable_with_notify](../synchronization/write_variable_with_notify.md), and the local kernel uses `get_res_by_channel<variable>(ch, N)` to obtain the handle to the same slot and read the value sent by the remote end.

## Prototype

```cpp
namespace asc {
namespace ccu {
template <typename T>
T get_res_by_channel(ChannelHandle channel, uint32_t index);

// Currently only the variable specialization is supported:
template <>
variable get_res_by_channel<variable>(ChannelHandle channel, uint32_t var_index);
} // namespace ccu
} // namespace asc
```

## Parameters

The template parameter `T` is the type of the resource to obtain. Currently only `variable` is supported.

| Parameter | Input/Output | Description |
| --- | --- | --- |
| channel | Input | Cross-rank channel handle, of type [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md), which must have completed link establishment. |
| var_index | Input | Variable index within the channel (starting from 0), corresponding to one of the variable slots preallocated when the channel establishes a link. Each channel currently reserves 4 variable slots (`var_index` ranges from `[0, 3]`); values outside this range return `ccu_result::CCU_E_PARA`. |

## Return Value

Returns a `variable` object that points to the `var_index`-th shared `variable` slot of the channel. Its release right belongs to the channel and is not released when the returned `variable` is destroyed.

If the call fails, an exception is thrown (carrying an error code). Common error codes:

| Scenario | Error Code |
| --- | --- |
| `channel == nullptr`, invalid channel type, or the API is called outside the Kernel function body | `ccu_result::CCU_E_PTR` |
| `var_index` out of range (exceeding the size of the pre-allocated variable pool of the channel) | `ccu_result::CCU_E_PARA` |

## Constraints

- Can only be called within the Kernel function body.
- The allocation behavior is completely different from that of `variable v;` (ordinary construction), and the two are not interchangeable.
- The lifetime of the returned `variable` is managed by the channel and remains valid until the channel is destroyed.
- Currently, only `T = variable` is supported. Calling with other types results in a compile-time failure.

## Examples

```cpp
using namespace asc::ccu;

// User-defined kernel argument structure, filled on the Host side and passed in via kernelArg.
struct my_kernel_arg {
    ChannelHandle channel_handle;
};

// End-to-end scenario: the peer writes a value to variable slot 0 of the local end's channel via write_variable_with_notify,
// and the local end's kernel reads the value via get_res_by_channel.

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {  // arg is void*, pointing to my_kernel_arg passed in from the Host.
    auto* params = static_cast<my_kernel_arg*>(arg);
    ChannelHandle ch = params->channel_handle;

    // Obtain variable[0] preallocated for the channel, without allocating a new variable.
    variable sync_var = get_res_by_channel<variable>(ch, 0);

    // Wait for the peer write.
    notify_wait(ch, /*local_notify_idx=*/0);

    // At this point sync_var holds the value written by the peer, which can be read for subsequent computation.
    variable result;
    result = sync_var;

    return;
}
```
