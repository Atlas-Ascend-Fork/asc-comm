# drain_until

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

回收已发布请求，直至SQ与CQ同时达到调用方要求的空闲容量。

## 函数原型

```cpp
template <uint64_t timeout_cycles, typename coop_group>
__simt_callee__ __forceinline__ int32_t
drain_until(const coop_group& group, uint32_t free_sqes, uint32_t free_cqes) const;
```

## 使用说明

`drain_until<timeout_cycles>(group, free_sqes, free_cqes)`回收已发布请求，直至SQ与CQ同时达到指定空闲容量。`free_sqes`以WQEBB计，为非零时额外检查两个发布槽。`free_cqes`以CQE计。每条队列由一个warp或物理lane 0的单线程组消费。返回0表示容量已满足，调用方仍须自行预留。容量目标越界、组大小不支持、轮询超时、CQE状态错误或可消费CQE耗尽而容量仍不足时返回 -1。`timeout_cycles`限定每个CQE的轮询次数。`free_sqes`为0时跳过SQ检查。
