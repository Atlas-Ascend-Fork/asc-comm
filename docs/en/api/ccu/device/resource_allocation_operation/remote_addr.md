# remote_addr

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:39:40.266Z pushedAt=2026-12-23T09:31:20.235Z nl=2 -->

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

`ccu::remote_addr` is a C++ wrapper class for the remote on-chip memory address within a CCU kernel. It is a composite object of "address (`address`) + token (`variable`)", and its structure is the same as that of [local_addr](local_addr.md).

- Allocation upon construction: the default constructor applies for two virtual handles at once, `address` and `variable` (used for `addr` and `token`, respectively).
- No release upon destruction: Hardware resources are not released upon destruction. Physical resources are managed uniformly over the CCU instance lifecycle, and the virtual handle becomes invalid after translation.

> [!NOTE] Note
> Resource allocation follows a "virtual-first, physical-later" two-phase model: `remote_addr()` construction only produces virtual handles, and the actual physical resources are allocated uniformly at the translation phase.

`remote_addr` is dedicated to cross-rank read/write operations (`read`/`read_reduce`/`write`/`write_reduce`): in read-type APIs it serves as the peer source address, and in write-type APIs it serves as the peer destination address, both pointing to the peer rank's on-chip memory.

## Class Declaration

```cpp
namespace asc {
namespace ccu {
class remote_addr final {
public:
    remote_addr();                        // Default constructor, which applies for one address and one variable virtual handle at once.

    address addr;                         // Peer on-chip memory address field (address register).
    variable token;                       // Peer security token field (general-purpose register).
    ccu_remote_addr_handle handle{0};     // Composite handle.
};
} // namespace ccu
} // namespace asc
```

## Constructor Description

- Default constructor

    Use `remote_addr ra;` to apply for one `address` and one `variable` virtual handle, and fill in the three handles `ra.handle`, `ra.addr.handle`, and `ra.token.handle`.

## Parameters

| Parameter | Type | Description |
| --- | --- | --- |
| `addr` | `address` | Peer on-chip memory destination address. It must be filled with the peer rank's VA (Virtual Address) and token (the peer [`HcommCcuGetMemToken`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/control_plane_api/ccu_kernel_launch_execution/HcommCcuGetMemToken.md) result). For operator semantics, see [address](address.md). |
| `token` | `variable` | Peer security token value. It must be paired with `addr`, come from the peer rank, and must not be mixed with the local token. For operator semantics, see [variable](variable.md). |

## Constraints

> [!CAUTION] Caution
> `token` is security information. It must not be printed in host or device logs, and must not be passed across ranks in plaintext. The `addr` and `token` fields must be the values of the peer rank's target memory, and their source is completely different from that of the local `local_addr` field.

- It can only be constructed within the kernel function body. If it is constructed outside the kernel function body, an exception carrying `ccu_result::CCU_E_PTR` is thrown.
- The default constructor only applies for virtual handles and always succeeds within the kernel function body without throwing an exception. When `address`/`variable` physical resources are insufficient, <<<>>> performs unified validation and returns `ccu_result::CCU_E_UNAVAIL`, rather than throwing an exception at construction time.
- The copy/move constructors only copy the three fields `handle`, `addr.handle`, and `token.handle`, and do not apply for new `address`/`variable` resources. After `remote_addr r2 = r1;`, the two objects point to the same set of registers. `operator=(const remote_addr&)` executes a device-side register assignment instruction (with the same semantics as `local_addr`), so the two are asymmetric.
- Do not save or compare the `handle` value outside the kernel; the handle becomes invalid after translation is complete.
- Do not call `address()`/`variable()` separately on the embedded `addr`/`token` fields to construct new objects — `remote_addr()` has already allocated all subfields at once.
- `remote_addr` must be used together with [`ChannelHandle`](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/ChannelHandle.md) to perform cross-rank RDMA operations over an established channel. If it is used without a channel, the hardware exhibits undefined behavior.

## Examples

```cpp
using namespace asc::ccu;

// The peer rank's address and token must be obtained from the peer through inter-process communication (such as a message-passing framework),
// and then passed into the kernel through kernelArg or taskArgs+load_arg.
struct my_kernel_arg {
    ChannelHandle channel_handle;
    uint64_t remote_addr;
    uint64_t remote_token;
    uint64_t local_addr;
    uint64_t local_token;
};

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    auto* params = static_cast<my_kernel_arg*>(arg);  // ccu_kernel_arg is void*, so first cast it to the user input parameter structure.

    remote_addr remote;
    // Assign from kernelArg (fixed as an immediate value at the translation phase).
    remote.addr = params->remote_addr;
    remote.token = params->remote_token;

    // Use together with the cross-rank read/read_reduce/write/write_reduce APIs.
    ChannelHandle ch = params->channel_handle;
    local_addr local;
    local.addr = params->local_addr;
    local.token = params->local_token;
    variable len;
    event evt;
    len = 1024;

    write(ch, remote, local, len, evt);   // Write the local on-chip memory data to the peer on-chip memory.
    event_wait(evt);

    return;
}
```
