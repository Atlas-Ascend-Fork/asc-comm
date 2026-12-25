# make_multi_channel_handle

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:29:23.648Z pushedAt=2026-12-23T09:31:20.164Z nl=2 -->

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

Header file path: `"asccomm/asccomm_host.h"`.

Creates the communication resources required for the multi-channel mode of batch APIs and returns the `multi_channel_handle` used on the device side. The API provides two overloads: the HCCL (Huawei Collective Communication Library) communicator and the Hcomm Endpoint (an independent communication endpoint component that does not depend on the HCCL communicator and is provided by the external asccomm component). Both the API and `multi_channel_handle` are in the `asc` namespace and must be called with the `asc::` prefix.

## Prototype

HCCL communicator overload:

```cpp
HcclResult make_multi_channel_handle(
    HcclComm comm,
    const char* shared_queue_tag,
    const HcclChannelDesc* channel_descs,
    uint32_t channel_num,
    multi_channel_handle* multi_channel);
```

Endpoint overload:

```cpp
HcommResult make_multi_channel_handle(
    EndpointHandle endpoint_handle,
    HcommChannelDesc* channel_descs,
    uint32_t channel_num,
    multi_channel_handle* multi_channel);
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `comm` | Input | Initialized HCCL communicator. |
| `shared_queue_tag` | Input | Tag of this group of multi-channel resources, which must be unique within the same communicator. |
| `endpoint_handle` | Input | Initialized Hcomm endpoint that supports the `COMM_PROTOCOL_UB_CTP` protocol of the AIV (AI Vector) engine. |
| `channel_descs` | Input | Array of HCCL or Hcomm channel descriptions containing `channel_num` elements. See [HcclChannelDesc](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/HcclChannelDesc.md) and [HcommChannelDesc](https://gitcode.com/cann/hcomm/blob/9.3.0/docs/en/api_ref/comm_opdev/datatype_definition/HcommChannelDesc.md). The array subscript corresponds to the `channel_idx` of [get_handle_ref](./get_handle_ref.md) on the device side. |
| `channel_num` | Input | Number of channel descriptions, which must be greater than 0. |
| `multi_channel` | Output | Multi-channel handle on the device side, which must point to a valid writable address (cannot be `nullptr`). Set this parameter to **0** on creation failure. |

## Return Value

The HCCL communicator overload returns `HCCL_SUCCESS` on success and the corresponding HCCL error code on failure. The endpoint overload returns `HCCL_SUCCESS` on success and the corresponding Hcomm error code on failure. The main error codes and their causes are as follows:

**Table 2** Return error codes

| Error Code | Cause |
| --- | --- |
| `HCCL_E_PARA` | Invalid parameter: `multi_channel`, `comm`, or `endpoint_handle` is a null pointer, `shared_queue_tag` or `channel_descs` is null, or `channel_num` is 0. |
| `HCCL_E_MEMORY` | Host-side memory allocation failed. |
| `HCCL_E_TIMEOUT` | The endpoint overload timed out waiting for the channel to become ready (failed after retrying for about 120 seconds). |
| `HCCL_E_INTERNAL` | Channel connection failed or the internal state is abnormal (possible for both overloads). |
| `HCCL_E_RUNTIME` | ACL runtime call failed. |
| Other HCCL error codes | Propagated from internal calls such as HCCL channel acquisition and channel configuration (possible for both overloads). |

## Constraints

- All input pointers must not be `nullptr`, and `channel_num` must be greater than 0.
- The HCCL communicator overload requires `comm` to be initialized and to remain valid while the kernel uses the `multi_channel` handle. Within the same communicator, each `shared_queue_tag` can be used for only one successful call.
- In the communicator overload, the channel description protocol (`HcclChannelDesc.channelProtocol`) must be consistent with the `asc::asccomm` template protocol on the kernel side. For details, see [CommProtocol](./CommProtocol.md).
- Resources created by the HCCL communicator overload are managed by `comm` and are automatically released when the communicator is destroyed. Do not call [destroy_multi_channel_handle](./destroy_multi_channel_handle.md) to release them.
- The endpoint overload requires `endpoint_handle` to be initialized and to support the `COMM_ENGINE_AIV` and `COMM_PROTOCOL_UB_CTP` protocols.
- Resources created by the endpoint overload are managed by the caller. After the kernel that uses this handle finishes execution and synchronization, you must call `destroy_multi_channel_handle` before destroying `endpoint_handle`.
- The created multi-channel resources cannot be used concurrently.
- The array subscript of `channel_descs` on the host side must be consistent with the `channel_idx` passed to `asccomm.get_handle_ref` on the device side.

## Examples

The following is an example of calling the make_multi_channel_handle API. For a complete example of the HCCL communicator overload, see [02_asccomm_urma_batch_write](../../../../../examples/aicore/asccomm/02_asccomm_urma_batch_write/README_en.md).

HCCL communicator overload:

```cpp
// comm is an initialized HCCL communicator, and channel_descs is a filled channel description array.
HcclResult make_channels_by_comm(
    HcclComm comm, const HcclChannelDesc* channel_descs, uint32_t channel_num,
    asc::multi_channel_handle* multi_channel)
{
    // shared_queue_tag must be unique within the communicator to which this group of multi-channel resources belongs.
    const char* shared_queue_tag = "hcomm_shared_queue_0";

    // Create the multi-channel resources and return the multi-channel handle used on the device side.
    // Resources created by this overload are managed by comm and are automatically released when the communicator is destroyed. Do not call asc::destroy_multi_channel_handle.
    return asc::make_multi_channel_handle(
        comm, shared_queue_tag, channel_descs, channel_num, multi_channel);
}
```

Endpoint overload:

```cpp
// endpointHandle is an initialized endpoint that supports the COMM_PROTOCOL_UB_CTP protocol of the AIV engine, and channel_descs is a filled channel description array.
HcommResult make_channels_by_endpoint(
    EndpointHandle endpoint_handle, HcommChannelDesc* channel_descs, uint32_t channel_num,
    asc::multi_channel_handle* multi_channel)
{
    // Create the multi-channel resources and return the multi-channel handle used on the device side.
    // Resources created by this overload are managed by the caller. After the kernel finishes execution and synchronization, call asc::destroy_multi_channel_handle to release them.
    return asc::make_multi_channel_handle(
        endpoint_handle, channel_descs, channel_num, multi_channel);
}
```
