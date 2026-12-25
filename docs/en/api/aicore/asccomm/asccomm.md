# asccomm

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:20:41.084Z pushedAt=2026-12-23T09:31:20.154Z nl=2 -->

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

`asc::asccomm` is an AI Core-side point-to-point communication API template that provides two call chains: the common API and the batch API. The common API adds a single read, write, write-notify, atomic operation, or reduce-write task through `ChannelHandle`. This call chain requires a temporary workspace to be provided through [init](./init.md) first, and uses [commit](./commit.md) and [drain](./drain.md) to control task submission and completion waiting. The batch_handle batch API supports adding multiple tasks and then submitting them together: the UB_CTP protocol supports single-channel or multi-channel batch (in multi-channel mode, multiple logical channels share the same batch handle and underlying communication resources), while the RoCE protocol supports only single-channel batch. This call chain does not depend on `init`; its UB (Unified Buffer) workspace is provided by [make_batch_handle](./make_batch_handle.md), and completion waiting uses the batch [drain](./drain.md).

The underlying communication resources of a channel include the SQ (Send Queue) and the CQ (Completion Queue): when a communication task is added, the task description is written to the SQ; after the task completes, a completion record (CQE) is generated and written to the CQ, and [drain](./drain.md) waits for task completion by polling the CQ. In this document, a task slot corresponds to a 64-byte WQE (Work Queue Element) block in the SQ. The task submission capacity is the SQ depth (sqDepth), and the completion record capacity is the CQ depth (cqDepth), both of which are determined when the Host side creates the channel resources. The two types of resources are occupied differently: the SQ is occupied by task slots, and the number of slots occupied by a single task depends on the task type; the CQ is occupied by completion records, and whether a completion record is generated depends on the `cqe` field of the task `config`.

