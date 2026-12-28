# asccomm_channel_fence_on_thread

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

在指定Channel上设置屏障标志，用于保证屏障前的通道读写操作先于屏障后的通道读写操作完成。不同协议下的行为见[约束说明](#约束说明)。

## 函数原型

```cpp
int32_t asccomm_channel_fence_on_thread(ThreadHandle thread, ChannelHandle channel)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| thread | 输入 | 通信线程句柄。控制面创建Thread资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ThreadHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| channel | 输入 | 通信通道句柄。控制面创建Channel资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ChannelHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 屏障标志设置成功；PCIE协议下不设置fence标志，直接返回成功。 |
| `ASCCOMM_E_PTR` | Thread或Channel句柄为0，或Thread资源指针为空。 |
| `ASCCOMM_E_PARA` | Thread/Channel资源不合法；非PCIE协议下通信上下文参数不合法。 |

## 约束说明

- 本接口只设置Channel的fence标志；该标志由下一次相关传输任务或UB类协议下实际提交内部读任务的[asccomm_channel_drain_on_thread](asccomm_channel_drain_on_thread.md)消费并清零。UB类协议下，带该标志的任务按强序（Strong Order）与完成有序（Ordered）语义下发（参见[URMA的事务序](../../../../guide/programming_model/execution_model.md#urma的事务序)）；UB类协议下`asccomm_channel_drain_on_thread`提前返回（内部drain资源缺失、参数不合法）时不清除该标志。
- 非PCIE协议下Channel资源必须已具备可用的通信上下文；缺少该上下文时返回`ASCCOMM_E_PARA`。
- AICPU侧调用时，通信引擎为AICPU_TS，支持[UB类协议](../../../../guide/programming_model/communication_pattern_selection.md#通信协议分类与选择)（`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBC_TP`、`COMM_PROTOCOL_UB_MEM`、`COMM_PROTOCOL_UBOE`、`COMM_PROTOCOL_UB_RTP`）和`COMM_PROTOCOL_PCIE`，协议取值见[CommProtocol](../../../aicore/asccomm/CommProtocol.md)。
- PCIE协议下本接口不设置fence标志，直接返回`ASCCOMM_SUCCESS`，不提供屏障语义。
- 同一个`ThreadHandle`不支持多线程并发访问。
- 同一个`ChannelHandle`不支持多线程并发访问。

## 调用示例

```cpp
// thread为控制面传入的有效ThreadHandle资源句柄；channel为控制面传入的有效ChannelHandle资源句柄。
int32_t ret = asccomm_channel_fence_on_thread(thread, channel);
```
