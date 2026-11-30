# asccomm_sge

## 功能说明

头文件路径：`"asccomm_work_queue/asccomm_work_queue_simt.h"`。

SIMT路径多SGE写接口的源段描述结构，描述一段连续的本端源数据。多SGE写时由用户构造asccomm_sge数组传入[write_nbi](./simt_write_nbi.md)的`sges`参数，写入远端的数据为各源段依次拼接的结果；普通写接口不使用本结构。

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
