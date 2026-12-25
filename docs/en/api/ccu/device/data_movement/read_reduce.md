# read_reduce

<!-- md-trans-meta sourceCommit=c2aeb1c13804413858f523016a7138ae541a2f1f translatedAt=2026-12-22T08:19:48.604Z pushedAt=2026-12-23T09:31:20.217Z nl=2 -->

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

Asynchronously reads data from the remote on-chip memory through the established [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md) and merges it with the existing data in the local on-chip memory using the specified operator (`local = reduce(local, fetch_from_remote, op_type)`). When the hardware completes, the flag bit corresponding to `mask` in `evt` is automatically set to **1**.

The supported data paths are:

- Remote on-chip memory -> local on-chip memory

## Prototype

```cpp
ccu_result read_reduce(ChannelHandle ch, local_addr local, remote_addr remote,
                      variable len, HcclDataType data_type, HcclReduceOp op_type,
                      event evt, uint16_t mask = 1);
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| ch | Input | Cross-rank channel handle. |
| local | Input/Output | Destination address in the local on-chip memory, of type `local_addr`. It is also the accumulation side of the reduction. A valid initial value must be written before the call; after the hardware completes, it is updated to the reduction result. |
| remote | Input | Remote source address, type is `remote_addr`. |
| len | Input | Number of bytes to operate on, of type `variable`. The actual value is taken from the corresponding general-purpose register at execution time. |
| data_type | Input | Data type. For values, see the `HcclDataType` enumeration. Only `HCCL_DATA_TYPE_INT8`, `HCCL_DATA_TYPE_INT16`, `HCCL_DATA_TYPE_INT32`, `HCCL_DATA_TYPE_UINT32`, `HCCL_DATA_TYPE_FP16`, `HCCL_DATA_TYPE_BFP16`, and `HCCL_DATA_TYPE_FP32` are supported. |
| op_type | Input | Reduction operator. For values, see the `HcclReduceOp` enumeration. Only `HCCL_REDUCE_SUM` (sum), `HCCL_REDUCE_MAX` (maximum), and `HCCL_REDUCE_MIN` (minimum) are supported. `HCCL_REDUCE_PROD` is not supported; passing it is rejected and an exception is thrown (with an error code). When the SUM operation is used, the sum result of low-precision input data is first promoted to a higher precision and then adjusted back to the same precision as the input data. |
| evt | Input | Completion event object. When the hardware reduction read completes, the flag bit corresponding to `mask` in `evt` is automatically set to **1**. The downstream code waits by calling `event_wait(evt, mask)`. |
| mask | Input | 16-bit event mask, specifying which flag bits of `evt` are set when the hardware completes. The default value is `1`, meaning that only **bit0** is set. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; other values indicate failure.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `local`/`remote`/`len`/`evt` handle is not created in the current kernel. |

## Constraints

- `len` must be greater than 0; otherwise, the hardware exhibits undefined behavior. The caller must ensure this constraint.
- `len` must be less than 256 MB. The caller must ensure this upper limit; if it is exceeded, the hardware exhibits undefined behavior. Overlong data must be split into multiple transfers.
- The parameter order is destination first and source second: `read_reduce(ch, local, remote, ...)`, where `local` is also the accumulation side of the reduction.
- All [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md) objects in the same kernel must belong to the same die. Channels from different dies cannot be mixed in the same kernel. Die consistency is uniformly verified by `<<<>>>`; if inconsistent, `ccu_result::CCU_E_PARA` is returned instead of the return value of this API.
- `local` must have a valid initial value (such as 0 or negative infinity) written before the call; otherwise, the reduction result is undefined.
- When `data_type`/`op_type` exceeds the supported range, the API throws an exception carrying an error code, which is uniformly caught by `<<<>>>` and is not expressed through the return value.
- This API is asynchronous. You must wait for the reduction to complete by calling `event_wait(evt, mask)` before reading the result.
- `mask` cannot be `0x0`, and the flag bits are limited to bit0~bit15: `0x0` contains no flag bit, sets no flag, and waits for no signal, so it is invalid input. When more than 16 flag bits need to be occupied, they must be split across multiple `event` objects for setting and waiting separately. This constraint must be ensured by the caller.

## Examples

```cpp
// For simplicity, the return value reception and error handling are omitted.
using namespace asc::ccu;

// User-defined kernel input parameter structure. After the link is established on the host side, it is passed in through the kernelArg of <<<>>>.
struct my_kernel_arg {
    ChannelHandle channel_handle;
};

// Scenario: Read from the remote on-chip memory and perform FP16 SUM reduction with the local data.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    auto *params = static_cast<my_kernel_arg *>(arg);  // ccu_kernel_arg is void*. Cast it to the user input parameter structure first.
    ChannelHandle ch = params->channel_handle;
    local_addr dst;      // dst must be pre-written with an initial value (for example, 0.0).
    remote_addr remote;
    variable len;
    event evt;

    read_reduce(ch, dst, remote, len, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM, evt);
    event_wait(evt);
    return;
}
```
