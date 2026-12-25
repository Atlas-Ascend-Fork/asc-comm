# local_reduce

<!-- md-trans-meta sourceCommit=839bfcdfccdfd3cec07d97848421a8e2054c7089 translatedAt=2026-12-22T08:20:12.079Z pushedAt=2026-12-23T09:31:20.218Z nl=2 -->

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

The header file is: `#include <ccu/ccu_api/asc_ccu.h>`

Merges the source data with the destination memory or multiple ccu_buffers using the specified operator (asynchronous). When the hardware completes, the flag bit corresponding to `mask` in `evt` is automatically set to **1**.

The supported data paths are:

- Local on-chip memory -> local on-chip memory (in-place reduction: `dst = reduce(dst, src, op_type)`, with the same input and output types)
- N local CCU Buffers -> `buffers[0]` (2 ≤ N ≤ 8, the hardware reduces N paths in one pass; the output type supports the same precision as the input, or promoted precision under `HCCL_REDUCE_SUM`. For details, see the `output_data_type` parameter description)

## Prototype

- Local on-chip memory -> local on-chip memory

    ```cpp
    ccu_result local_reduce(local_addr dst, local_addr src, variable len,
                           HcclDataType data_type, HcclReduceOp op_type,
                           event evt, uint16_t mask = 1);
    ```

- N local CCU Buffers -> `buffers[0]` (2 ≤ count ≤ 8)

    ```cpp
    ccu_result local_reduce(ccu_buffer* buffers, uint32_t count,
                           HcclDataType data_type, HcclDataType output_data_type,
                           HcclReduceOp op_type,
                           variable len, event evt, uint16_t mask = 1);
    ```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| dst | Input/Output | Destination on-chip memory address (`local_addr`, local on-chip memory -> local on-chip memory). A valid initial value must be written before the call; it is updated to the reduction result after the hardware completes. |
