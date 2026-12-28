# asccomm_channel_notify_wait_on_thread_with_default_timeout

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

生成本地Notify等待任务，等待指定Channel上的同步信号，使用[asccomm_set_notify_wait_timeout](../other_operations/asccomm_set_notify_wait_timeout.md)设置的默认超时时间。

## 函数原型

```cpp
int32_t asccomm_channel_notify_wait_on_thread_with_default_timeout(ThreadHandle thread, ChannelHandle channel, uint32_t localNotifyIdx)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| thread | 输入 | 通信线程句柄。控制面创建Thread资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ThreadHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| channel | 输入 | 通信通道句柄。控制面创建Channel资源后，将该句柄作为AI CPU Kernel参数传入；调用时不能为0。类型为`ChannelHandle`，包含`"aicpu_ts/asccomm/asccomm_primitives.h"`后即可使用。 |
| localNotifyIdx | 输入 | 本地Notify索引。非PCIE协议下当前实现要求`localNotifyIdx < localNotifyNum - 1`，实际使用本地Notify数组中索引为`localNotifyIdx + 1`的Notify，索引0由drain占用、预留给内部使用；PCIE协议下要求`localNotifyIdx < localNotifyNum`，直接使用索引为`localNotifyIdx`的Notify。其中`localNotifyNum`为Channel资源中的本地Notify数量。 |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 通知等待任务已生成；不表示同步信号已到达。 |
| `ASCCOMM_E_PTR` | Thread或Channel句柄为0，或Thread资源、本地任务缓存指针为空。 |
| `ASCCOMM_E_PARA` | Thread/Channel资源、本地Notify索引或Notify资源参数不合法。 |
| `ASCCOMM_E_TIMEOUT` | 触发任务提交时，等待通信任务提交队列空间超时；不表示Notify等待任务超时。 |
| `ASCCOMM_E_INTERNAL` | 任务生成、驱动查询或配置、本地任务缓存操作等内部执行失败。 |

## 约束说明

- 非PCIE协议下`localNotifyIdx`必须满足`localNotifyIdx < localNotifyNum - 1`，其中`localNotifyNum`为Channel资源中的本地Notify数量；索引0由drain占用、预留给内部使用，实际使用`localNotifyIdx + 1`对应的Notify。PCIE协议下`localNotifyIdx`必须小于`localNotifyNum`，直接使用索引为`localNotifyIdx`的Notify。
- 该接口需与[asccomm_channel_notify_record_on_thread](asccomm_channel_notify_record_on_thread.md)配合使用。
- 默认超时时间通过[asccomm_set_notify_wait_timeout](../other_operations/asccomm_set_notify_wait_timeout.md)在当前AI CPU执行线程中设置，对该执行线程后续调用默认超时接口生效；未设置时当前实现为1836秒。
- 默认超时时间为0表示永久等待，大于0表示具体等待秒数。
- 通知等待任务提交时机与Thread资源的提交策略一致；普通模式可立即提交，批量模式或缓存满时按当前实现提交。
- 默认超时时间仅作用于Notify等待任务本身。本接口提交等待任务后立即返回，Notify等待超时不通过返回值反馈；任务是否已结束需通过本端任务队列确认，确认方法见[确认通信任务完成](asccomm_channel_drain_on_thread.md#确认通信任务完成)。本端任务队列清空仅说明等待任务已结束，不能证明同步信号已到达（等待任务超时也会结束）；需要严格确认时，应将默认超时时间设置为0（永久等待，同步信号未到达时将一直等待，需谨慎使用；可通过asccomm_set_notify_wait_timeout设置）或在应用层增加确认。
- 同一个`ThreadHandle`不支持多线程并发访问。
- 同一个`ChannelHandle`不支持多线程并发访问。

## 调用示例

```cpp
// thread为控制面传入的有效ThreadHandle资源句柄；channel为控制面传入的有效ChannelHandle资源句柄；localNotifyIdx为本地Notify索引。
// 默认超时时间已由asccomm_set_notify_wait_timeout设置。
uint32_t localNotifyIdx = 0;
int32_t ret = asccomm_channel_notify_wait_on_thread_with_default_timeout(thread, channel, localNotifyIdx);
```
