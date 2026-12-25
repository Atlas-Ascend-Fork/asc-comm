# CCU_PRINTF

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:48:39.331Z pushedAt=2026-12-23T09:31:20.247Z nl=2 -->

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

To use this API, include the header file `ccu/ccu_api/asc_ccu.h`.

Prints the value of `ccu::variable` when the CCU kernel executes to the call position, for debugging. The output includes the `[CCU_PRINTF]` prefix, the file name, the line number, and the formatted variable value.

The print body is output to stdout and, simultaneously, through the CCU module's INFO-level debug log channel.

## Prototype

```text
CCU_PRINTF(fmt, args...)
```

`args` represents zero or more variable parameters. The file name and line number are recorded automatically by the macro.

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| fmt | Input | Host format string, saved at build time. `nullptr` is not supported. |
| args | Input | Zero or more `asc::ccu::variable`, output according to the device runtime value. Host integers, strings, pointers, or floating-point numbers are not supported. |

| Format Specifier | Meaning |
| --- | --- |
| `%u`, `%v` | Outputs the 64-bit value of the variable as an unsigned decimal. |
| `%x` | Outputs in hexadecimal without the `0x` prefix. |
| `%p` | Outputs the variable value in hexadecimal with the `0x` prefix, without dereferencing the address. |
| `%%` | Outputs a `%` without consuming a variable parameter. |

Except for `%%`, the number of format specifiers must match the number of variable parameters. Calls without parameters are supported, such as `CCU_PRINTF("reached dispatch")`. An empty string produces an empty body, and `CCU_PRINTF("%%")` outputs a `%`.

`%d`, `%s`, `%f`, `%llu`, as well as width, precision, flags, or positional parameters, are not supported.

## Return Value

Returns `ccu_result`, which represents the build status of the Host-side print instruction.

| Return Value/Behavior | Description |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | The print instruction is built successfully. |
| `ccu_result::CCU_E_PARA` | The format string is illegal, the number of format specifiers does not match the number of parameters, or registration fails, resulting in an empty print handle. |
| Other `ccu_result` | Building internal `load`, `store`, or conditional control instructions fails, and the error is passed through to the caller. |
| Compile-time error | A variable parameter contains a non-`ccu::variable` type, triggering static type checking. |

When the format is illegal, the print buffer is not allocated and no print instruction is generated, and `ccu_result::CCU_E_PARA` is returned. Diagnostics containing the calling file, line number, and specific reason are output to stdout and, simultaneously, through the CCU module's ERROR-level debug log:

```text
[CCU_PRINTF] [ERROR] example.cpp:42: invalid argument: unsupported format specifier '%q' at offset 6
[CCU_PRINTF] [ERROR] example.cpp:43: invalid argument: format expects 2 arguments, but got 1
```

If the Host detects an illegal format while processing records, it outputs an ERROR log and stops reading the records of this print point in the current round.

| Illegal Input | Example |
| --- | --- |
| Null pointer | `CCU_PRINTF(nullptr)` |
| Incomplete format specifier | `"%"`, `"value=%u%"` |
| Unsupported format specifier or length modifier | `%d`, `%s`, `%f`, `%q`, `%llu` |
| Width, precision, flags, or positional parameters | `%08x`, `%.2u`, `%+u`, `% u`, `%#x`, `%*u`, `%1$u` |
| Mismatch between format specifiers and the number of parameters | `CCU_PRINTF("%u")`, or passing variables to `""` or `"%%"` |

## Constraints

- It can be called in software loops such as `CCU_WHILE`, but cannot be called in the body of a hardware `ccu::loop` loop.
- The same print point does not support concurrent execution by multiple missions.
- The format string length and the number of variable parameters are subject to the available memory, CCU build resources, and the output limit of the log component.
- Each print point caches at most 31 records that have not been retrieved by the Host. When the cache is full, new records are discarded; after the Host retrieves records, the freed space can be used for subsequent printing.

> [!CAUTION] Caution
> The print function of the CCU_PRINTF API has a certain impact on the actual running performance of the CCU kernel, and is typically used during the debugging phase. You can set `-DASCENDC_DUMP=0` when compiling source files that contain CCU_PRINTF calls to disable printing as needed.

When printing is disabled, CCU_PRINTF does not evaluate parameters, does not allocate a print buffer, and does not generate a print instruction, returning `ccu_result::CCU_SUCCESS`. When ASCENDC_DUMP is undefined or its value is non-zero, printing is enabled.

## Usage

### Standard Output and Log Flush to Disk

After the host consumes the print records, it writes the body containing the `[CCU_PRINTF]` prefix, the calling file, and the line number directly to stdout and, simultaneously, outputs it through the CCU module's INFO-level debug log channel. stdout preserves the newlines in the format string and does not automatically append a newline; it flushes after each batch of records is output.

stdout output does not depend on the log component's screen-printing switch. The log flush-to-disk path is configured through [ASCEND_PROCESS_LOG_PATH](https://gitcode.com/cann/runtime/blob/9.3.0/docs/en/env_vars/ASCEND_PROCESS_LOG_PATH.md); for log categories, levels, and related configuration, see [Setting Log Levels](https://gitcode.com/cann/runtime/blob/9.3.0/docs/en/log_ref/setting_log_levels.md).

### Examples

The following code is a printing snippet in the kernel build function. Parameters 0 and 1 of `load_arg` are passed in by the Host launch:

```cpp
#include "ccu/ccu_api/asc_ccu.h"

namespace ccu = asc::ccu;

ccu_result BuildPrintBody()
{
    ccu::variable a, b, sum;
    ccu_result ret = ccu::load_arg(a, 0);
    if (ret != ccu_result::CCU_SUCCESS) {
        return ret;
    }
    ret = ccu::load_arg(b, 1);
    if (ret != ccu_result::CCU_SUCCESS) {
        return ret;
    }
    sum = a + b;
    return CCU_PRINTF("a=%u b=%u sum=%u hex=%x percent=%%", a, b, sum, sum);
}
```

When the Host passes in 17 and 25, the print body in the debug log is:

```text
a=17 b=25 sum=42 hex=2a percent=%
```
