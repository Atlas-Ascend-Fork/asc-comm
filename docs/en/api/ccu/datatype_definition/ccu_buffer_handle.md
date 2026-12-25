# ccu_buffer_handle

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:11:07.906Z pushedAt=2026-12-23T09:31:20.207Z nl=2 -->

## Function Description

The header file is `#include <ccu/ccu_api/asc_ccu.h>`.

`ccu_buffer_handle` is the handle type (`uint64_t`) related to CCU ccu_buffer. It identifies the CCU Buffer slice created through the [ccu_buffer](../device/resource_allocation_operation/ccu_buffer.md) resource within the Kernel function body. As the `handle` member of `ccu_buffer`, this handle is valid only within the current Kernel.

## Type Definition

`ccu_buffer_handle` is defined in `ccu/ccu_api/ccu_types.h`:

```c
typedef uint64_t ccu_buffer_handle;
```

## Usage

There are two sources of the handle, both generated within the Kernel function body. Physical resources are allocated uniformly during the translation phase:

- Default construction of `ccu_buffer`: allocates one slice.
- [array\<ccu_buffer\>](../device/resource_allocation_operation/array.md)`(count)` Batch construction: allocates `count` physically contiguous slices at a time.

The handle value is not used as an independent input parameter of any API. It participates in data movement and reduction APIs only together with the `ccu_buffer` object.

## Constraints

- Do not save or compare the `handle` value outside the Kernel; the handle becomes invalid after translation is complete.
- `ccu_buffer` has no reserved construction form (the reserved construction of `array` is available only for `variable`/`event`), and `ccu_buffer_handle` does not interact with the Host-side resource reservation API.
