# asccomm_read_on_thread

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

在指定Channel上发起单边读，将远端`src`指向的`len`字节数据读取到本端`dst`指向的内存。接口调用方为`dst`所在节点。

## 函数原型

```cpp
int32_t asccomm_read_on_thread(ThreadHandle thread, ChannelHandle channel, void *dst, const void *src, uint64_t len)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| thread | 输入 | 通信线程句柄。控制面创建Thread资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ThreadHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| channel | 输入 | 通信通道句柄。控制面创建Channel资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ChannelHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| dst | 输出 | 本端目标地址，用于接收读取的数据。 |
| src | 输入 | 远端源地址，提供待读取的数据。 |
| len | 输入 | 数据长度（字节）。 |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 读请求处理成功。UB类协议和PCIE协议下读任务已生成（批量提交模式下先缓存，由`asccomm_batch_mode_end`统一提交；非批量模式下立即提交），不表示任务已完成，确认方法见[确认通信任务完成](../synchronization_and_barrier/asccomm_channel_drain_on_thread.md#确认通信任务完成)。 |
| `ASCCOMM_E_PTR` | `dst`或`src`为空、Thread或Channel句柄为0，或所需资源地址为空。 |
| `ASCCOMM_E_PARA` | Thread或Channel资源、通信上下文或内存保护参数不合法。 |
| `ASCCOMM_E_NOT_SUPPORT` | Channel协议不是UB类协议或`COMM_PROTOCOL_PCIE`。 |
| `ASCCOMM_E_TIMEOUT` | 通信任务提交队列等待超时。 |
| `ASCCOMM_E_AGAIN` | UB类协议下通道提交队列空间不足，需重试。 |
| `ASCCOMM_E_UNAVAIL` | UB类协议下通道上下文不可用或已失效。 |
| `ASCCOMM_E_INTERNAL` | 任务、队列等内部异常。 |

## 约束说明

- 本接口支持UB类协议（`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBC_TP`、`COMM_PROTOCOL_UB_MEM`、`COMM_PROTOCOL_UBOE`、`COMM_PROTOCOL_UB_RTP`）和`COMM_PROTOCOL_PCIE`，协议取值见[CommProtocol](../../../aicore/asccomm/CommProtocol.md)。
- PCIE协议下`src`地址范围必须落在远端已注册的IPC通信内存范围内，否则返回`ASCCOMM_E_PARA`。
- `dst`和`src`应使用该Channel对应的本端和远端通信内存地址。
- `src`地址范围必须落在远端已注册的通信内存范围内。
- 同一个`ThreadHandle`不支持多线程并发访问。
- 同一个`ChannelHandle`不支持多线程并发访问。

## 调用示例

```cpp
// thread为控制面传入的有效ThreadHandle资源句柄；channel为控制面传入的有效ChannelHandle资源句柄。
// src为远端通信内存地址；dst为本端目标地址。
uint64_t len = 1024;
int32_t ret = asccomm_read_on_thread(thread, channel, dst, src, len);
```
