# ccu_remote_addr_handle

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:12:24.847Z pushedAt=2026-12-23T09:31:20.210Z nl=2 -->

## Function Description

The header file is: `#include <ccu/ccu_api/asc_ccu.h>`

`ccu_remote_addr_handle` is the handle type (`uint64_t`) related to CCU remote_addr. It identifies the peer on-chip memory address resource created within the Kernel function body through the [remote_addr](../device/resource_allocation_operation/remote_addr.md) resource. As the `handle` member of `remote_addr`, this handle is valid only within the current Kernel.

## Type Definition

`ccu_remote_addr_handle` is defined in `ccu/ccu_api/ccu_types.h`:

```c
typedef uint64_t ccu_remote_addr_handle;
```

## Usage

The handle is produced by the default construction of `remote_addr` within the Kernel function body (`remote_addr` has only this one constructor form), and the physical resource is allocated uniformly during the translation phase. The handle value is not used as an independent input parameter of any API; it participates in cross-rank data movement and reduction APIs only together with the `remote_addr` object.

## Constraints

- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation is complete.
- `remote_addr` has no reservation constructor form, and `ccu_remote_addr_handle` does not interact with Host-side resource reservation APIs.
