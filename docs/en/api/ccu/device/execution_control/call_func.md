# call_func

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:25:05.798Z pushedAt=2026-12-23T09:31:20.222Z nl=2 -->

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

This API is used for calling function blocks. It is used together with [func](func.md). On the first call, `call_func<obj>(args...)` executes the lambda of `obj`, synthesizes the logic into a function block, and appends a jump instruction. Subsequent calls to the same `obj` only append a jump instruction and reuse the synthesized function block. For how to define a function block, see [func](func.md).

## Prototype

```cpp
namespace asc {
namespace ccu {

// obj must be a ccu::func object with namespace scope or static storage, and each parameter in args must be a ccu::variable.
template <func &obj, typename... args>
ccu_result call_func(args... args_);

} // namespace ccu
} // namespace asc
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| obj | Input | Template parameter, the `ccu::func` object to be called, which must be an object in namespace scope or with static storage. |
| args... | Input | Argument list. The number of arguments must match the number of lambda parameters of `obj`. Each argument is of type `ccu::variable` and is bound to the corresponding lambda parameter when called. |

## Return Value

`ccu_result`: The API returns `ccu_result::CCU_SUCCESS` on success; other values indicate failure.

| Return Value | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The operation succeeded. |
| `ccu_result::CCU_E_PARA` | The number of arguments does not match the number of lambda parameters of `obj`. |
| Others | The corresponding error code returned when an underlying operation (such as resource allocation for a formal parameter variable) fails during jump instruction delivery or function block composition. |

> [!NOTE] Note
> Other failure cases throw an exception (carrying an error code) instead of being reported through the return value, such as calling inside a hardware loop body, nested calls, and calling outside the Kernel function body. For details, see [Constraints](#constraints).

## Constraints

- `obj` must be a `ccu::func` object in namespace scope or with static storage, and cannot be a function-local variable: `call_func` uses a `func` object reference as the template parameter, which is a C++ language requirement. Violating this causes a compile-time error.
- Calling inside a hardware loop body is not allowed. Otherwise, an exception is thrown (error code `ccu_result::CCU_E_INTERNAL`).
- Nested calls are not allowed: `call_func` cannot be called again inside a lambda. Otherwise, an exception is thrown (error code `ccu_result::CCU_E_INTERNAL`).
- The function block is synthesized on the first call, and subsequent calls to the same `obj` reuse the existing function block. Different `ccu::func` objects synthesize independent function blocks even if their lambda content is identical.
- Thrown exceptions are uniformly caught by `<<<>>>`, which returns `ccu_result::CCU_E_INTERNAL` to the caller. The caller does not need to catch them.

## Examples

```cpp
using namespace asc::ccu;

// Declare a static object with namespace scope to satisfy the linkage requirement of the template parameter.
static func add_dbl([](variable x) {
    variable tmp;
    tmp = x + x;   // Double x.
});

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable a, b;
    a = 2;
    b = 5;

    // First call: compose the function block and append a jump instruction.
    ccu_result ret = call_func<add_dbl>(a);
    if (ret != ccu_result::CCU_SUCCESS) { return; }

    // Second call: only append a jump instruction and reuse the composed function block.
    call_func<add_dbl>(b);
}
```