## Prototype

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm;
```

## Parameters

**Table 1** Template parameters

| Parameter | Description |
| --- | --- |
| `comm_protocol` | Communication protocol type. RoCE supports `COMM_PROTOCOL_ROCE` (which uses the 1825 NIC by default, with `COMM_PROTOCOL_ROCEV2_HNS1825` as its alias) and `COMM_PROTOCOL_ROCEV2_MLX5`. URMA supports `COMM_PROTOCOL_UB_CTP` and its backend aliases. The default value is `COMM_PROTOCOL_UB_CTP`. The selected protocol determines the corresponding communication path. |

The batch API supports the UB_CTP and RoCE protocols. In single-channel mode, the handle returned by [make_batch_handle](./make_batch_handle.md) is used directly to add tasks. To submit tasks to multiple channels, create a separate batch handle for each channel. Multi-channel mode is supported only by the UB_CTP protocol: multiple logical channels share the same batch handle and underlying communication resources. Use [get_handle_ref](./get_handle_ref.md) to select a logical channel and add tasks, and use the multi-channel batch handle returned by `make_batch_handle` to execute [batch_commit](./batch_commit.md) and the batch [drain](./drain.md). RoCE does not support multi-channel mode.

The RoCE NIC is selected through a template parameter: `asc::asccomm<asc::COMM_PROTOCOL_ROCE>` uses the SP561 series NIC based on the Hi1825 chip by default (hereinafter referred to as the 1825 NIC, with `COMM_PROTOCOL_ROCEV2_HNS1825` as its alias), and `asc::asccomm<asc::COMM_PROTOCOL_ROCEV2_MLX5>` uses the RoCE backend that supports the ConnectX-7 NIC (hereinafter referred to as the CX7 NIC). The two backends can be used in the same compilation unit. In the protocol support status table below, the RoCE (1825 NIC) column describes the 1825 backend, and the RoCE (CX7 NIC) column describes the CX7 backend.

## Return Value

APIs that return a status code generally use `0` to indicate success and a non-`0` value to indicate failure. Task submission APIs (such as [write_nbi](./write_nbi.md) and [commit](./commit.md)) return only `0` in normal scenarios; when a constraint is not satisfied, they report the error through a debug-time assertion (Trap) instead of returning an error code. [drain](./drain.md) first triggers a debug-time assertion (Trap) on a polling timeout or a completion record error, and then returns the protocol-specific error code. `make_batch_handle` directly returns the batch handle and does not return a status code. For the specific return value of each API, see the corresponding API document.

## Constraints

**Protocol constraints**

**Table 2** Protocol support for common APIs

| API | UB_CTP | RoCE (1825 NIC) | RoCE (CX7 NIC) |
| --- | --- | --- | --- |
| `init` | Supported | Supported | Supported |
| `lock` | Supported | Supported | Supported |
| `unlock` | Supported | Supported | Supported |
| `read_nbi` | Supported | Supported | Supported |
| `write_nbi` | Supported | Supported | Supported |
| `write_value_nbi` | Supported | Not supported | Supported |
| `write_with_notify_nbi` | Supported | Not supported | Not supported |
| `atomic_faa_nbi` | Supported | Not supported | Supported |
| `atomic_cas_nbi` | Supported | Not supported | Supported |
| `write_reduce_nbi` | Supported | Not supported | Not supported |
| `commit` | Supported | Supported | Supported |
| `drain` | Supported | Supported | Supported |

**Table 3** Protocol support for batch API

| API | UB_CTP | RoCE (1825 NIC) | RoCE (CX7 NIC) |
| --- | --- | --- | --- |
| `make_batch_handle` | Supported | Supported | Supported |
| `get_handle_ref` | Supported | Supported | Supported |
| `write_nbi` | Supported | Supported | Supported |
| `read_nbi` | Supported | Supported | Supported |
| `write_with_notify_nbi` | Supported | Not supported | Not supported |
| `batch_commit` | Supported | Supported | Supported |
| `drain` | Supported | Supported | Supported |

The `ChannelHandle` passed in must point to a channel entity that matches the selected protocol.

**General constraints**

- Before calling the communication API, the caller must complete initialization of the communication channel resources.
- While using a batch_handle, you must exclusively hold its associated channel resources. You cannot mix common APIs or use multiple batch_handle instances concurrently. For detailed constraints, see [make_batch_handle](./make_batch_handle.md) and [drain](./drain.md).

For detailed constraints on each API, such as workspace requirements, task submission capacity, and completion record configuration, see the corresponding API document, for example [init](./init.md), [write_nbi](./write_nbi.md), and [commit](./commit.md).

For the Host-side handle creation API in multi-channel mode, see [make_multi_channel_handle](./make_multi_channel_handle.md). This API provides two overloads: the HCCL communication domain and the Hcomm Endpoint.

## Examples

The following shows an example of calling the asccomm API. To focus on the call flow, the example omits return value checks and error handling. For a complete example of the common API, see [01_asccomm_urma_write_read_nbi](../../../../../examples/aicore/asccomm/01_asccomm_urma_write_read_nbi/README_en.md). For a complete example of the batch API, see [02_asccomm_urma_batch_write](../../../../../examples/aicore/asccomm/02_asccomm_urma_batch_write/README_en.md). For complete examples of the RoCE protocol, see [04_asccomm_roce_normal_write_read](../../../../../examples/aicore/asccomm/04_asccomm_roce_normal_write_read/README_en.md) (common API) and [05_asccomm_roce_batch_write_read](../../../../../examples/aicore/asccomm/05_asccomm_roce_batch_write_read/README_en.md) (batch API).

Common API:

```cpp
// Single-communication data transfer size.
constexpr uint64_t BYTES = 1024U;
// Initialize the UB temporary workspace size: it must not be less than 512 bytes.
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void write_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Prepare the UB temporary workspace; alignas(32) ensures the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // Create the asccomm object and initialize the UB temporary workspace.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // Write the local_buffer data on this side to remote_buffer on the remote side.
    asccomm.write_nbi(channel, remote_buffer, local_buffer, BYTES);

    // Block and wait for the write task to complete.
    asccomm.drain(channel);
}
```

Batch API:

```cpp
// Single-communication data transfer size.
constexpr uint64_t BYTES = 1024U;
// Number of write tasks added in a single batch.
constexpr uint32_t TASK_NUM = 4U;
// Batch workspace size: divided into 64-byte task slots, it must accommodate the slots of the entire batch of tasks (the total number of slots must be less than the task submission capacity of the channel).
constexpr uint32_t BATCH_BUF_SIZE = TASK_NUM * 64U;

extern "C" __vector__ __global__ __aicore__ void asccomm_batch_write_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // Declare the batch UB workspace. The batch API does not depend on Init; alignas(32) ensures the start address is aligned to 32 bytes.
    alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    // Create the asccomm object.
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;

    // Create a single-channel batch handle and bind the batch workspace. remote_buffer is used to select the remote registered memory.
    auto batch_handle = asccomm.make_batch_handle(
        channel, asccomm_local, BATCH_BUF_SIZE, remote_buffer);

    // Add TASK_NUM write tasks to the current batch in sequence, writing to different remote offsets. The tasks are first accumulated in the batch workspace and have not been submitted yet.
    for (uint32_t i = 0U; i < TASK_NUM; ++i) {
        asccomm.write_nbi(batch_handle, remote_buffer + i * BYTES, local_buffer, BYTES);
    }

    // Submit all tasks accumulated in the current batch at once.
    asccomm.batch_commit(batch_handle);

    // Block and wait for all completion records generated by the entire batch of tasks.
    asccomm.drain(batch_handle);
}
```
