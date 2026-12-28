# asccomm_batch_transfer_on_thread

## 产品支持情况

<!-- npu="960" id7 -->
- Ascend 960DT系列产品：支持
<!-- end id7 -->
<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3系列产品：不支持
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2系列产品：不支持
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas推理系列产品：不支持
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas训练系列产品：不支持
<!-- end id6 -->

## 功能说明

头文件路径：`"aicpu_ts/asccomm/asccomm_primitives.h"`。

在指定线程和通道上异步提交一组传输任务。每个传输任务由`asccomm_batch_transfer_desc`描述，定义位于`"aicpu_ts/asccomm/asccomm_res_defs.h"`，支持单边写、单边读、写归约、归约读、带通知的写、带通知的归约写以及通知记录等操作类型。

## 函数原型

```cpp
int32_t asccomm_batch_transfer_on_thread(ThreadHandle thread, ChannelHandle channel,
    const asccomm_batch_transfer_desc* transferDescs, uint32_t transferDescNum)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| thread | 输入 | 通信线程句柄。控制面创建Thread资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ThreadHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| channel | 输入 | 通信通道句柄。控制面创建Channel资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ChannelHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| transferDescs | 输入 | 批量传输描述符数组，数组中每个元素描述一个传输任务，按数组顺序依次提交。类型为`asccomm_batch_transfer_desc`，定义见`"aicpu_ts/asccomm/asccomm_res_defs.h"`。 |
| transferDescNum | 输入 | 描述符数量，须大于0。 |

### transferDescs说明

`asccomm_batch_transfer_desc`定义于`"aicpu_ts/asccomm/asccomm_res_defs.h"`，用于描述一个批量传输任务。该结构体包含保留字段和联合体，调用方应先使用`{}`初始化整个描述符，再按`transType`设置对应的联合体成员。

| 字段 | 说明 |
| --- | --- |
| `transType` | 传输任务类型，取值见下表。 |
| `reserved[4]` | 保留字段。当前实现不读取，建议保持为0。 |
| `transferInfo` | 联合体，按`transType`选择对应成员保存任务参数。 |

`transferInfo`中的`raws`为原始字节视图。当前接口不读取`raws`，调用方应使用下表中的具体任务成员设置参数。

| `transType` | `transferInfo`成员 | 字段说明 |
| --- | --- | --- |
| `ASCCOMM_TRANSFER_TYPE_WRITE` | `write` | `len`为传输字节数；`src`为本端源地址；`dst`为远端目的地址。 |
| `ASCCOMM_TRANSFER_TYPE_READ` | `read` | `len`为传输字节数；`src`为远端源地址；`dst`为本端目的地址。 |
| `ASCCOMM_TRANSFER_TYPE_WRITE_REDUCE` | `reduce` | `count`为元素个数；`src`为本端源地址；`dst`为远端目的地址；`dataType`为数据类型；`reduceOp`为归约操作。 |
| `ASCCOMM_TRANSFER_TYPE_READ_REDUCE` | `reduce` | `count`为元素个数；`src`为远端源地址；`dst`为本端目的地址；`dataType`为数据类型；`reduceOp`为归约操作。 |
| `ASCCOMM_TRANSFER_TYPE_WRITE_WITH_NOTIFY` | `writeWithNotify` | `len`为传输字节数；`src`为本端源地址；`dst`为远端目的地址；`notifyIdx`为远端Notify索引。 |
| `ASCCOMM_TRANSFER_TYPE_WRITE_REDUCE_WITH_NOTIFY` | `writeReduceWithNotify` | `count`为元素个数；`src`为本端源地址；`dst`为远端目的地址；`dataType`为数据类型；`reduceOp`为归约操作；`notifyIdx`为远端Notify索引。 |
| `ASCCOMM_TRANSFER_TYPE_NOTIFY_RECORD` | `notifyRecord` | `notifyIdx`为远端Notify索引。 |
| `ASCCOMM_TRANSFER_TYPE_INVALID` | 不适用 | 当前实现不接受，返回`ASCCOMM_E_PARA`。 |

### 归约类描述符支持说明

`ASCCOMM_TRANSFER_TYPE_WRITE_REDUCE`、`ASCCOMM_TRANSFER_TYPE_READ_REDUCE`和`ASCCOMM_TRANSFER_TYPE_WRITE_REDUCE_WITH_NOTIFY`的`dataType`和`reduceOp`支持范围相同。

| 维度 | 支持值 |
| --- | --- |
| `dataType` | `ASCCOMM_DATA_TYPE_INT8`、`ASCCOMM_DATA_TYPE_INT16`、`ASCCOMM_DATA_TYPE_INT32`、`ASCCOMM_DATA_TYPE_UINT8`、`ASCCOMM_DATA_TYPE_UINT16`、`ASCCOMM_DATA_TYPE_UINT32`、`ASCCOMM_DATA_TYPE_FP16`、`ASCCOMM_DATA_TYPE_FP32`、`ASCCOMM_DATA_TYPE_BFP16` |
| `reduceOp` | `ASCCOMM_REDUCE_SUM`、`ASCCOMM_REDUCE_MAX`、`ASCCOMM_REDUCE_MIN` |

不支持时的返回值如下：

| 场景 | 返回值 |
| --- | --- |
| `ASCCOMM_REDUCE_PROD` | `ASCCOMM_E_NOT_SUPPORT` |
| `ASCCOMM_DATA_TYPE_INT64`、`ASCCOMM_DATA_TYPE_UINT64`、`ASCCOMM_DATA_TYPE_FP64`、`ASCCOMM_DATA_TYPE_INT128` | `ASCCOMM_E_NOT_SUPPORT` |
| `ASCCOMM_DATA_TYPE_HIF8`、`ASCCOMM_DATA_TYPE_FP8E4M3`、`ASCCOMM_DATA_TYPE_FP8E5M2`、`ASCCOMM_DATA_TYPE_FP8E8M0`、`ASCCOMM_DATA_TYPE_RESERVED` | `ASCCOMM_E_PARA` |
| `ASCCOMM_REDUCE_RESERVED` | `ASCCOMM_E_PARA` |
| `count * sizeof(dataType)`溢出 | `ASCCOMM_E_PARA` |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 传输任务已生成：批量提交模式下先缓存，由`asccomm_batch_mode_end`统一提交；非批量模式下立即提交。不表示任务已完成，确认方法见[确认通信任务完成](../synchronization_and_barrier/asccomm_channel_drain_on_thread.md#确认通信任务完成)。 |
| `ASCCOMM_E_PARA` | 参数或通信资源配置不合法。 |
| `ASCCOMM_E_PTR` | 句柄、指针或任务地址为空或无效。 |
| `ASCCOMM_E_NOT_SUPPORT` | Channel协议不是当前支持的UB类协议，或当前不支持指定的数据类型或归约操作。 |
| `ASCCOMM_E_TIMEOUT` | 立即提交时通信队列空间不足且等待超时。 |
| `ASCCOMM_E_AGAIN` | UB类协议下通道提交队列空间不足，需重试。 |
| `ASCCOMM_E_UNAVAIL` | UB类协议下通道上下文不可用或已失效。 |
| `ASCCOMM_E_INTERNAL` | 内部执行异常。 |

## 约束说明

- 本接口仅支持UB类协议（`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBC_TP`、`COMM_PROTOCOL_UB_MEM`、`COMM_PROTOCOL_UBOE`、`COMM_PROTOCOL_UB_RTP`），其他协议返回`ASCCOMM_E_NOT_SUPPORT`。协议取值见[CommProtocol](../../../aicore/asccomm/CommProtocol.md)。
- `transferDescs`不能为NULL，`transferDescNum`必须大于0。
- 除`ASCCOMM_TRANSFER_TYPE_NOTIFY_RECORD`外，每个描述符的源地址和目的地址均不能为NULL，且地址范围须落在通道已注册的通信内存范围内。
- 带通知的传输任务和通知记录任务中的`notifyIdx`必须对应Channel的有效远端Notify资源。
- 同一个`ThreadHandle`不支持多线程并发访问。
- 同一个`ChannelHandle`不支持多线程并发访问。

## 调用示例

```cpp
// thread为控制面传入的有效ThreadHandle资源句柄；channel为控制面传入的有效ChannelHandle资源句柄。
// localBuffer/localBuffer2为本端已注册通信内存源地址，对应描述符的src字段；remoteBuffer/remoteBuffer2为对端已注册通信内存目的地址，对应描述符的dst字段。
asccomm_batch_transfer_desc descs[2] = {};

// 描述符1：单边写
descs[0].transType = ASCCOMM_TRANSFER_TYPE_WRITE;
descs[0].transferInfo.write.len = 4096;
descs[0].transferInfo.write.dst = remoteBuffer;    // 远端地址
descs[0].transferInfo.write.src = localBuffer;     // 本地地址

// 描述符2：单边写（带通知）
descs[1].transType = ASCCOMM_TRANSFER_TYPE_WRITE_WITH_NOTIFY;
descs[1].transferInfo.writeWithNotify.len = 8192;
descs[1].transferInfo.writeWithNotify.dst = remoteBuffer2;    // 远端地址
descs[1].transferInfo.writeWithNotify.src = localBuffer2;     // 本地地址
descs[1].transferInfo.writeWithNotify.notifyIdx = 0;          // 通知索引

// 提交批量传输。此处省略错误处理，实际调用时应检查ret
int32_t ret = asccomm_batch_transfer_on_thread(thread, channel, descs, 2);
(void)ret;
```
