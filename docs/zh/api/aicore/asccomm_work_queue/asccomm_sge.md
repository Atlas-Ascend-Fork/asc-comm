---
okftype: concept
description: "SIMT write_nbi 使用该结构描述一段连续的本端源数据"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue_simt.h
    kind: constrained_by
version: ">=9.2.0"
---
# asccomm_sge

## 功能说明

头文件路径：`"asccomm_work_queue/asccomm_work_queue_simt.h"`。

SIMT [write_nbi](./simt_write_nbi.md) 使用该结构描述一段连续的本端源数据。数组重载通过 `sges` 接收源段数组；指定位置重载由每个有效 lane 通过 `sge` 传入自己的源段。两者均按有效源段顺序写入远端。

## 定义原型

```cpp
struct asccomm_sge {
    uint64_t addr = 0U;
    uint32_t len = 0U;
};
```

## 成员说明

**表1** asccomm_sge成员说明

| 成员 | 描述 |
| --- | --- |
| `addr` | 源段起始地址，需要用户设置。 |
| `len` | 源段长度，单位为字节，需要用户设置。 |
