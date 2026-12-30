---
okftype: reference.api
description: "Get the initialized UB queue descriptor."
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_wq_buff
version: ">=9.2.0"
---
# get_wq_buff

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

头文件：`asccomm_work_queue/asccomm_work_queue.h`。

返回已初始化的UB队列描述符。描述符由调用方分配并持有，本接口不复制描述符内容。

## 函数原型

```cpp
__aicore__ inline __ubuf__ work_queue* get_wq_buff() const;
```

## 参数说明

无。

## 返回值说明

`__ubuf__ work_queue*`，已初始化的UB工作队列描述符地址。工作队列描述符由调用方按`sizeof(work_queue)`分配。

## 约束说明

- 返回的描述符须已由[urma_jetty](./urma_jetty.md)构造函数初始化，未初始化的描述符不可用。
- 描述符须在所有使用者（含SIMT侧队列）结束后才可释放。
- 与SIMT队列交接前，须完成描述符初始化并同步所有生产者。

## 调用示例

SIMD在同一AIV上将UB描述符地址直接传给SIMT向量函数。描述符和独立的SIMT批次状态在向量函数执行期间保持有效。以下片段取自[SIMT入队与SIMD发布](./simt_urma_jetty.md#simt入队与simd发布)。

```cpp
asc_sync_notify(PIPE_S, PIPE_V, EVENT_ID1);
asc_sync_wait(PIPE_S, PIPE_V, EVENT_ID1);
asc_vf_call<simt_mixed_produce_vf>(
    dim3(32), jetty.get_wq_buff(), batch, peer.entity, status, local_buffer, remote_buffer);
asc_sync_notify(PIPE_V, PIPE_S, EVENT_ID1);
asc_sync_wait(PIPE_V, PIPE_S, EVENT_ID1);
```
