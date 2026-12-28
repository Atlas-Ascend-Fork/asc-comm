# asccomm_batch_mode_end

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

该接口用于结束[asccomm_batch_mode_start](asccomm_batch_mode_start.md)开启的批量提交模式。调用本接口时，当前AI CPU执行线程在该模式下缓存的通信任务会被统一提交，并恢复该执行线程的自动任务提交模式。接口成功返回表示提交动作成功，不表示硬件通信任务已经全部完成。

## 函数原型

```cpp
int32_t asccomm_batch_mode_end(const char *batchTag)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| batchTag | 输入 | 批次标识，需要与asccomm_batch_mode_start传入的batchTag一致。NULL或空字符串对应临时批次。 |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 结束批量提交模式并提交缓存任务成功；没有待提交任务时也返回此值。 |
| `ASCCOMM_E_PTR` | Thread资源、本地任务缓存指针为空，或提交缓存任务时所需地址为空。 |
| `ASCCOMM_E_PARA` | Thread资源、通信任务提交队列或上下文参数不合法，或非NULL的`batchTag`长度超过上限。 |
| `ASCCOMM_E_TIMEOUT` | 提交缓存任务时，通信队列空间不足且等待超时。 |
| `ASCCOMM_E_INTERNAL` | 结束批量提交模式、提交缓存任务或清理已注册Thread时发生内部异常。 |

## 约束说明

- Start与End应成对调用，且Start、End以及两者之间提交的数据面通信任务必须在同一AI CPU执行线程中执行。
- End按当前批次标签提交对应Thread资源集合，不影响其他标签下的集合。
- 非NULL的`batchTag`须以`'\0'`结尾且不超过511字节，否则返回`ASCCOMM_E_PARA`。
- End只提交当前AI CPU执行线程在批量模式下缓存的尚未提交任务；当前缓存容量为128，缓存满时会提前提交。
- End结束批量模式后恢复自动任务提交模式。
- 批量模式期间没有需要提交的缓存任务时，End仍返回`ASCCOMM_SUCCESS`。
- End先关闭批量模式，再提交当前标签下已注册Thread资源的缓存任务；提交成功后清理当前标签的资源集合。若提交失败，批量模式已关闭，但当前标签的资源集合会保留，可直接调用End重试提交同一批资源。在重试成功前，新提交的数据面任务不会再进入批量缓存。
- End成功返回表示缓存任务提交动作成功，不表示硬件通信任务已经全部完成。
- 提交后确认任务完成的方法见[确认通信任务完成](../synchronization_and_barrier/asccomm_channel_drain_on_thread.md#确认通信任务完成)。
- 并发说明：本接口须串行调用。

## 调用示例

```cpp
const char *batchTag = "batch-1";
// 开启批量模式
int32_t ret = asccomm_batch_mode_start(batchTag);

// 批量模式期间，通信任务会先缓存
// ...

// 结束批量模式并统一提交缓存任务
ret = asccomm_batch_mode_end(batchTag);
(void)ret; // 示例省略错误处理，实际调用时应检查返回值
```
