# set_wq_buff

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

绑定已初始化的UB队列描述符，保留描述符内容。

## 函数原型

```cpp
__aicore__ inline void set_wq_buff(__ubuf__ work_queue* wq_buff);
```

## 使用说明

在生产者空闲时重新绑定；描述符须在所有使用者结束后才可释放。
