# get_handle_ref

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:26:13.274Z pushedAt=2026-12-23T09:31:20.161Z nl=2 -->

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

Header file path: `"asccomm/asccomm.h"`.

Obtains a batch_handle reference used to add batch tasks. In multi-channel mode, this API selects a logical channel and its remote registered memory. In single-channel mode, it returns the input handle itself.

## Prototype

```cpp
template <
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline batch_handle<T>& get_handle_ref(
    T& batch_handle_pool,
    uint32_t channel_idx,
    GM_ADDR remote_addr = nullptr);
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `T` | Batch handle type, deduced from the `batch_handle_pool` argument. |

**Table 2** API parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| `batch_handle_pool` | Input/Output | Single-channel or multi-channel batch handle created by [make_batch_handle](./make_batch_handle.md). |
| `channel_idx` | Input | Logical channel index in multi-channel mode; ignored in single-channel mode. |
| `remote_addr` | Input | Used to select remote registered memory in multi-channel mode. When `nullptr` is passed, the first remote registered memory of the logical channel is selected; ignored in single-channel mode. The default value is `nullptr`. |

## Return Value

Returns a batch_handle reference used to add batch tasks.

## Constraints

- Supports the UB_CTP and RoCE protocols.
- In multi-channel mode, `channel_idx` must be less than the `channel_num` specified when creating `multi_channel_handle` through [make_multi_channel_handle](./make_multi_channel_handle.md).
- In multi-channel mode, when `remote_addr` is not null, it must be within a remote registered memory of the selected logical channel. Batch operations initiated through the returned handle must access that registered memory.
- Call this API again when switching the logical channel or remote registered memory.
- Repeated calls for the same multi-channel batch handle return references to the same inner batch_handle. Each call updates the logical channel and remote registered memory currently selected by that handle. After another call, a previously saved reference also represents the new selection and must not be used as if it retained the old selection.
- This API does not return a status code. The caller must ensure that the logical channel index and remote address are valid.
- In multi-channel mode, call the batch read, write, and write-notify APIs through the returned handle reference; call [batch_commit](./batch_commit.md) and batch [drain](./drain.md) through the multi-channel batch handle returned by [make_batch_handle](./make_batch_handle.md).
- In single-channel mode, `channel_idx` and `remote_addr` have no effect. Remote registered memory is selected by `make_batch_handle`.
- Under the RoCE protocol, this API is a pass-through implementation that returns the input batch handle itself, and `channel_idx` and `remote_addr` have no effect. Multi-channel batch is supported only by the UB_CTP protocol; the RoCE protocol does not support multi-channel mode.

## Examples

The following shows an example of calling the get_handle_ref API. To focus on the call flow, the example omits return value checks and error handling. For the complete sample, see [02_asccomm_urma_batch_write](../../../../../examples/aicore/asccomm/02_asccomm_urma_batch_write/README_en.md).

```cpp
// Data size transferred in a single communication.
constexpr uint64_t BYTES = 1024U;
// Maximum number of logical channels. Adjust it based on the number of channels created on the host side. channel_num must not exceed this value.
constexpr uint32_t MAX_CHANNEL_NUM = 8U;
// Batch workspace size: divided into 64-byte task slots, it must accommodate one write task for each logical channel (the total number of slots must be less than the task submission capacity of the channel).
constexpr uint32_t BATCH_BUF_SIZE = MAX_CHANNEL_NUM * 64U;

extern "C" __vector__ __global__ __aicore__ void asccomm_multi_channel_write_kernel(
    uint64_t multi_channel, GM_ADDR local_buffer, __gm__ uint64_t* remote_buffers,
    uint32_t channel_num)
{
    // Declare the batch UB workspace. The batch API does not depend on Init. alignas(32) ensures that the start address is 32-byte aligned.
    alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    // Create the asccomm object.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;

    // Create the multi-channel batch handle.
    auto multi_batch_handle = asccomm.make_batch_handle(
        multi_channel, asccomm_local, BATCH_BUF_SIZE);

    // Obtain the remote registered memory address for each logical channel, select the logical channel, and add a write task through the returned handle reference.
    for (uint32_t channel_idx = 0U; channel_idx < channel_num; ++channel_idx) {
        GM_ADDR peer_remote_addr = reinterpret_cast<GM_ADDR>(remote_buffers[channel_idx]);
        auto& peer_batch_handle = asccomm.get_handle_ref(multi_batch_handle, channel_idx, peer_remote_addr);
        asccomm.write_nbi(peer_batch_handle, peer_remote_addr, local_buffer, BYTES);
    }

    // Submit through the multi-channel batch handle and wait for all tasks to complete.
    asccomm.batch_commit(multi_batch_handle);
    asccomm.drain(multi_batch_handle);
}
```
