# set_wqe_buff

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

绑定SIMD WQE暂存区和拷贝使用的同步事件。

## 函数原型

```cpp
__aicore__ inline void set_wqe_buff(__ubuf__ uint8_t* wqe_buff, event_t event_id);
```

## 使用说明

wqe_buff指向至少128字节的UB空间。event_id由调用方预留，用于PIPE_S与PIPE_MTE3双向同步。提交前绑定，待之前的拷贝完成后才可重新绑定。
