# CCU接口简介

CCU API分为Host控制面和CCU kernel数据面两类。控制面负责通信域、通信实例、片上资源
和任务下发；数据面负责参数加载、资源使用、数据搬运和同步。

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

## 数据面接口分类

- [参数加载/存储](arg_load_store/README.md)
- [数据搬运](data_movement/README.md)
- [资源申请与操作](resource_allocation_operation/README.md)
- [同步](synchronization/README.md)
- [循环与循环组](loop/README.md)

## Host控制面

- [Host控制面API](host/README.md)
- [编译接口](compiler.md)
- [ccuc编译器支持的kernel标记与JIT参数](kernel_markers_and_jit.md)

## 头文件

Host侧声明位于`ccu_runtime.h`；CCU kernel侧声明位于`ccu_intrinsics.h`。以上头文件随CCU开发环境发布，安装后位于`tools/ccuc/include`目录。使用`ccuc`编译时可省略显式包含。

## 版本与容量

以下数值适用于Ascend 950PR&950DT，表示硬件容量上限。每个任务实际可用的资源由HComm instance和channel配置决定。

| 宏 | 定义值 | 含义和规格 |
| --- | --- | --- |
| `CCU_VAR_MAX` | `3072` | XN变量槽位上限；逻辑编号为`0`到`3071`。 |
| `CCU_EVENT_MAX` | `1024` | CKE事件槽位上限；逻辑编号为`0`到`1023`。 |
| `CCU_BUF_MAX` | `1536` | CCU本地Buffer block数量上限，单位是block，不是字节。 |
| `CCU_CHANNEL_MAX` | `128` | 硬件channel总数上限；当前目标有2个内部loopback channel，最多126个peer channel。实际可用peer channel数由通信拓扑决定。 |
| `CCU_CCUA_COUNT` | `4` | 当前目标定义的CCUA执行单元数量。 |
| `CCU_RESOURCE_SPACE_SIZE` | `72ULL * 1024 * 1024` | CCU资源空间容量，单位为字节，即`72 MiB`；不是单个XN、CKE或Buffer block的大小。 |
