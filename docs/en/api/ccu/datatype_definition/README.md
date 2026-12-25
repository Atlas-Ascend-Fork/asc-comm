# Introduction

<!-- md-trans-meta sourceCommit=e958490faaf1914af22b3445c894666e8e0ada76 translatedAt=2026-12-22T08:13:23.930Z pushedAt=2026-12-23T09:31:20.212Z nl=2 -->

This section provides the data type definitions used by the CCU APIs, including three categories: status codes, resource handles, and orchestration context parameters.

- **Status code**: [`ccu_result`](ccu_result.md), the unified status code type of the CCU APIs, indicating the execution result of an API call or Kernel translation.
- **Resource handle**: Six `uint64_t` handle types that identify various virtual resources within the CCU Kernel. Among them, `ccu_variable_handle` and `ccu_event_handle` support both Host-side reservation and internal virtual usage within the Kernel, while the remaining four are limited to Kernel-internal use.
- **Orchestration context parameter**: [`ccu_kernel_arg`](ccu_kernel_arg.md), a `void*` type used to pass user-defined parameters when directly invoking a Kernel with `<<<>>>`.

The usage supported by each handle type is summarized as follows:

| Handle Types | Identified Resource | Host-side Reservation Usage | Virtual Handle in Kernel |
| --- | --- | --- | --- |
| [`ccu_variable_handle`](ccu_variable_handle.md) | `variable` (scalar register) | Supported (`asccomm_ccu_variable_reserved` for reservation, `asccomm_ccu_variable_get_addr` for address query) | Supported |
| [`ccu_event_handle`](ccu_event_handle.md) | `event` (event slot) | Supported (`asccomm_ccu_event_reserved` for reservation, `asccomm_ccu_event_get_addr` for address query) | Supported |
| [`ccu_address_handle`](ccu_address_handle.md) | `address` (address register) | Not supported | Supported |
| [`ccu_buffer_handle`](ccu_buffer_handle.md) | `ccu_buffer` (on-chip scratch slice) | Not supported | Supported |
| [`ccu_local_addr_handle`](ccu_local_addr_handle.md) | `local_addr` (local address composite resource) | Not supported | Supported |
| [`ccu_remote_addr_handle`](ccu_remote_addr_handle.md) | `remote_addr` (remote address composite resource) | Not supported | Supported |

## API List

- [ccu_result](ccu_result.md)
- [ccu_variable_handle](ccu_variable_handle.md)
- [ccu_event_handle](ccu_event_handle.md)
- [ccu_address_handle](ccu_address_handle.md)
- [ccu_buffer_handle](ccu_buffer_handle.md)
- [ccu_local_addr_handle](ccu_local_addr_handle.md)
- [ccu_remote_addr_handle](ccu_remote_addr_handle.md)
- [ccu_kernel_arg](ccu_kernel_arg.md)
