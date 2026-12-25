# Overview

<!-- md-trans-meta sourceCommit=6c62b4aff2ca91cc98477684ca9ec57942c57d0c translatedAt=2026-12-22T08:38:50.827Z pushedAt=2026-12-23T09:31:20.233Z nl=2 -->

This section describes the resource classes in the CCU kernel, providing APIs for applying for and binding virtual resource handles, as well as APIs for assigning values to and performing operations on `variable` and `address`. A resource class is a C++ wrapper of a hardware resource. During programming, C++ objects are operated on, and the underlying layer corresponds to the registers or storage units of the CCU.

Resources can be acquired through the following methods:

- **Default construction**: Create a new object.
- **Batch construction with array**: Create a physically contiguous batch at a time, meeting the requirement of LoopGroup replication scenarios for contiguous resources.
- **Reserved construction**: Bind a resource reserved on the host side.
- **Reference channel reservation**: Reuse the shared slot reserved when the channel is established.

The acquisition methods supported by each resource class are summarized as follows:

| Resource Type | Programming Object | Access Method |
| --- | --- | --- |
| General-purpose register | `variable` | Default construction: [variable()](variable.md)<br>Batch construction: [array\<variable\>](array.md)<br> Reserved construction: [variable(var_handle, index)](variable.md)<br>Reference channel reservation: [get_res_by_channel](get_res_by_channel.md) |
| Synchronization register slot | `event` | Default construction: [event()](event.md)<br>Batch construction: [array\<event\>](array.md)<br> Reserved construction: [event(acq_handle, index)](event.md) |
| On-chip buffer (CCU Buffer, 4KB) | `ccu_buffer` | Default construction: [ccu_buffer()](ccu_buffer.md)<br>Batch construction: [array\<ccu_buffer\>](array.md) |
| Address register | `address` | Default construction: [address()](address.md) |
| Local address + token | `local_addr` | Default construction: [local_addr()](local_addr.md) |
| Remote address + token | `remote_addr` | Default construction: [remote_addr()](remote_addr.md) |

In addition to resource acquisition, [variable](variable.md) and [address](address.md) also provide assignment and operators: `variable` supports assignment, addition, and conditional comparison; `address` supports assignment and addition. See the corresponding documents for details.

## API List

- [variable](variable.md)
- [address](address.md)
- [event](event.md)
- [ccu_buffer](ccu_buffer.md)
- [local_addr](local_addr.md)
- [remote_addr](remote_addr.md)
- [array](array.md)
- [get_res_by_channel](get_res_by_channel.md)
