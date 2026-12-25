# asccomm_batch_mode_start

<!-- md-trans-meta sourceCommit=149ae51b40c146ccbe3226f22c468d0e1d83295c translatedAt=2026-12-22T07:54:16.910Z pushedAt=2026-12-23T09:31:20.189Z nl=2 -->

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

Header file path: `"aicpu_ts/asccomm/asccomm_primitives.h"`.

This API enables the batch submission mode of the current AI CPU execution thread. Outside batch mode, data plane communication tasks are submitted automatically. During batch mode, data plane communication tasks to be delivered are cached first and submitted in a unified manner when [asccomm_batch_mode_end](asccomm_batch_mode_end.md) is called. A non-empty `batchTag` is also used to isolate the Thread resource collections of different batches within the current execution thread; an empty label indicates a temporary batch.

## Prototype

```cpp
int32_t asccomm_batch_mode_start(const char *batchTag)
```

## Parameters

| Parameter | Input/Output | Description |
| --- | --- | --- |
| batchTag | Input | Batch label. NULL or an empty string indicates a temporary batch; a non-empty string is used to isolate and retrieve the Thread resource collection of the corresponding batch. |

## Return Value

The return value is `int32_t`, with the following meanings.

| Return Value | Description |
| --- | --- |
| `ASCCOMM_SUCCESS` (0) | Batch submission mode enabled successfully. |
| `ASCCOMM_E_INTERNAL` | An internal exception occurred while updating the thread-local state of the batch submission mode. |

## Constraints

- **Start** and **End** must be called in pairs, and **Start**, **End**, and the data plane communication tasks submitted between them must be executed in the same AI CPU execution thread.
- **Start** records the current batch label; **End** must be passed the same label to submit and clean up that batch.
- The batch state applies only to the current AI CPU execution thread; **End** submits only the tasks cached in batch mode by the current execution thread.
- Data plane communication tasks are submitted automatically by default. **Start** switches the execution thread to batch caching, and **End** submits the cached tasks and restores automatic submission.
- In the current implementation, tasks are submitted early when the internal buffer is full; the current cache capacity is 128.
- A successful return from this API indicates that batch mode has been set successfully, not that the data-plane tasks have been submitted or completed.
- Concurrency note: This API must be called serially.

## Examples

```cpp
const char *batchTag = "batch-1";
// Enable batch mode.
int32_t ret = asccomm_batch_mode_start(batchTag);

// During batch mode, communication tasks are cached first.
// ...

// Disable batch mode and submit the cached tasks in a unified manner.
ret = asccomm_batch_mode_end(batchTag);
(void)ret; // Error handling is omitted in this example. Check the return value in actual calls.
```
