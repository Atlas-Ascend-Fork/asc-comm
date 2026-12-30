---
okftype: reference.api
description: "Request one tail completion for the pending writes without publishing."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: related
    override_id: wq.simt.enforce_tail_ack
version: ">=9.2.0"
---
# enforce_tail_ack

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

头文件：`asccomm_work_queue/asccomm_work_queue_simt.h`。

为自动预留的延迟批次中最后一条请求设置`odr`的第2位（保留低两位）、`fence=1`和`cqe=1`，更新共享队列游标，不追加填充WQEBB，也不发布队列。

## 函数原型

```cpp
__simt_callee__ __forceinline__ int32_t enforce_tail_ack() const;
```

## 参数说明

无。

## 返回值说明

**表1** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 成功，或当前批次为空。 |
| `-1` | 批次预留失败，失败批次记录已被清除。 |

## 约束说明

- 所有生产者汇合后由一个线程调用。
- 成功后须先发布该批次，再执行drain。
- 返回`-1`时调用方须跳过发布并重试整批。

## 调用示例

VF只启动一个32线程的warp。`jetty`和`peer`已绑定SIMD初始化的描述符，`status`指向双方共享的UB状态字。所有lane汇合后，lane 0调用`enforce_tail_ack`，将入队和收尾的结果写入`*status`。

```cpp
const asc::simt::asccomm_coop_warp warp{};
const int32_t rc = jetty.write_nbi<false>(warp, peer, remote_buffer, local_buffer, 256U);
warp.sync();
if (warp.thread_rank() == 0) {
    const int32_t ack = jetty.enforce_tail_ack();
    *status = rc != 0 ? rc : ack;
}
```

SIMD完成V→S同步后读取`*status`，仅在其值为0时调用[ring_doorbell()](./ring_doorbell.md)发布。完整示例见[SIMT入队与SIMD发布](./simt_urma_jetty.md#simt入队与simd发布)。
