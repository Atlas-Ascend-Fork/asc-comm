# write_nop_nbi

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

头文件：`asccomm_work_queue/asccomm_work_queue.h`。

在调用方预留的SQ位置写入一个NOP，保持当前PI。

## 函数原型

```cpp
template <auto const& config = ASCCOMM_DEFAULT_WQE_CFG>
__aicore__ inline void write_nop_nbi(uint32_t sq_pi);
```

## 使用说明

SIMD在调用方预留的一个WQEBB写入NOP，`sq_pi`是该槽的逻辑起点。调用后SQ PI保持原值。配置支持`odr`、`fence`和`cqe`，要求`se`、`inline_en`和`auto_poll_cq`为0。使用`ring_doorbell(end_sq_pi, num_cqe)`发布包含该槽的连续前缀，该区间不得混入自动预留的WQE；若该NOP请求CQE，将其计入本次的`num_cqe`。
