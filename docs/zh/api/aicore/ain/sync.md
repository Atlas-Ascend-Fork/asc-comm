# sync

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

头文件路径：`"ain/ain.h"`。

执行`ain_barrier_session`绑定team内的barrier同步。

`sync`会先向team内其他rank发送barrier signal，再等待其他rank写入本rank的barrier signal。无超时重载会一直等待直到同步完成；带超时重载在轮询次数超过`timeout_cycles`后返回失败。

## 函数原型

```cpp
template <typename descriptor_ubuf = ain_descriptor_ubuf>
__aicore__ inline void sync(
    ain_memory_order order,
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

```cpp
template <typename descriptor_ubuf = ain_descriptor_ubuf>
__aicore__ inline int32_t sync(
    ain_memory_order order,
    uint64_t timeout_cycles,
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `descriptor_ubuf` | UBuf（Unified Buffer，统一缓冲区）临时工作区描述类型，默认`ain_descriptor_ubuf`。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `order` | 输入 | barrier signal等待内存序，当前支持`AIN_MEMORY_ORDER_RELAX`。 |
| `timeout_cycles` | 输入 | 最大轮询次数，仅带超时重载使用。 |
| `ubuf` | 输入 | 底层asccomm使用的UBuf（Unified Buffer，统一缓冲区）临时工作区描述。 |

其中，`ubuf`的类型`ain_descriptor_ubuf`包含三个字段：`addr`（`__ubuf__ uint8_t*`，UBuf工作区起始地址）、`bytes`（`uint32_t`，工作区大小，单位为字节）和`event_id`（`uint32_t`，预留用于与底层通信引擎同步的事件ID，当前固定填`0`）。

## 返回值说明

无超时重载无返回值。

带超时重载返回值如下：

**表3** 返回值说明

| 返回值 | 描述 |
| --- | --- |
| `0` | 同步成功。 |
| `-1` | 等待超过`timeout_cycles`，同步失败。 |

## 约束说明

- 调用前需要先构造有效的[ain_barrier_session](./ain_barrier_session.md)。
- 调用前Host侧需完成team创建，并准备barrier使用的同步内存。
- `ubuf.addr`和`ubuf.bytes`需要提供可供底层asccomm初始化使用的UBuf临时工作区；`descriptor_ubuf`当前必须提供不小于512B且起始地址按32字节对齐的UBuf临时工作区。
- 当前仅支持`AIN_MEMORY_ORDER_RELAX`。该内存序只保证signal原子读写及阈值检查，不保证signal操作前后普通数据访问的内存序。
- 无超时重载会持续轮询直到所有其他rank到达barrier，调用方需要保证team内rank对称调用，避免Kernel永久等待。
- 带超时重载的`timeout_cycles`表示轮询次数，返回`-1`时只表示本rank等待超时，不会回滚已经发出的signal。
- 当前只支持UB_CTP协议。

## 调用示例

sync接口的调用示例如下，完整样例参见[01_basic_ring](../../../../../examples/aicore/ain/01_basic_ring/README.md)。

```cpp
// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;
// 初始化UBuf（Unified Buffer，统一缓冲区）工作区大小：不得小于512B
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_sync_kernel(
    GM_ADDR team, GM_ADDR dst_win, GM_ADDR src_win,
    uint32_t rank_num, uint32_t rank_id)
{
    // 准备UBuf工作区；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // barrier资源索引
    uint32_t index = 0U;
    // 创建ain对象
    asc::ain ain(index);
    asc::ain_barrier_session barrier_session(&ain, team, index);
    // 带超时barrier同步
    int32_t ret = barrier_session.sync(asc::AIN_MEMORY_ORDER_RELAX, 10000U, ubuf);
    if (ret != 0) {
        return;
    }
    // 对端rank_id
    uint32_t peer = (rank_id + 1) % rank_num;
    // 单边写：本端src_win数据写入对端dst_win
    ain.put(team, peer, dst_win, rank_id * BYTES, src_win, 0U, BYTES,
            asc::ain_remote_none{}, ubuf);
    // 无超时barrier同步
    barrier_session.sync(asc::AIN_MEMORY_ORDER_RELAX, ubuf);
}
```
