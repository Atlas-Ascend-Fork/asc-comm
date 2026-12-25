# ccu_address_handle

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:10:41.495Z pushedAt=2026-12-23T09:31:20.206Z nl=2 -->

## Function Description

The header file is `#include <ccu/ccu_api/asc_ccu.h>`.

`ccu_address_handle` is the CCU address-related handle type (`uint64_t`) used to identify the address register created through the [address](../device/resource_allocation_operation/address.md) resource within the Kernel function body. As the `handle` member of `address`, this handle is valid only within the current Kernel.

## Type Definition

`ccu_address_handle` is defined in `ccu/ccu_api/ccu_types.h`:

```c
typedef uint64_t ccu_address_handle;
```

## Usage

The handle is produced by the default construction of `address` within the Kernel function body (`address` has only this one construction form), and the physical resource is allocated uniformly at translation time. The handle value is not used as an independent input parameter of any API; it participates in data-plane APIs only together with the `address` object.

## Constraints

- Do not save or compare the `handle` value outside the Kernel; the handle becomes invalid after translation is complete.
- `address` has no reservation construction form, and `ccu_address_handle` does not interact with Host-side resource reservation APIs.
