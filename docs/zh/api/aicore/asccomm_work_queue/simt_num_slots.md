# num_slots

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

计算一条WQE的64字节槽位数，用于[指定位置写](./simt_write_nbi.md)的布局规划。

## 函数原型

```cpp
template <
    asccomm_urma_op_code op = asccomm_urma_op_code::WRITE,
    std::enable_if_t<asc::detail::is_work_queue_sge_op<op>, int> = 0>
__simt_callee__ static constexpr uint32_t num_slots(uint32_t num_sges);

template <asccomm_urma_op_code op, std::enable_if_t<asc::detail::is_work_queue_fixed_op<op>, int> = 0>
__simt_callee__ static constexpr uint32_t num_slots();

template <
    asccomm_urma_op_code op, typename T,
    std::enable_if_t<
        op == asccomm_urma_op_code::WRITE && std::is_trivially_copyable_v<T> && (sizeof(T) <= 16U), int> = 0>
__simt_callee__ static constexpr uint32_t num_slots();
```

## 使用说明

SGE版本支持WRITE、READ、WRITE_WITH_NOTIFY及WRITE_WITH_REDUCE。有效SGE数为1～13，通知写最多11项；无效计数或编码超过256字节返回0。固定操作FAA和CAS各占2槽，NOP占1槽。内联WRITE接收不超过16字节的可平凡复制类型。各重载均不计发布用NOP。
