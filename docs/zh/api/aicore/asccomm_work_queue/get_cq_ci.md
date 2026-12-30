---
okftype: reference.api
description: "读取UB工作队列描述符中的完成队列（CQ）消费者索引。软件回收完成项时推进该索引。"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_cq_ci
version: ">=9.2.0"
---
# get_cq_ci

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

读取UB工作队列描述符中的完成队列（CQ）消费者索引。软件回收完成项时推进该索引。

## 函数原型

```cpp
__aicore__ inline uint32_t get_cq_ci() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，软件已消费的CQ位置，单位为CQE。

## 约束说明

- 调用前须初始化[urma_jetty](./urma_jetty.md)。查询不轮询CQ，也不预留队列空间。
- 需要等待已发布请求完成时调用[drain](./drain.md)。指定位置写须有覆盖批尾的有序完成项，才能确认整批完成。用[get_cq_pi()](./get_cq_pi.md)减去CQ CI计算未回收的预期CQE数，按32位无符号数处理回绕。

## 调用示例

`jetty`为已初始化的`asc::urma_jetty<>`对象。所有延迟请求均已发布，只有一个消费者回收CQE。记录回收前后的CQ CI，计算实际消费的CQE数。

```cpp
const uint32_t before = jetty.get_cq_ci();
if (jetty.drain<1000000U>() == 0) {
    const uint32_t consumed_cqes = jetty.get_cq_ci() - before;
}
```
