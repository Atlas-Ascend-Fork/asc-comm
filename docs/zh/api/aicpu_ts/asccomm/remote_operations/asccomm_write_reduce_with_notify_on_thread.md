# asccomm_write_reduce_with_notify_on_thread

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

在指定Channel上发起带通知的归约写：将本端`src`中的`count`个`dataType`类型元素写入远端`dst`，并与`dst`中的对应元素按`reduceOp`计算，将结果写回`dst`，同时向远端发送通知。接口调用方为`src`所在节点。

## 函数原型

```cpp
int32_t asccomm_write_reduce_with_notify_on_thread(ThreadHandle thread, ChannelHandle channel, void *dst, const void *src, uint64_t count, asccomm_data_type dataType, asccomm_reduce_op reduceOp, uint32_t remoteNotifyIdx)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| thread | 输入 | 通信线程句柄。控制面创建Thread资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ThreadHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| channel | 输入 | 通信通道句柄。控制面创建Channel资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ChannelHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| dst | 输出 | 远端通信内存地址，用于保存归约结果。 |
| src | 输入 | 本端通信内存地址，提供待写入的数据。 |
| count | 输入 | 元素个数。 |
| dataType | 输入 | 数据类型。类型为`asccomm_data_type`，定义见`"aicpu_ts/asccomm/asccomm_res_defs.h"`。<br>各取值行为见[dataType说明](#datatype说明)。|
| reduceOp | 输入 | 归约操作类型。类型为`asccomm_reduce_op`，定义见`"aicpu_ts/asccomm/asccomm_res_defs.h"`。<br>支持矩阵见[reduceOp说明](#reduceop说明)。 |
| remoteNotifyIdx | 输入 | 远端Notify索引。取值范围为`[0, notifyNum)`，其中`notifyNum`为Channel资源中的远端Notify数量。 |

### dataType说明

当前实现中，`asccomm_data_type`各取值的行为如下。

| dataType | 支持情况 |
| --- | --- |
| `ASCCOMM_DATA_TYPE_INT8`、`ASCCOMM_DATA_TYPE_INT16`、`ASCCOMM_DATA_TYPE_INT32`、`ASCCOMM_DATA_TYPE_UINT8`、`ASCCOMM_DATA_TYPE_UINT16`、`ASCCOMM_DATA_TYPE_UINT32`、`ASCCOMM_DATA_TYPE_FP16`、`ASCCOMM_DATA_TYPE_FP32`、`ASCCOMM_DATA_TYPE_BFP16` | 支持带通知的归约写。 |
| `ASCCOMM_DATA_TYPE_INT64`、`ASCCOMM_DATA_TYPE_UINT64`、`ASCCOMM_DATA_TYPE_FP64`、`ASCCOMM_DATA_TYPE_INT128` | 不支持，返回`ASCCOMM_E_NOT_SUPPORT`。 |
| `ASCCOMM_DATA_TYPE_HIF8`、`ASCCOMM_DATA_TYPE_FP8E4M3`、`ASCCOMM_DATA_TYPE_FP8E5M2`、`ASCCOMM_DATA_TYPE_FP8E8M0`、`ASCCOMM_DATA_TYPE_RESERVED` | 当前实现不接受，返回`ASCCOMM_E_PARA`。 |

### reduceOp说明

`asccomm_reduce_op`包含`ASCCOMM_REDUCE_SUM`、`ASCCOMM_REDUCE_PROD`、`ASCCOMM_REDUCE_MAX`、`ASCCOMM_REDUCE_MIN`和`ASCCOMM_REDUCE_RESERVED`。当前实现支持情况如下。

| reduceOp | 支持情况 |
| --- | --- |
| `ASCCOMM_REDUCE_SUM` | 支持带通知的归约写。 |
| `ASCCOMM_REDUCE_PROD` | 不支持，返回`ASCCOMM_E_NOT_SUPPORT`。 |
| `ASCCOMM_REDUCE_MAX` | 支持带通知的归约写。 |
| `ASCCOMM_REDUCE_MIN` | 支持带通知的归约写。 |
| `ASCCOMM_REDUCE_RESERVED` | 非法保留值，返回`ASCCOMM_E_PARA`。 |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 带通知的归约写请求处理成功。UB类协议下任务已生成（批量提交模式下先缓存，由`asccomm_batch_mode_end`统一提交；非批量模式下立即提交），不表示任务已完成，确认方法见[确认通信任务完成](../synchronization_and_barrier/asccomm_channel_drain_on_thread.md#确认通信任务完成)。 |
| `ASCCOMM_E_PTR` | `dst`或`src`为空、Thread或Channel句柄为0，或所需资源地址为空。 |
| `ASCCOMM_E_PARA` | `dataType`或`reduceOp`非法，`count * sizeof(dataType)`溢出，或Thread/Channel资源、内存保护参数及远端Notify参数不合法。 |
| `ASCCOMM_E_NOT_SUPPORT` | Channel协议不是UB类协议；`COMM_PROTOCOL_PCIE`不支持本接口；或当前不支持指定的数据类型或归约操作。 |
| `ASCCOMM_E_TIMEOUT` | 通信任务提交队列等待超时。 |
| `ASCCOMM_E_AGAIN` | UB类协议下通道提交队列空间不足，需重试。 |
| `ASCCOMM_E_UNAVAIL` | UB类协议下通道上下文不可用或已失效。 |
| `ASCCOMM_E_INTERNAL` | 归约任务编码、任务提交或其他内部操作异常。 |

## 约束说明

- 本接口支持UB类协议（`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBC_TP`、`COMM_PROTOCOL_UB_MEM`、`COMM_PROTOCOL_UBOE`、`COMM_PROTOCOL_UB_RTP`）；`COMM_PROTOCOL_PCIE`不支持本接口，返回`ASCCOMM_E_NOT_SUPPORT`。协议取值见[CommProtocol](../../../aicore/asccomm/CommProtocol.md)；各协议下数据类型与归约操作的取值范围见[dataType说明](#datatype说明)与[reduceOp说明](#reduceop说明)。
- `src`和`dst`应分别使用通道本端和远端已注册通信内存中的地址。
- `remoteNotifyIdx`必须小于通道远端Notify数量，并且对应的远端Notify资源类型须正确。
- `count * sizeof(dataType)`溢出时返回`ASCCOMM_E_PARA`。
- 该接口需与[asccomm_channel_notify_wait_on_thread](../synchronization_and_barrier/asccomm_channel_notify_wait_on_thread.md)配合使用。
- 同一个`ThreadHandle`不支持多线程并发访问。
- 同一个`ChannelHandle`不支持多线程并发访问。

## 调用示例

```cpp
// thread为控制面传入的有效ThreadHandle资源句柄；channel为控制面传入的有效ChannelHandle资源句柄。
// src为本端通信内存地址；dst为远端通信内存地址；remoteNotifyIdx为远端Notify索引。
uint64_t count = 256;
uint32_t remoteNotifyIdx = 0;
int32_t ret = asccomm_write_reduce_with_notify_on_thread(
    thread, channel, dst, src, count, ASCCOMM_DATA_TYPE_FP32, ASCCOMM_REDUCE_SUM, remoteNotifyIdx);
```
