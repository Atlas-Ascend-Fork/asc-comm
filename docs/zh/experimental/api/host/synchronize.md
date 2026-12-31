# 同步、超时与清理

## 产品支持情况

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

`ccu_synchronize`等待当前instance在指定stream上的CCU kernel任务。等待必须设置有限超时时间，确认任务终止后才能释放相关资源。

`ccu_status_string`配合`ccu_status_t`返回状态描述字符串，用于日志打印或错误提示。

## 函数原型

```cpp
ccu_status_t ccu_synchronize(
    ccu_instance_t instance, void *stream, uint64_t timeout_ms);

const char *ccu_status_string(ccu_status_t status);
```

## 参数说明

| 参数 | 输入/输出 | 类型 | 说明 |
| --- | --- | --- | --- |
| `instance` | 输入 | `ccu_instance_t` | HCOMM提供的instance句柄 |
| `stream` | 输入 | `void *` | 提交kernel任务的stream |
| `timeout_ms` | 输入 | `uint64_t` | 等待超时时间，单位为毫秒 |
| `status` | 输入 | `ccu_status_t` | 要转换为文本的状态值 |

## `ccu_synchronize`返回值

| 返回值 | 说明 | 处理 |
| --- | --- | --- |
| `CCU_STATUS_SUCCESS` | 等待成功或当前没有待同步任务 | 正常执行成功后读取输出。失败后的清理同步成功仅用于确认可以回收资源 |
| `CCU_STATUS_TIMEOUT_RECOVERED` | 当前任务已终止，输出无效 | 释放资源，不再使用该instance提交任务 |
| `CCU_STATUS_RECOVERY_FAILED` | 恢复失败，任务可能仍在执行 | 停止提交，保留本批任务使用的资源，进入故障恢复流程 |
| `CCU_STATUS_CONTEXT_POISONED` | 当前实例状态不可恢复 | 停止提交，仅在已确认任务终止后清理资源 |
| `CCU_STATUS_BUSY` | 任务未完成或资源仍被占用 | 保留资源，在限定时间内重试同步 |
| `CCU_STATUS_INVALID_ARGUMENT` | 参数非法 | 检查instance/stream |
| `CCU_STATUS_RUNTIME_ERROR` | 同步准备、提交或执行出错 | 保留首次错误，按下述约束确认任务终止后再释放资源 |

完整状态定义见[状态类型](status.md)。

## `ccu_status_string`返回值

返回状态描述字符串。未知状态值返回`"unknown status"`。

## 约束说明

- 所有等待必须设置有限超时时间，不能无限等待。
- 同步前切换设备失败时，运行时尚未等待或中止任务，会保留待同步记录。
  仅凭`CCU_STATUS_RUNTIME_ERROR`无法判断任务是否已经终止。
- 对可恢复的同步准备错误或资源占用，可在故障消除后用原instance和原stream有限次重试同步。
  清理时保留首次失败结果，不读取本批输出，不重新提交本批任务。部分任务可能已经下发。
- 未确认任务终止前，不得释放或复用任务涉及的设备内存、stream、channel及通信域。
  若重试仍无法确认终止，应停止使用相关资源并进入故障恢复流程。
- 设备恢复失败时，后续同步仅用于继续恢复或确认终止。已进入设备恢复的instance不能再提交任务。

## 调用示例

```cpp
// 1. 在stream上等待当前kernel任务，最多30秒。
ccu_status_t status = ccu_synchronize(instance, stream, 30000);

// 2. 成功时读取输出。
if (status == CCU_STATUS_SUCCESS) {
  verify_output();
} else {
  // 3. 记录同步错误，不重新下发本批任务。确认任务已结束后再释放资源。
  fprintf(stderr, "synchronize failed: %s\n", ccu_status_string(status));
}
```
