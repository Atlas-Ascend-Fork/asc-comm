# CCU_WHILE

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:28:01.886Z pushedAt=2026-12-23T09:31:20.225Z nl=2 -->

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

`CCU_WHILE` is a preprocessor macro that supports two semantics, which are automatically distinguished by whether a `CCU_DO` precedes it:

1. Standalone while loop: `CCU_WHILE(cond_expr) { body }` - When no `CCU_DO` precedes `CCU_WHILE`, it acts as a normal while loop: the condition is evaluated first in each iteration, and the body is executed only when the condition is met.
2. do-while termination: `CCU_DO { body } CCU_WHILE(cond_expr);` - When a `CCU_DO` precedes `CCU_WHILE`, it acts as the termination of a do-while loop: the condition is evaluated after the body is executed, and if the condition is met, it returns to the beginning of the loop.

The two semantics are completely transparent to users, and the syntax is consistent with the C++ standard while/do-while. For the do-while usage, see [CCU_DO](CCU_DO.md).

## Prototype

```cpp
// Semantics 1: standalone while loop.
CCU_WHILE(cond_expr) {
    // body
}

// Semantics 2: do-while termination (must immediately follow CCU_DO { }).
CCU_DO {
    // body
} CCU_WHILE(cond_expr);
```

## Parameters

| Parameter | Description |
| --- | --- |
| cond_expr | Conditional expression of the `asc::ccu::cond_expr` type. It is generated via `operator==(uint64_t)` or `operator!=(uint64_t)` of `ccu::variable`, for example, `counter == 10`. The condition is determined at runtime by the CCU hardware. |

For the definition and generation of `cond_expr`, see [CCU_IF](CCU_IF.md#parameters).

## Return Value

`CCU_WHILE` is a preprocessor macro and does not itself return `ccu_result`. If an internal error occurs after macro expansion (such as a duplicate label or an invalid handle), `ccu_result::CCU_E_PARA`/`ccu_result::CCU_E_NOT_FOUND` may be produced. In this case, the macro does not throw an exception and does not block kernel generation: on failure, the body is skipped, but kernel generation still succeeds. The error is not reported via the return value, so it must be noted during debugging.

## Constraints

- `CCU_WHILE(cond_expr)` must be immediately followed by a loop code block enclosed in {}.
- `cond_expr` supports only the `==` and `!=` comparison operations. `<`, `>`, `<=`, and `>=` are not supported on any product.
- One side of the comparison in `cond_expr` must be a `uint64_t` immediate value. For Ascend 950PR&950DT products, comparison between `variable` and `variable` is not supported.
- When used as a standalone while loop, `CCU_WHILE` can be nested, and an inner `CCU_WHILE` can be used inside the body of an outer `CCU_WHILE`.
- `CCU_WHILE` (standalone while) can be nested in combination with `CCU_IF`.
- `CCU_WHILE` (regardless of its semantics) cannot be used inside the body lambda of `ccu::loop`, because software branches/loops are not supported inside a hardware loop body.

## Examples

```cpp
using namespace asc::ccu;

// Scenario: standalone while loop that iterates the counter 10 times.
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable counter, one;
    counter = 0;
    one = 1;

    CCU_WHILE(counter != 10ULL) {
        // Loop body.
        counter = counter + one;
    }

    return;
}
```
