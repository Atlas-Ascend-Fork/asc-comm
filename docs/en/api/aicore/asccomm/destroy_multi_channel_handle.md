# destroy_multi_channel_handle

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:24:53.767Z pushedAt=2026-12-23T09:31:20.160Z nl=2 -->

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

Releases the multi-channel resource created by the endpoint overload of [make_multi_channel_handle](./make_multi_channel_handle.md). The API is in the `asc` namespace and must be called with the `asc::` prefix.

## Prototype

```cpp
HcommResult destroy_multi_channel_handle(multi_channel_handle multi_channel);
```

## Parameters

**Table 1** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `multi_channel` | Input | Valid handle returned by the endpoint overload of `make_multi_channel_handle`. |

## Return Value

Returns `HCCL_SUCCESS` on success; otherwise, returns the corresponding Hcomm error code. The main error codes and their causes are as follows:

**Table 2** Return error codes

| Error Code | Cause |
| --- | --- |
| `HCCL_E_PTR` | `multi_channel` is 0 (invalid handle). |
| `HCCL_E_PARA` | The number of channels in the handle entity is invalid. |
| `HCCL_E_RUNTIME` | An ACL runtime call fails when copying the handle entity from the device or releasing resources. |
| `HCCL_E_INTERNAL` | Field validation of the multi-channel handle entity fails. |
| `HCCL_E_MEMORY` | Temporary memory allocation on the host side fails. |

## Constraints

- Before calling this API, ensure that the kernel using this handle has completed execution and has been synchronized.
- This API can only be used for handles created by the endpoint overload, and it must be called before `HcommEndpointDestroy`. Resources created by the HCCL (Huawei Collective Communication Library) communicator overload are automatically released by the communicator and cannot be passed to this API.
- Each multi-channel handle can be destroyed only once and cannot be used after destruction.

## Examples

The following shows a call example of the destroy_multi_channel_handle API.

```cpp
// Prerequisite: endpointHandle is an initialized Hcomm Endpoint, and multi_channel is the multi-channel handle created by its make_multi_channel_handle overload.
// HcommEndpointDestroy is the matching destroy API of the Hcomm Endpoint and returns HcommResult.
HcommResult destroy_channels(EndpointHandle endpoint_handle, asc::multi_channel_handle multi_channel)
{
    // After the kernel that uses multi_channel completes execution and synchronizes, destroy the multi-channel resource.
    HcommResult ret = asc::destroy_multi_channel_handle(multi_channel);
    if (ret != HCCL_SUCCESS) {
        return ret;
    }

    // The Hcomm Endpoint that created the resource can be destroyed only after the multi-channel resource is destroyed.
    return HcommEndpointDestroy(endpoint_handle);
}
```
