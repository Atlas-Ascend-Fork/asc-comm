---
okftype: reference.api
description: "读取UB工作队列描述符中的完成队列（CQ）总容量。每条请求本端完成通知的WQE占用一个CQE。"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_cq_depth
version: ">=9.2.0"
---
# get_cq_depth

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

读取UB工作队列描述符中的完成队列（CQ）总容量。每条请求本端完成通知的WQE占用一个CQE。

## 函数原型

```cpp
__aicore__ inline uint32_t get_cq_depth() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，CQ总容量，单位为CQE。

## 约束说明

- 调用前须初始化[urma_jetty](./urma_jetty.md)。查询不轮询CQ，也不预留队列空间。
- Host创建通道时须将CQ深度设为2的幂。按[get_cq_pi()](./get_cq_pi.md)与[get_cq_ci()](./get_cq_ci.md)的无符号差值计算占用量。计算剩余容量时，还须扣除未发布的指定位置写和填充写所需的CQE数。

## 调用示例

`jetty`为已初始化的`asc::urma_jetty<>`对象。在没有待发布区间时，计算CQ剩余容量。

```cpp
const uint32_t pending_cqes = jetty.get_cq_pi() - jetty.get_cq_ci();
const uint32_t free_cqes = jetty.get_cq_depth() - pending_cqes;
```
