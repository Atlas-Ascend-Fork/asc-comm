# read

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:20:12.388Z pushedAt=2026-12-23T09:31:20.219Z nl=2 -->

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

Asynchronously reads data from the peer on-chip memory to the local end through the established [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md). When the hardware completes the operation, it automatically sets the flag bit corresponding to `mask` in `evt` to 1.

The supported data paths are:

- Remote on-chip memory -> local on-chip memory
- Remote on-chip memory -> local CCU Buffer

## Prototype

- Remote on-chip memory -> local on-chip memory

    ```cpp
    ccu_result read(ChannelHandle ch, local_addr local, remote_addr remote,
                   variable len, event evt, uint16_t mask = 1);
    ```

- Remote on-chip memory -> local CCU Buffer

    ```cpp
    ccu_result read(ChannelHandle ch, ccu_buffer local, remote_addr remote,
                   variable len, event evt, uint16_t mask = 1);
    ```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| ch | Input | Cross-rank channel handle. |
| local | Input/Output | Local destination address.<br>&bull;Remote on-chip memory -> local on-chip memory: type is `local_addr`.<br>&bull;Remote on-chip memory -> local CCU Buffer: type is `ccu_buffer`, with a maximum of 4096 bytes per slice. |
| remote | Input | Remote source address, type is `remote_addr`. |
| len | Input | Number of bytes to read, type is `variable`. The actual value is taken from the corresponding general-purpose register during the execution phase. For "peer on-chip memory -> local CCU Buffer", it must not exceed 4096 bytes. |
| evt | Input | Completion event object. When the hardware completes the read, it automatically sets the flag bit corresponding to `mask` in `evt` to **1**. Downstream calls `event_wait(evt, mask)` to wait. |
| mask | Input | 16-bit event mask, specifying which flag bits of `evt` are set when the hardware completes. The default value is `1`, meaning that only bit0 is set. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; otherwise, returns a failure value.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `local`/`remote`/`len`/`evt` handle is not created in the current kernel. |

## Constraints

- `len` must be greater than 0; otherwise, the hardware exhibits undefined behavior. The caller must ensure this constraint.
- For "peer on-chip memory -> local on-chip memory", `len` must be less than 256 MB. This upper limit must be ensured by the caller on its own; if exceeded, the hardware exhibits undefined behavior.
- The parameter order is destination first and source last: `read(ch, local, remote, ...)`, which is the opposite of `write`. Reversing the order causes a compile-time error due to type mismatch.
- All [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md) objects in the same kernel must belong to the same die. Channels from different dies must not be mixed in the same kernel. Die consistency is uniformly verified by `<<<>>>`; if inconsistent, `ccu_result::CCU_E_PARA` is returned instead of the return value of this API.
- For "peer on-chip memory -> local CCU Buffer", `len` must not exceed the size of a single `ccu_buffer` slice (4096 bytes). This upper limit must be ensured by the caller on its own; if exceeded, the hardware exhibits undefined behavior during the execution phase.
- This API is an asynchronous operation. You must wait for the read to complete by calling `event_wait(evt, mask)` before accessing the target memory.
- `mask` must not be `0x0`, and the flag bits are limited to bit0 through bit15: `0x0` contains no flag bits, sets no flag, and waits for no signal, which is invalid input. When more than 16 flag bits are required, they must be split across multiple `event` objects for separate setting and waiting. This constraint must be ensured by the caller on its own.

## Examples

```cpp
// For simplicity, the return value reception and error handling are omitted.
using namespace asc::ccu;

// User-defined kernel input parameter structure. After link establishment on the host side, it is passed in through the kernelArg of <<<>>>.
struct my_kernel_arg {
    ChannelHandle channel_handle;
};

// Scenario 1: Read from the peer on-chip memory to the local on-chip memory.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first cast to the user input parameter structure.
    ChannelHandle ch = params->channel_handle;
    local_addr dst;
    remote_addr remote;
    variable len;
    event evt;

    read(ch, dst, remote, len, evt);    // local comes first, remote comes second.
    event_wait(evt);
    return;
}

// Scenario 2: Read from the peer on-chip memory to the local CCU Buffer.
__ccu_host__ void my_kernel2(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*, first cast to the user input parameter structure.
    ChannelHandle ch = params->channel_handle;
    ccu_buffer buf;
    remote_addr remote;
    variable len;
    event evt;

    read(ch, buf, remote, len, evt);
    event_wait(evt);
    return;
}
```
