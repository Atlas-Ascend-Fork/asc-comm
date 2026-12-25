# store

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:15:39.334Z pushedAt=2026-12-23T09:31:20.214Z nl=2 -->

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

Writes the `uint64_t` value of one or more variables to an on-chip memory address in a CCU kernel.

It is the reverse operation of `load`. The supported data paths are:

- Single variable -> immediate address
- Variable array -> immediate address
- Single variable -> variable address (indirect addressing)
- Variable array -> variable address (indirect addressing)

The immediate address is fixed at translation time and immutable at execution time; the variable address is read from a hardware register at execution time.

## Prototype

- Single variable -> immediate address

    ```cpp
    ccu_result store(uint64_t addr, variable v);
    ```

- Variable array -> immediate address

    ```cpp
    ccu_result store(uint64_t addr, array<variable>& v_arr, uint32_t num);
    ```

- Single variable -> variable address (indirect addressing)

    ```cpp
    ccu_result store(variable addr_var, variable v);
    ```

- Variable array -> variable address (indirect addressing)

    ```cpp
    ccu_result store(variable addr_var, array<variable>& v_arr, uint32_t num);
    ```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| addr | Input | Immediate on-chip memory destination address (`uint64_t`, immediate address path). It must be a physical address accessible by the CCU or a tokenized VA, fixed at translation time and immutable at execution time. |
| addr_var | Input | Address variable (`variable`, variable address path). At execution time, the value stored in this variable is used as the on-chip memory destination address, and it must have been assigned an effective address value. |
| v | Input | Source variable (single variable path). At execution time, the value of this variable is written to the on-chip memory destination address. |
| v_arr | Input | First element of the source variable array (variable array path). It must be allocated via `ccu::array<variable>` to ensure physical contiguity. |
| num | Input | Number of `uint64_t` elements to store (variable array path). It must satisfy `1 ≤ num ≤ v_arr.size()`; when `num>1`, `v_arr[0]` through `v_arr[num-1]` are written sequentially to on-chip memory locations starting from the start address with an 8-byte stride. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; other values indicate failure.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PARA` | Parameter error: `num` is 0 or greater than `v_arr.size()`; or when `num>1`, the elements of `v_arr` are physically non-contiguous. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `v`/`v_arr` handle (or the adjacent handles of `v_arr[1..num-1]`) is not created in the current kernel. |

## Constraints

- `addr` must be a physical address accessible to the CCU or a tokenized VA. Directly passing a non-tokenized process virtual address will trigger a driver error.
- `num` must satisfy `1 ≤ num ≤ v_arr.size()`. This API performs this check before accessing `v_arr[0]`; passing 0 or a value exceeding `v_arr.size()` returns `ccu_result::CCU_E_PARA` without reaching the underlying API. For an empty `array` (where `v_arr.size()` is 0), passing any `num` also returns `ccu_result::CCU_E_PARA`.
- When `num>1` (variable array path), `v_arr` must point to a physically contiguous variable array and must be allocated via `ccu::array<variable>`. Declaring multiple `variable` objects separately does not guarantee physical contiguity; if violated, `ccu_result::CCU_E_PARA` is returned at the `store(...)` call site.
- `addr_var` (variable address path) must have been assigned an effective address value (via `load_arg`, immediate value assignment, or arithmetic operation) before this API is called.
- The immediate address path is fixed at translation time and immutable at execution time; use the variable address path when a dynamic address is required at execution time.

## Examples

```cpp
// For simplicity, return value reception and error handling are omitted.
using namespace asc::ccu;

// Scenario 1: Store one variable to an immediate address (single variable -> immediate address).
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable result;
    // ... Perform calculation on result ...
    store(0x20000000ULL, result);
    return;
}

// Scenario 2: Store four variables in batch to an immediate address (variable array -> immediate address).
__ccu_host__ void my_kernel2(ccu_kernel_arg arg) {
    array<variable> v_arr(4);    // Four physically contiguous variables.
    // ... Perform calculation on v_arr ...
    store(0x80000000ULL, v_arr, 4);
    return;
}

// Scenario 3: Store a variable to the address specified by a variable (single variable -> variable address).
__ccu_host__ void my_kernel3(ccu_kernel_arg arg) {
    variable dst_addr, result;
    load_arg(dst_addr, 0);    // The host passes in the destination address.
    // ... Perform calculation on result ...
    store(dst_addr, result);  // Write via indirect addressing at execution time.
    return;
}
```
