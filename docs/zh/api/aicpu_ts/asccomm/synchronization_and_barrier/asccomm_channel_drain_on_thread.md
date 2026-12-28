# asccomm_channel_drain_on_thread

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

等待指定Channel上已提交的通信操作完成。当前实现中，UB类协议下本接口在本端任务队列追加Notify等待任务，PCIE协议下本接口不做完成等待直接返回成功；确认通信任务是否完成的方法见[确认通信任务完成](#确认通信任务完成)。

本接口用于等待调用前已经提交的任务完成，不为调用后提交的任务增加保序约束。若需要保证屏障前后的通道读写操作顺序，请调用[asccomm_channel_fence_on_thread](asccomm_channel_fence_on_thread.md)。

## 函数原型

```cpp
int32_t asccomm_channel_drain_on_thread(ThreadHandle thread, ChannelHandle channel)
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
| `ASCCOMM_SUCCESS`（0） | 处理成功，不表示通信任务已完成。UB类协议下表示已向本端任务队列追加Notify等待任务（批量提交模式下先缓存，缓存满时提前提交，或调用`asccomm_batch_mode_end`后提交），内部drain资源缺失时跳过等待并返回成功；PCIE协议下不做完成等待，直接返回成功。 |
| `ASCCOMM_E_PTR` | Thread或Channel句柄为0，或Thread资源、本地任务缓存指针为空。 |
| `ASCCOMM_E_PARA` | Thread/Channel资源、通信任务提交队列或UB drain资源参数不合法。 |
| `ASCCOMM_E_NOT_SUPPORT` | Channel协议不是`COMM_PROTOCOL_PCIE`或当前支持的UB类协议。 |
| `ASCCOMM_E_TIMEOUT` | 触发任务提交时，等待通信任务提交队列空间超时。 |
| `ASCCOMM_E_AGAIN` | UB类协议下通道提交队列空间不足，需重试。 |
| `ASCCOMM_E_UNAVAIL` | UB类协议下通道上下文不可用或已失效。 |
| `ASCCOMM_E_INTERNAL` | 任务生成、驱动查询或配置、本地任务缓存操作等内部执行失败。 |

## 约束说明

- 当前实现支持`COMM_PROTOCOL_PCIE`和[UB类协议](../../../../guide/programming_model/communication_pattern_selection.md#通信协议分类与选择)（`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBC_TP`、`COMM_PROTOCOL_UB_MEM`、`COMM_PROTOCOL_UBOE`、`COMM_PROTOCOL_UB_RTP`），其他协议返回`ASCCOMM_E_NOT_SUPPORT`；协议取值见[CommProtocol](../../../aicore/asccomm/CommProtocol.md)。
- UB类协议下，本接口在Channel的内部drain资源（本地Notify索引0与远端buffer索引0，二者类型为当前实现约定的内部资源类型，保护类型为URMA（Unified Remote Memory Access，统一远端内存访问））上提交一次读任务，并在本端任务队列追加Notify等待任务（超时1836秒）后返回，不等待通信完成；内部drain资源缺失时跳过等待并返回成功。提交队列空间不足时可能阻塞等待（默认超时1856秒，可通过[asccomm_thread_res_acquire_timeout](../other_operations/asccomm_thread_res_acquire_timeout.md)配置），超时返回`ASCCOMM_E_TIMEOUT`。批量提交模式下追加的等待任务先缓存，缓存满时提前提交，或调用[asccomm_batch_mode_end](../other_operations/asccomm_batch_mode_end.md)后提交。
- UB类协议下，本接口实际提交内部读任务时会消费并清除Channel上由[asccomm_channel_fence_on_thread](asccomm_channel_fence_on_thread.md)设置的fence标志；内部drain资源缺失或参数不合法提前返回时不消费该标志。
- PCIE协议下本接口不做完成等待，返回`ASCCOMM_SUCCESS`仅表示提交路径无阻塞，调用方不得据此认为数据传输已完成。
- 同一个`ThreadHandle`不支持多线程并发访问。
- 同一个`ChannelHandle`不支持多线程并发访问。

### 确认通信任务完成

本接口或数据传输接口返回`ASCCOMM_SUCCESS`不表示通信任务已完成。在AICPU_TS上，同一个`ThreadHandle`提交的任务按提交顺序执行，任务所在的队列取决于协议（见下表）；本端任务队列（RTSQ，Remote Transport Sequence Queue）的硬件队头（SQ_HEAD）追上已发布的队尾（SQ_TAIL）时，本端任务队列中的任务均已执行完毕。

各协议下任务的执行与完成确认方式如下。

| 协议 | 完成确认方式 |
| --- | --- |
| `COMM_PROTOCOL_PCIE` | 数据接口提交的拷贝、归约和写值任务在本端任务队列中执行，本接口不追加等待任务。等待本端任务队列队头追上队尾即可确认数据传输完成；也可调用[asccomm_channel_notify_record_on_thread](asccomm_channel_notify_record_on_thread.md)通知对端，两端在[asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md)返回后各自等待本端任务队列，同步信号是否已到达仅在等待任务未超时结束时可确认（`timeOut`为0时等待任务只在信号到达后结束；否则需在应用层增加确认）。 |
| UB类协议（`COMM_PROTOCOL_UB_CTP`、`COMM_PROTOCOL_UBC_TP`、`COMM_PROTOCOL_UB_MEM`、`COMM_PROTOCOL_UBOE`、`COMM_PROTOCOL_UB_RTP`） | 数据传输任务在UB工作队列中执行，本端任务队列只承载门铃任务和Notify等待任务。本接口提交内部读任务（带完成通知）并追加Notify等待任务后返回；调用本接口后（批量提交模式下先调用[asccomm_batch_mode_end](../other_operations/asccomm_batch_mode_end.md)）等待本端任务队列队头追上队尾，仅表示该等待任务已结束。本接口追加的等待任务超时为1836秒且不通过返回值反馈，超时也会结束，队头追上队尾不能证明同步信号已到达；且本接口使用通道内部保留的Notify（索引0），无法通过[asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md)等待该信号，需要严格确认时应在应用层增加确认。内部drain资源缺失时本接口跳过等待，此时通常也无法使用Notify等待任务，需保证Channel具备本地Notify与远端buffer资源。 |

等待本端任务队列的方法：公开稳定接口中暂无等待线程任务完成的接口。当前实现中可参考以下方式，均属于当前实现内部细节、非稳定对外契约，使用前需确认与当前版本匹配。

- 调用hcomm的实验接口`HcommThreadJoin(thread, timeout)`（声明于`"hcomm/hcomm_primitives_expt.h"`，由设备侧运行库导出）。`timeout`单位为秒，返回0表示队头已追平队尾，返回9表示超时，也可能返回2、4、5（指针、内部执行、协议不支持类错误）。当前实现中`timeout`为0时可能在比较队头与队尾前即返回超时，需传入大于0的值。
- 使用驱动接口查询本端任务队列：由`thread`对应线程实体的内部字段获取本端任务队列ID（参考示例[WaitForLocalRtsq](../../../../../../examples/aicpu_ts/aicpu_ts_direct/utils/aicpu_timing.h)），先获取硬件队尾，再循环获取硬件队头直到二者相等。

批量提交模式下，应先调用[asccomm_batch_mode_end](../other_operations/asccomm_batch_mode_end.md)提交缓存任务，再等待本端任务队列。跨Rank的数据可见性需配合远端同步：写操作的对端在[asccomm_channel_notify_wait_on_thread](asccomm_channel_notify_wait_on_thread.md)返回后，同样需等待其本端任务队列；与上文一致，只有等待任务未超时结束（如`timeOut`为0）时才能确认同步信号已到达，否则需在应用层增加确认。

## 调用示例

```cpp
// thread为控制面传入的有效ThreadHandle资源句柄；channel为控制面传入的有效ChannelHandle资源句柄。
int32_t ret = asccomm_channel_drain_on_thread(thread, channel);
```