| src | Input | Source on-chip memory address (`local_addr`, local on-chip memory -> local on-chip memory). |
| buffers | Input/Output | Base address of the ccu_buffer array (`ccu_buffer*`, N local CCU Buffers -> `buffers[0]`), which cannot be `nullptr`. It is recommended to apply for it through `ccu::array<ccu_buffer>` to ensure physical contiguity. `buffers[0]` is the output location of the reduction result, and a valid initial value must be written before calling. In the precision expansion scenario (low-precision input + SUM, precision-upgraded output, such as INT8→FP32), the length of the passed ccu_buffer array must not be less than `max(count, expansion ratio)`; the expansion ratio is the ratio of the number of bytes of a single output element to that of a single input element (4 for INT8→FP32, 2 for INT8→FP16/BFP16, and 1 for same precision). For example, with 2 INT8 inputs upgraded to FP32 output, 4 ccu_buffers must be reserved instead of 2. Insufficient reservation will cause out-of-bounds hardware read/write and undefined behavior. |
| count | Input | Number of ccu_buffers actually participating in the reduction (N local CCU Buffers -> `buffers[0]`). The value range is `[2, 8]` (exceeding the upper limit throws an exception with an error code). `count == 0` is directly rejected and returns `ccu_result::CCU_E_PARA`; `count == 1` is not rejected but the hardware behavior is undefined. For the single ccu_buffer scenario, use the "local on-chip memory -> local on-chip memory" path. |
| data_type | Input | Input data type. For values, see the `HcclDataType` enumeration. The supported type set depends on the path and the reduction operator. For details, see [data_type supported data types](#data-type-table); values not in the supported set are rejected and an exception is thrown (with an error code). |
| output_data_type | Input | Output data type (only for the "N local CCU Buffers -> `buffers[0]`" path). For values, see the `HcclDataType` enumeration. Two combinations are supported: ① same precision - the value is the same as `data_type`; ② precision upgrade - supported only when `op_type == HCCL_REDUCE_SUM`, which reduces low-precision inputs and then upgrades them to high-precision output (for example, `HCCL_DATA_TYPE_INT8` → `HCCL_DATA_TYPE_FP32`; see "Examples - Scenario 2"). Other `data_type`/`output_data_type` combinations throw an exception with `ccu_result::CCU_E_NOT_SUPPORT` (see the returns description). In the precision-upgraded scenario, `buffers` must reserve ccu_buffers according to the precision expansion ratio. For details, see the `buffers` parameter description. |
| op_type | Input | Reduction operator. For values, see the `HcclReduceOp` enumeration. Only `HCCL_REDUCE_SUM`, `HCCL_REDUCE_MAX`, and `HCCL_REDUCE_MIN` are supported; `HCCL_REDUCE_PROD` is not supported, and passing it is rejected and an exception is thrown (with an error code). When the SUM operation is used, the sum of low-precision input data is first upgraded in precision and then adjusted back to the same precision as the input data (for the "N local CCU Buffers -> `buffers[0]`" path, if a precision-upgraded `output_data_type` is specified, the result is kept at the output precision and is not adjusted back to the input precision). |
| len | Input | Number of bytes to operate on, of type `variable`. The actual value is taken from the corresponding general-purpose register during the execution period.<br>&bull;Local on-chip memory -> local on-chip memory: total number of bytes to operate on.<br>&bull;N local CCU Buffers -> `buffers[0]`: number of bytes of each ccu_buffer participating in the reduction, which cannot exceed the single-chip size (4096 bytes). |
| evt | Input | Completion event object. When the hardware reduction completes, the flag bit corresponding to `mask` in `evt` is automatically set to 1, and the downstream calls `event_wait(evt, mask)` to wait. |
| mask | Input | 16-bit event mask, specifying which flag bits of `evt` are set when the hardware completes. The default value is `1`, meaning that only bit0 is set. |

### data_type: Supported Data Types<a id="data-type-table"></a>

The support status of `data_type` under each path and reduction operator is as follows:

| Data Type | Local On-Chip Memory -> Local On-Chip Memory | N Local CCU Buffers -> `buffers[0]` (`HCCL_REDUCE_SUM`) | N Local CCU Buffers -> `buffers[0]` (`HCCL_REDUCE_MAX`/`HCCL_REDUCE_MIN`) |
| --- | --- | --- | --- |
| `HCCL_DATA_TYPE_INT8` | Supported | Only as low-precision input, must be paired with precision-upgraded output | Supported (same precision only) |
| `HCCL_DATA_TYPE_UINT8` | Not supported | Supported (same precision) | Supported (same precision) |
| `HCCL_DATA_TYPE_INT16` | Supported | Supported (same precision) | Supported (same precision) |
| `HCCL_DATA_TYPE_INT32` | Supported | Supported (same precision) | Supported (same precision) |
| `HCCL_DATA_TYPE_UINT32` | Supported | Not supported | Not supported |
| `HCCL_DATA_TYPE_FP16` | Supported | Supported (same precision) | Supported (same precision) |
| `HCCL_DATA_TYPE_BFP16` | Supported | Supported (same precision) | Supported (same precision) |
| `HCCL_DATA_TYPE_FP32` | Supported | Supported (same precision) | Supported (same precision) |
| `HCCL_DATA_TYPE_HIF8` | Not supported | Only as low-precision input, must be paired with precision-upgraded output | Not supported |
| `HCCL_DATA_TYPE_FP8E4M3` | Not supported | Only as low-precision input, must be paired with precision-upgraded output | Not supported |
| `HCCL_DATA_TYPE_FP8E5M2` | Not supported | Only as low-precision input, must be paired with precision-upgraded output | Not supported |

- The valid values for precision-upgraded output are `HCCL_DATA_TYPE_FP16`, `HCCL_DATA_TYPE_BFP16`, and `HCCL_DATA_TYPE_FP32`. For combination constraints and expansion reservation requirements, see the `output_data_type` and `buffers` parameter descriptions.
- Values not in the supported set are rejected and an exception is thrown (with an error code).

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; other values indicate failure.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PARA` | Parameter error, including `buffers` being `nullptr` or `count` being 0. |

For invalid `data_type`/`output_data_type`/`op_type` values or combinations that do not satisfy the precision-upgrade/same-precision constraints, the API throws an exception with `ccu_result::CCU_E_NOT_SUPPORT`, which is caught uniformly by `<<<>>>` and is not expressed through the return value; when `count` exceeds the upper limit `8`, an exception with `ccu_result::CCU_E_PARA` is thrown.

## Constraints

- For the "local on-chip memory -> local on-chip memory" path, `len` must be greater than 0; otherwise, the hardware will exhibit undefined behavior. This constraint must be ensured by the caller.
- The reduction is an in-place operation. Before calling, `dst` (for the "local on-chip memory -> local on-chip memory" path) or `buffers[0]` (for the "N local CCU Buffers -> `buffers[0]`" path) must already contain a valid initial value (such as 0 or negative infinity); otherwise, the reduction result is undefined.
- For the "N Local CCU Buffers -> `buffers[0]`" path, `buffers` must point to a physically contiguous `ccu_buffer` array. It is recommended to allocate it using `ccu::array<ccu_buffer>`.
- For the "N local CCU Buffers -> `buffers[0]`" path, the value range of `count` is `[2, 8]`; when `count > 8`, an exception with `ccu_result::CCU_E_PARA` is thrown; when `count == 0`, `ccu_result::CCU_E_PARA` is returned directly; when `count == 1`, it is not rejected but the hardware behavior is undefined (use the "local on-chip memory -> local on-chip memory" path instead).
- For the "N Local CCU Buffers -> `buffers[0]`" path, in a precision expansion scenario (low-precision input + SUM higher-precision output), `buffers` must reserve additional ccu_buffer entries according to the expansion ratio to accommodate the expanded output; otherwise, the hardware reads/writes out of bounds and the behavior is undefined.
- For the "N local CCU Buffers -> `buffers[0]`" path, `len` cannot exceed the single-chip size of `ccu_buffer` (4096 bytes). This upper limit must be ensured by the caller; exceeding it will cause undefined hardware behavior during the execution period.
- This API is asynchronous. You must wait for the reduction to complete by calling `event_wait(evt, mask)` before reading the result.
- `mask` cannot be `0x0`, and the flag bits are limited to bit0~bit15: `0x0` contains no flag bits, sets no flag, and waits for no signal, which is invalid input; when more than 16 flag bits need to be occupied, they must be split across multiple `event` objects for separate setting and waiting. This constraint must be ensured by the caller.

## Examples

```cpp
// For simplicity, the return value reception and error handling are omitted.
using namespace asc::ccu;

// Scenario 1: local on-chip memory -> local on-chip memory reduction (FP16 SUM)
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    local_addr dst, src;
    variable len;
    event evt;

    // dst must be pre-written with an initial value (such as 0.0).
    local_reduce(dst, src, len, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM, evt);
    event_wait(evt);
    return;
}

