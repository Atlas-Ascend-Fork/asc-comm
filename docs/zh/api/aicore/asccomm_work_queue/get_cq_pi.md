---
okftype: reference.api
description: "读取UB工作队列描述符中的完成队列（CQ）生产者索引。该值表示软件累计预期的完成项数，按32位无符号数回绕。硬件写入CQE的进度须通过轮询确认。"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_cq_pi
version: ">=9.2.0"
---
# get_cq_pi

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

读取UB工作队列描述符中的完成队列（CQ）生产者索引。该值表示软件累计预期的完成项数，按32位无符号数回绕。硬件写入CQE的进度须通过轮询确认。

## 函数原型

```cpp
__aicore__ inline uint32_t get_cq_pi() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，软件预期的CQ位置，单位为CQE。

## 约束说明

- 调用前须初始化[urma_jetty](./urma_jetty.md)。查询不轮询CQ，也不预留队列空间。
- SIMD普通请求每次成功入队增加一个预期CQE。指定位置写和填充写通过[ring_doorbell(end_sq_pi, num_cqe)](./ring_doorbell.md)发布新区间时，CQ PI增加`num_cqe`。

## 调用示例

`jetty`为已初始化的`asc::urma_jetty<>`对象。计算软件已计入、尚未消费的预期CQE数。

```cpp
const uint32_t pending_cqes = jetty.get_cq_pi() - jetty.get_cq_ci();
```
