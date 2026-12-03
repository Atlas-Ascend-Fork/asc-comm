# asccomm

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

头文件路径：`"asccomm/asccomm_simt.h"`。

`asc::simt::asccomm`是SIMD（Single Instruction Multiple Data，单指令多数据）路径`asc::asccomm`在SIMT（Single Instruction Multiple Threads，单指令多线程）执行空间的对应接口模板，提供相同的点对点通信原语（write_nbi、read_nbi等），适用于LocalTensor和pipe同步原语不可用的SIMT Kernel侧代码。普通接口通过`channel`逐条添加读、写、写通知和原子操作任务；批量接口通过[make_batch_handle](./simt_make_batch_handle.md)创建的批量句柄添加任务，再通过[batch_commit](./simt_batch_commit.md)统一提交。批量任务还支持通过Group协作组由组内多个线程协作提交。

通道的底层通信资源包含SQ（Send Queue，发送队列）与CQ（Completion Queue，完成队列）：添加通信任务时，任务描述写入SQ；任务完成后生成完成记录（CQE，Completion Queue Entry）写入CQ，[drain](./simt_drain.md)通过轮询CQ等待任务完成。任务以WQE（Work Queue Element，工作队列元素）描述，一个WQE占1-2个任务槽位，每个任务槽位为64字节，即一个WQEBB（WQE Basic Block，WQE基本块）。普通接口（`channel`入参）的槽位占用与提交方式相关：立即提交（`commit`为`true`）的写/读任务占2个任务槽位，延迟提交（`commit`为`false`）的写/读任务占1个任务槽位（容量规划时还需为后续的立即提交任务额外计入2个任务槽位）。任务提交容量即SQ深度（sqDepth），由Host侧创建通道资源时确定。Group协作批量每轮需要的SQ和CQ槽位见[Group模式容量规划](./simt_batch_commit.md#group模式容量规划)。

典型使用流程如下：

1. 创建asccomm对象并调用[init](./simt_init.md)完成初始化。
2. 通过对应接口异步提交通信任务。
3. 调用[drain](./simt_drain.md)阻塞等待通信任务完成。

## 函数原型

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm;
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `comm_protocol` | 通信协议类型，当前仅支持`COMM_PROTOCOL_UB_CTP`，默认值为`COMM_PROTOCOL_UB_CTP`，选定协议即确定对应通信路径。 |

## 约束说明

**协议约束**

- SIMT实现当前仅支持`COMM_PROTOCOL_UB_CTP`协议，不支持`COMM_PROTOCOL_ROCE`。

**通用约束**

- 调用通信接口前，通信通道资源需要由调用方完成初始化。
- 使用普通任务提交接口前，调用方须先调用[init](./simt_init.md)，并保证传输长度满足对应接口的约束。提交接口的状态码不用于验证这些前置条件。
- asccomm对象为lane（线程）私有：普通接口由单个线程调用；批量Group协作重载中，一个线程规划SQ（Send Queue）范围，组内每个线程写入各自的任务槽位，[batch_commit](./simt_batch_commit.md)在这些写入就绪后统一发布。
- SIMT路径没有独立的Commit接口。`commit`为`false`的任务驻留在发送队列中，直到后续`commit`为`true`的任务触发提交。
- 同一通道不能同时被本类和SIMD的`asc::asccomm`驱动。

## 调用示例

asccomm接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理，普通接口完整样例参见[04_simt_asccomm_urma](../../../../../examples/aicore/asccomm/04_simt_asccomm_urma/README.md)，批量提交完整样例参见[06_simt_asccomm_urma_batch_perf](../../../../../examples/aicore/asccomm/06_simt_asccomm_urma_batch_perf/README.md)。

普通接口：

```cpp
// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;

__simt_callee__ void simt_write_op(
    ChannelHandle channel, __gm__ uint8_t* local_buffer, __gm__ uint8_t* remote_buffer)
{
    // 创建SIMT asccomm对象并初始化，COMM_PROTOCOL_UB_CTP协议无需临时工作区
    asc::simt::asccomm<> asccomm;
    asccomm.init(nullptr, 0);

    // 本端local_buffer数据写入远端remote_buffer
    asccomm.write_nbi(channel, remote_buffer, local_buffer, BYTES);

    // 阻塞等待写任务完成
    asccomm.drain(channel);
}
```

批量接口：

```cpp
// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;
// 批量工作区大小：不小于256字节，不随批量任务数增长
constexpr uint32_t BATCH_BUF_SIZE = 256U;

__simt_callee__ void simt_batch_write_op(
    ChannelHandle channel, __gm__ uint8_t* local_buffer, __gm__ uint8_t* remote_base)
{
    // 声明批量UB工作区，起始地址按16字节对齐
    alignas(16) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    asc::simt::asccomm<> asccomm;
    asccomm.init(nullptr, 0);

    // 创建批量句柄并绑定批量工作区
    auto batch_handle = asccomm.make_batch_handle(channel, asccomm_local, BATCH_BUF_SIZE);

    // 添加当前批次任务并提交
    asccomm.write_nbi(batch_handle, remote_base, local_buffer, BYTES);
    asccomm.batch_commit(batch_handle);

    // 复用批量句柄添加并提交下一批任务
    asccomm.write_nbi(batch_handle, remote_base + BYTES, local_buffer, BYTES);
    asccomm.batch_commit(batch_handle);

    // 等待累计提交任务生成的全部完成记录
    asccomm.drain(batch_handle);
}
```
