# enforce_tail_ack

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

为普通延迟写批次的最后一条请求设置odr=5、fence=1和cqe=1，不追加NOP，也不发布队列。

## 函数原型

```cpp
__simt_callee__ __forceinline__ int32_t enforce_tail_ack() const;
```

## 使用说明

所有生产者汇合后由一个线程调用。成功或批次为空返回0。若预留失败，清除失败批次记录并返回-1；调用方跳过发布并重试整批。成功后先发布，再执行drain。
