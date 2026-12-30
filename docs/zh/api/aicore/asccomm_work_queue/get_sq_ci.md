---
okftype: reference.api
description: "读取UB工作队列描述符中的发送队列（SQ）消费者索引。软件消费CQE后，按完成项覆盖的范围推进该索引。"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_sq_ci
version: ">=9.2.0"
---
# get_sq_ci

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

读取UB工作队列描述符中的发送队列（SQ）消费者索引。软件消费CQE后，按完成项覆盖的范围推进该索引。

## 函数原型

```cpp
__aicore__ inline uint32_t get_sq_ci() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，SQ已回收区间的右开边界，单位为WQEBB。

## 约束说明

- 调用前须初始化[urma_jetty](./urma_jetty.md)。查询不轮询CQ，也不预留队列空间。
- 用[get_sq_pi()](./get_sq_pi.md)减去SQ CI计算已计入游标且尚未回收的WQEBB数。索引按32位无符号数回绕，在途量不得超过[get_sq_depth()](./get_sq_depth.md)。

## 调用示例

`jetty`为已初始化的`asc::urma_jetty<>`对象。计算SQ中尚未回收的WQEBB数。

```cpp
const uint32_t used_wqebbs = jetty.get_sq_pi() - jetty.get_sq_ci();
```
