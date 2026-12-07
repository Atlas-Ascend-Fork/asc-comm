# get_cq_pi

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

返回软件累计预期的CQ位置，单位为CQE。该值不能判断硬件完成项是否就绪。

## 函数原型

```cpp
__simt_callee__ __forceinline__ uint32_t get_cq_pi() const;
```

## 使用说明

CQ可用容量为`get_cq_depth() - (get_cq_pi() - get_cq_ci())`。与[指定位置写](./simt_write_nbi.md)配套使用。读取游标不触发轮询或预留；计算无符号差值时，在途占用须受队列深度约束。
