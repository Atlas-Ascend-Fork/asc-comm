---
okftype: reference.api
description: "读取UB工作队列描述符中的发送队列（SQ）总容量。一个WQEBB占64字节，一条WQE可占用多个WQEBB。"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: related
    override_id: wq.simd.get_sq_depth
version: ">=9.2.0"
---
# get_sq_depth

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

读取UB工作队列描述符中的发送队列（SQ）总容量。一个WQEBB占64字节，一条WQE可占用多个WQEBB。

## 函数原型

```cpp
__aicore__ inline uint32_t get_sq_depth() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，SQ总容量，单位为WQEBB。

## 约束说明

- 调用前须初始化[urma_jetty](./urma_jetty.md)。查询不轮询CQ，也不预留队列空间。
- Host创建通道时须将SQ深度设为2的幂。按[get_sq_pi()](./get_sq_pi.md)与[get_sq_ci()](./get_sq_ci.md)的无符号差值计算占用量。指定位置写已分配但尚未发布的区间须另行扣除。

## 调用示例

`jetty`为已初始化的`asc::urma_jetty<>`对象。在没有待发布区间时，计算SQ剩余容量。

```cpp
const uint32_t used_wqebbs = jetty.get_sq_pi() - jetty.get_sq_ci();
const uint32_t free_wqebbs = jetty.get_sq_depth() - used_wqebbs;
```
