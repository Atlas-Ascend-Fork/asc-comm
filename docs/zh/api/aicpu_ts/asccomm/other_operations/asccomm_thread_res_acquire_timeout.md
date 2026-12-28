# asccomm_thread_res_acquire_timeout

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

设置当前AI CPU执行线程通信任务提交队列满时的等待超时时间。当通信任务提交队列已满时，任务提交会等待直到有可用空间或超时。

## 函数原型

```cpp
int32_t asccomm_thread_res_acquire_timeout(float timeOut)
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| timeOut | 输入 | 通信任务提交队列满等待超时时间，单位：秒。<br>0表示永不超时；大于0表示指定超时时间，传入小数时向零截断为整数秒。<br>取值不能为负数、NaN或大于`UINT32_MAX`。 |

## 返回值说明

返回值为`int32_t`，取值含义如下。

| 返回值 | 说明 |
| --- | --- |
| `ASCCOMM_SUCCESS`（0） | 通信任务提交队列满等待超时时间设置成功。 |
| `ASCCOMM_E_PARA` | `timeOut`为负数、NaN或大于`UINT32_MAX`。 |

## 约束说明

- 该超时时间仅作用于当前AI CPU执行线程后续触发的通信任务提交。
- 未设置时，当前实现默认超时时间为1856秒。
- 超时时间为0表示永不超时，可能造成长时间等待，需谨慎使用。
- `timeOut`为非负浮点数时允许传入，但会向零截断为整数秒；负数、NaN和大于`UINT32_MAX`的取值返回`ASCCOMM_E_PARA`。
- 并发说明：本接口为线程内配置，各线程互不影响。

## 调用示例

```cpp
// timeout为示例选择的队列满等待时长，实际取值由调用方根据提交策略确定。
float timeout = 1800.0f;  // 1800秒；0表示永不超时
int32_t ret = asccomm_thread_res_acquire_timeout(timeout);
```