// Scenario 2: 2 ccu_buffers reduced to buffers[0], INT8 input with precision-upgraded FP32 output (a valid "input≠output" combination;
//        INT8→FP32 = 4× expansion, 2 input paths must reserve 4 ccu_buffers to accommodate the expanded output, see the `buffers` description in the parameter table)
__ccu_host__ void my_kernel2(ccu_kernel_arg arg) {
    array<ccu_buffer> bufs(4);    // 2 input paths, reserve 4 physically contiguous ccu_buffers according to the expansion ratio
    variable len;
    event evt;

    // bufs[0] and bufs[1] are the 2 INT8 inputs (must be pre-written with initial values);
    // The reduction result is FP32, written starting from buffers[0], occupying 4 ccu_buffers after expansion
    local_reduce(bufs.data(), 2,
                 HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32,
                 HCCL_REDUCE_SUM, len, evt);
    event_wait(evt);
    return;
}

// Scenario 3: regular reduction with the same input and output type (FP16 SUM)
__ccu_host__ void my_kernel3(ccu_kernel_arg arg) {
    array<ccu_buffer> bufs(4);
    variable len;
    event evt;

    local_reduce(bufs.data(), 4,
                 HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16,
                 HCCL_REDUCE_SUM, len, evt);
    event_wait(evt);
    return;
}
```
