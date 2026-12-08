# get_cq_ci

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

头文件：`asccomm_work_queue/asccomm_work_queue_simt.h`。

读取当前队列的CQ消费游标。

## 函数原型

```cpp
__simt_callee__ __forceinline__ uint32_t get_cq_ci() const;
```

## 参数说明

无。

## 返回值说明

`uint32_t`，软件已消费的CQE数量（按32位无符号数回绕），指向下一个待消费的位置。

## 约束说明

与[SQ指定位置写](./simt_write_nbi.md)配套使用。读取游标不会轮询CQ。按无符号差值计算在途CQE数时，在途数量须保持在CQ容量范围内。

## 调用示例

在SIMT侧，用已初始化的工作队列`queue`计算剩余CQ容量：

```cpp
const uint32_t cq_ci = queue.get_cq_ci();
const uint32_t pending = queue.get_cq_pi() - cq_ci;
const uint32_t free_cqes = queue.get_cq_depth() - pending;
```
