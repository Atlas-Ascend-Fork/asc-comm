# CCU_IF

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T08:27:02.676Z pushedAt=2026-12-23T09:31:20.224Z nl=2 -->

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

Starts a software conditional branch block inside a CCU kernel. The condition is computed by the CCU hardware during the execution period. When the condition is satisfied, the then code block is executed; otherwise, execution jumps to the exit of the if block.

## Prototype

```cpp
CCU_IF(cond_expr) {
    // then branch code block
}
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| cond_expr | Input | Condition expression of type `asc::ccu::cond_expr`. It is generated through `operator==(uint64_t)` or `operator!=(uint64_t)` of `ccu::variable`, for example, `v == 0` or `counter != 10`. |

## Return Value

`CCU_IF` is a preprocessor macro and does not return `ccu_result` by itself. If an internal error occurs after macro expansion (such as a duplicate label or an invalid handle), `ccu_result::CCU_E_PARA`/`ccu_result::CCU_E_NOT_FOUND` may be generated. In this case, the macro does not throw an exception and does not block kernel generation: on failure, the code block is skipped and kernel generation still succeeds. Errors are not reported through the return value, so pay attention to them during debugging.

## Constraints

- `CCU_IF(cond_expr)` must be followed by a then code block enclosed in `{}`.
- `cond_expr` supports only the `==` and `!=` comparison operations. `<`, `>`, `<=`, and `>=` are not supported on any product.
- Nesting is supported: `CCU_IF` can be nested inside the `CCU_IF` code block.
- It cannot be used inside the loop body of a hardware Loop. Although the code does not report an error, undefined behavior occurs in the hardware.
- One side of the comparison in `cond_expr` must be a `uint64_t` immediate value. For the Ascend 950PR&950DT products, comparison between `variable` and `variable` is not supported.

> [!NOTE] Note
> The closing of `CCU_IF` does not occur immediately at the closing brace of `CCU_IF { body }`; instead, it is deferred to one of the following three timings:
>
> 1. A `CCU_ELSE` that follows.
> 2. The first CCU API call after it.
> 3. The fallback closing at the end of a `<<<>>>` direct call.
>
> Therefore, inserting any CCU API call after `CCU_IF { body }` and before `CCU_ELSE` causes `CCU_IF` to be closed early. The subsequent `CCU_ELSE` then cannot find a matching `CCU_IF`, and its body is skipped (kernel generation still succeeds and no error is reported). Ensure that there is no other CCU API call between `CCU_IF` and `CCU_ELSE`. For details, see the constraint description of [CCU_ELSE](CCU_ELSE.md).

## Examples

```cpp
using namespace asc::ccu;

// Scenario: select different execution paths based on the variable value during the execution period.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable flag;
    load_arg(flag, 0);   // Load the flag value from taskArgs[0] on each dispatch.

    CCU_IF(flag == 0) {
        // Execute this branch when flag is 0.
        variable a, b;
        a = 10;
        b = 20;
    }

    return;
}
```
