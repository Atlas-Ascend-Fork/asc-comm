# ccu_local_addr_handle

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:11:45.648Z pushedAt=2026-12-23T09:31:20.210Z nl=2 -->

## Function Description

The header file is `#include <ccu/ccu_api/asc_ccu.h>`.

`ccu_local_addr_handle` is the handle type (`uint64_t`) related to CCU local_addr. It identifies the local-end on-chip memory address resource created through the [local_addr](../device/resource_allocation_operation/local_addr.md) resource within the Kernel function body. As the `handle` member of `local_addr`, this handle is valid only within the current Kernel.

## Type Definition

`ccu_local_addr_handle` is defined in `ccu/ccu_api/ccu_types.h`:

```c
typedef uint64_t ccu_local_addr_handle;
```

## Usage

The handle is produced by the default constructor of `local_addr` within the Kernel function body (`local_addr` has only this one constructor form), and the physical resource is allocated uniformly during translation. The handle value is not used as an independent input parameter of any API; it participates only in local-end data movement and reduction APIs together with the `local_addr` object.

## Constraints

- Do not save or compare the `handle` value outside the Kernel; the handle becomes invalid after translation is complete.
- `local_addr` has no reservation constructor form, and `ccu_local_addr_handle` does not interact with Host-side resource reservation APIs.
