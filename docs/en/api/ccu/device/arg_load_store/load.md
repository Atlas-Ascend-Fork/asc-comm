# load

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:14:56.641Z pushedAt=2026-12-23T09:31:20.215Z nl=2 -->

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

Reads one or more `uint64_t` values from an on-chip memory address and writes them to a variable within a CCU kernel.

The supported data paths are:

- Immediate address -> single variable
- Immediate address -> variable array
- Variable address (indirect addressing) -> single variable
- Variable address (indirect addressing) -> variable array

The immediate address is fixed at translation time and immutable at execution time; the variable address is read from a hardware register at execution time.

## Prototype

- Immediate address -> single variable

    ```cpp
    ccu_result load(uint64_t addr, variable v);
    ```

- Immediate address -> variable array

    ```cpp
    ccu_result load(uint64_t addr, array<variable>& v_arr, uint32_t num);
    ```

- Variable address (indirect addressing) -> single variable

    ```cpp
    ccu_result load(variable addr_var, variable v);
    ```

- Variable address (indirect addressing) -> variable array

    ```cpp
    ccu_result load(variable addr_var, array<variable>& v_arr, uint32_t num);
    ```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| addr | Input | Immediate on-chip memory address (`uint64_t`, immediate address path). Must be a physical address accessible by the CCU or a tokenized VA, fixed at translation time and immutable at execution time. |
| addr_var | Input | Address variable (`variable`, variable address path). At execution time, the value stored in this variable is used as the on-chip memory address and must have been assigned an effective address value. |
| v | Input/Output | Target variable (single variable path). At execution time, 8 bytes are read from the on-chip memory address and written to this variable. |
| v_arr | Input/Output | First element of the target variable array (variable array path). Must be requested via `ccu::array<variable>` to ensure physical contiguity. |
| num | Input | Number of `uint64_t` elements to load (variable array path). Must satisfy `1 ≤ num ≤ v_arr.size()`. When `num>1`, values are read sequentially from the start address with an 8-byte stride and written to `v_arr[0]` through `v_arr[num-1]`. |

## Return Value

`ccu_result`: Returns `ccu_result::CCU_SUCCESS` on success; other values indicate failure.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PARA` | Parameter error: `num` is 0 or greater than `v_arr.size()`; or when `num>1`, the elements of `v_arr` are physically non-contiguous. |
| `ccu_result::CCU_E_PTR` | The API is called outside the kernel function body. |
| `ccu_result::CCU_E_NOT_FOUND` | The passed `v`/`v_arr` handle (or the adjacent handles of `v_arr[1..num-1]`) is not created in the current kernel. |

## Constraints

- `addr` must be a physical address accessible to the CCU or a tokenized VA. Directly passing a non-tokenized process virtual address will trigger a driver error.
- `num` must satisfy `1 ≤ num ≤ v_arr.size()`. This API performs this check before accessing `v_arr[0]`; passing 0 or a value exceeding `v_arr.size()` returns `ccu_result::CCU_E_PARA` without reaching the underlying API. For an empty `array` (where `v_arr.size()` is 0), passing any `num` also returns `ccu_result::CCU_E_PARA`.
- When `num>1` (variable array path), `v_arr` must point to a physically contiguous variable array and must be requested via `ccu::array<variable>`. Declaring multiple `variable` objects separately does not guarantee physical contiguity; if violated, `ccu_result::CCU_E_PARA` is returned at the `load(...)` call site.
- `addr_var` (variable address path) must have been assigned an effective address value (via `load_arg`, immediate value assignment, or arithmetic operations) before this API is called.
- The immediate address path is fixed at translation time and immutable at execution time; use the variable address path when a dynamic address at execution time is required.

## Examples

```cpp
// For simplicity, the return value handling and error handling are omitted.
using namespace asc::ccu;

// Scenario 1: Load one variable from an immediate address (immediate address -> single variable).
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable v;
    load(0x10000000ULL, v);
    return;
}

// Scenario 2: Load four variables in batch from an immediate address (immediate address -> variable array).
__ccu_host__ void my_kernel2(ccu_kernel_arg arg) {
    array<variable> v_arr(4);    // Four physically contiguous variables.
    load(0x80000000ULL, v_arr, 4);
    return;
}

// Scenario 3: Load indirectly from a variable address (variable address -> single variable, where the address is computed in the previous step).
__ccu_host__ void my_kernel3(ccu_kernel_arg arg) {
    variable src_addr, v;
    load_arg(src_addr, 0);    // Address passed in from the host.
    load(src_addr, v);        // Indirect addressing at execution time.
    return;
}
```
