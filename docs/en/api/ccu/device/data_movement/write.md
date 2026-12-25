# write

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:24:08.778Z pushedAt=2026-12-23T09:31:20.222Z nl=2 -->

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

Asynchronously writes local data to the peer on-chip memory through the established [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md). When the hardware completes the operation, it automatically sets the flag bit corresponding to `mask` in `evt` to **1**.

The supported data paths are:

- Local on-chip memory -> remote on-chip memory
- Local CCU Buffer -> remote on-chip memory

## Prototype

- Local on-chip memory -> remote on-chip memory

    ```cpp
    ccu_result write(ChannelHandle ch, remote_addr remote, local_addr local,
                    variable len, event evt, uint16_t mask = 1);
    ```

- Local CCU Buffer -> remote on-chip memory

    ```cpp
    ccu_result write(ChannelHandle ch, remote_addr remote, ccu_buffer local,
                    variable len, event evt, uint16_t mask = 1);
    ```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| ch | Input | Cross-rank channel handle. |
| remote | Input | Destination address, whose type is `remote_addr`. |
| local | Input | Source address.<br>&bull;Local on-chip memory -> remote on-chip memory: type is `local_addr`.<br>&bull;Local CCU Buffer -> remote on-chip memory: type is `ccu_buffer`. |
| len | Input | Number of bytes to write, whose type is `variable`. The actual value is obtained from the corresponding general-purpose register at runtime. |
| evt | Input | Completion event object. When the hardware completes the write, it automatically sets the flag bit corresponding to `mask` in `evt` to 1. Downstream calls `event_wait(evt, mask)` to wait. |
| mask | Input | 16-bit event mask, specifying which flag bits of `evt` are set when the hardware completes. The default value is `1`, meaning that only **bit0** is set. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; otherwise, returns a failure value.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `remote`/`local`/`len`/`evt` handle is not created in the current kernel. |

## Constraints

- The parameter order is destination first and source second: `write(ch, remote, local, ...)`. Reversing the order causes a compile-time error because the types differ.
- `len` must be greater than 0; otherwise, the hardware exhibits undefined behavior. The caller must ensure this constraint.
- For "local on-chip memory -> remote on-chip memory", `len` must be less than 256 MB. This upper limit must be ensured by the caller; if exceeded, the hardware exhibits undefined behavior.
- For "local CCU Buffer -> remote on-chip memory", `len` must not exceed the size of a single `ccu_buffer` slice (4096 bytes). This upper limit must be ensured by the caller; if exceeded, the hardware exhibits undefined behavior.
- All [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md) objects in the same kernel must belong to the same die. Channels from different dies cannot be mixed in the same kernel. Die consistency is uniformly verified by `<<<>>>`; if inconsistent, `ccu_result::CCU_E_PARA` is returned instead of the return value of this API.
- This API is asynchronous. You must call `event_wait(evt, mask)` to wait for the write to complete before the remote data is guaranteed to be visible.
- `mask` cannot be `0x0`, and the flag bits are limited to bit0 through bit15: `0x0` contains no flag bit, sets no flag, and waits for no signal, which is invalid input. When more than 16 flag bits are required, they must be split across multiple `event` objects for separate setting and waiting. This constraint must be ensured by the caller.

## Examples

```cpp
// For simplicity, the return value reception and error handling are omitted.
using namespace asc::ccu;

// User-defined kernel input structure, passed in via the kernelArg of <<<>>> after link establishment on the host side.
struct my_kernel_arg {
    ChannelHandle channel_handle;
};

// Scenario 1: local on-chip memory -> peer on-chip memory
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first cast to the user input structure.
    ChannelHandle ch = params->channel_handle;
    remote_addr remote;
    local_addr src;
    variable len;
    event evt;

    write(ch, remote, src, len, evt);    // remote comes first, local comes after.
    event_wait(evt);
    return;
}

// Scenario 2: local CCU Buffer -> peer on-chip memory
__ccu_host__ void my_kernel2(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first cast to the user input structure.
    ChannelHandle ch = params->channel_handle;
    remote_addr remote;
    ccu_buffer buf;
    variable len;
    event evt;

    write(ch, remote, buf, len, evt);
    event_wait(evt);
    return;
}
```
