---
okftype: reference.api
description: "读取UB工作队列描述符中的发送队列（SQ）生产者索引。普通请求成功入队时推进该索引，延迟发布的请求也计入其中。"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_sq_pi
version: ">=9.2.0"
---
# get_sq_pi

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

读取UB工作队列描述符中的发送队列（SQ）生产者索引。普通请求成功入队时推进该索引，延迟发布的请求也计入其中。

## 函数原型

```cpp
__aicore__ inline uint32_t get_sq_pi() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，已计入SQ游标的区间右开边界，单位为WQEBB。

## 约束说明

- 调用前须初始化[urma_jetty](./urma_jetty.md)。查询不轮询CQ，也不预留队列空间。
- [指定位置写](./simt_write_nbi.md#指定sq位置写的游标与容量)和[填充写](./write_nop_nbi.md)由调用方分配位置，写入时不推进SQ PI。SIMD调用[ring_doorbell(end_sq_pi, num_cqe)](./ring_doorbell.md)发布后，SQ PI更新为`end_sq_pi`。

## 调用示例

`jetty`为已初始化的`asc::urma_jetty<>`对象。在没有待发布区间时，取下一批指定位置写的起点。

```cpp
const uint32_t begin_sq_pi = jetty.get_sq_pi();
```
