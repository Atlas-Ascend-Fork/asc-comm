# asccomm_channel_notify_record_on_thread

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

向指定Channel的远端Notify发送同步信号，主要用于Channel两端同步等待场景。

## 函数原型

```cpp
int32_t asccomm_channel_notify_record_on_thread(ThreadHandle thread, ChannelHandle channel, uint32_t remoteNotifyIdx)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| thread | 输入 | 通信线程句柄。控制面创建Thread资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ThreadHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| channel | 输入 | 通信通道句柄。控制面创建Channel资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ChannelHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| remoteNotifyIdx | 输入 | 远端Notify索引。取值范围为`[0, remoteNotifyNum)`，其中`remoteNotifyNum`为Channel资源中的远端Notify数量。 |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 通知任务已生成：批量提交模式下先缓存，由`asccomm_batch_mode_end`统一提交；非批量模式下立即提交，不表示通知已送达。PCIE协议下写值任务已生成且不等待完成，确认方法见[确认通信任务完成](asccomm_channel_drain_on_thread.md#确认通信任务完成)。 |
| `ASCCOMM_E_PTR` | Thread或Channel句柄为0，或通信资源、内存保护指针为空。 |
| `ASCCOMM_E_PARA` | Thread/Channel资源、通信上下文、Notify或内存保护参数不合法。 |
| `ASCCOMM_E_NOT_SUPPORT` | Channel协议不是UB类协议或`COMM_PROTOCOL_PCIE`。 |
| `ASCCOMM_E_TIMEOUT` | 通信任务提交队列等待超时。 |
| `ASCCOMM_E_AGAIN` | UB类协议下通道提交队列空间不足，需重试。 |
| `ASCCOMM_E_UNAVAIL` | UB类协议下通道上下文不可用或已失效。 |
| `ASCCOMM_E_INTERNAL` | 任务生成、队列或本地任务缓存等内部异常。 |

## 约束说明

- 本接口支持UB类协议（`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBC_TP`、`COMM_PROTOCOL_UB_MEM`、`COMM_PROTOCOL_UBOE`、`COMM_PROTOCOL_UB_RTP`）和`COMM_PROTOCOL_PCIE`，协议取值见[CommProtocol](../../../aicore/asccomm/CommProtocol.md)。
- `remoteNotifyIdx`必须小于通道远端Notify数量，并且对应的Notify资源类型和内存保护参数须正确；PCIE协议下远端Notify须为PCIE通道创建时注册的Notify资源，否则返回`ASCCOMM_E_PARA`。
- 通知任务提交时机与Thread资源的提交策略一致；普通模式可立即提交，批量模式或缓存满时按当前实现提交。
- 该接口需与[asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md)配合使用。
- 同一个`ThreadHandle`不支持多线程并发访问。
- 同一个`ChannelHandle`不支持多线程并发访问。

## 调用示例

```cpp
// thread为控制面传入的有效ThreadHandle资源句柄；channel为控制面传入的有效ChannelHandle资源句柄；remoteNotifyIdx为远端Notify索引。
uint32_t remoteNotifyIdx = 0;
int32_t ret = asccomm_channel_notify_record_on_thread(thread, channel, remoteNotifyIdx);
```
