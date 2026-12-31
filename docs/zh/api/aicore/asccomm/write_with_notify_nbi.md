# write_with_notify_nbi

## 产品支持情况

<!-- npu="960" id1 -->
- Ascend 960DT系列产品：支持
<!-- end id1 -->
<!-- npu="950" id2 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id2 -->
<!-- npu="A3" id3 -->
- Atlas A3系列产品：不支持
<!-- end id3 -->
<!-- npu="910b" id4 -->
- Atlas A2系列产品：不支持
<!-- end id4 -->
<!-- npu="310b" id5 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id5 -->
<!-- npu="310p" id6 -->
- Atlas推理系列产品：不支持
<!-- end id6 -->
<!-- npu="910" id7 -->
- Atlas训练系列产品：不支持
<!-- end id7 -->

## 功能说明

头文件路径：`"asccomm/asccomm.h"`。

将本端数据写入远端`dst`，并携带远端通知地址和通知值。写任务支持连续写和多SGE（Scatter-Gather Element，离散内存段描述）离散写两种模式：连续写模式将本端`src`起始的单段连续数据写入远端`dst`；多SGE离散写模式将`src_descs`给出的多个离散内存段写入远端`dst`，写入数据为各源段依次拼接的结果。接口提供普通`channel`重载和批量`batch_handle`重载：普通重载直接向通道添加任务；批量重载将写通知任务添加到当前批次，后续由[batch_commit](./batch_commit.md)统一提交。

连续写模式下，单个`write_with_notify_nbi`任务在发送队列中占用2个任务槽位（128字节）。多SGE离散写模式下，单个`write_with_notify_nbi`任务的占用随内存段数量增加：UB_CTP与UBoE协议下占用任务槽位数 = `2 + ⌈(src_num − 3) ÷ 4⌉`（向上取整）。

## 函数原型

普通接口：

```cpp
template <
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t write_with_notify_nbi(
    ChannelHandle channel,
    GM_ADDR dst,
    GM_ADDR src,
    uint64_t len,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```

批量接口：

```cpp
template <
    auto const& config = ASCCOMM_DEFAULT_CFG,
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t write_with_notify_nbi(
    T& batch_handle,
    GM_ADDR dst,
    GM_ADDR src,
    uint32_t len,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```

普通多SGE接口：

```cpp
template <
    bool commit = true,
    pipe_t commit_pipe = PIPE_S,
    pipe_t req_pipe = PIPE_MTE3,
    auto const& config = ASCCOMM_DEFAULT_CFG>
__aicore__ inline int32_t write_with_notify_nbi(
    ChannelHandle channel,
    GM_ADDR dst,
    const buf_desc* src_descs,
    uint32_t src_num,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```

批量多SGE接口：

```cpp
template <
    auto const& config = ASCCOMM_DEFAULT_CFG,
    typename T,
    typename handle_traits<T>::ChannelType* = nullptr>
__aicore__ inline int32_t write_with_notify_nbi(
    T& batch_handle,
    GM_ADDR dst,
    const buf_desc* src_descs,
    uint32_t src_num,
    GM_ADDR notify_addr,
    uint64_t notify_val);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `commit` | 普通接口是否在提交任务时立即commit。批量接口不提供该参数。 |
| `commit_pipe` | 普通接口commit使用的pipe，默认`PIPE_S`。 |
| `req_pipe` | 普通接口请求使用的pipe，默认`PIPE_MTE3`。 |
| `config` | WQE控制配置，默认为`ASCCOMM_DEFAULT_CFG`（执行序为relax order + CQE保序上报 + 启用fence + 需要上报CQE）。|
| `T` | 批量句柄类型，由`batch_handle`实参推导。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `channel` | 输入 | 普通接口使用的通信通道句柄。 |
| `batch_handle` | 输入/输出 | [make_batch_handle](./make_batch_handle.md)创建的单通道批量句柄，或[get_handle_ref](./get_handle_ref.md)返回的batch_handle引用。 |
| `dst` | 输出 | 远端目的GM（Global Memory，全局内存）绝对地址。 |
| `src` | 输入 | 本端源GM绝对地址。 |
| `len` | 输入 | 写入长度，单位为字节。 |
| `notify_addr` | 输入 | 远端通知GM绝对地址。 |
| `notify_val` | 输入 | 远端通知值。 |
| `src_descs` | 输入 | 本端离散内存段描述数组（多SGE接口），每个元素包含`addr`（段起始GM地址）与`len`（段长度，单位为字节）。 |
| `src_num` | 输入 | 内存段数量（多SGE接口）。取值范围为[1, 11]。 |

## 返回值说明

**表3** 返回值说明

| 返回值 | 说明 |
| --- | --- |
| `0` | 普通任务提交成功，或写通知任务成功添加到当前批次。 |

接口约束不满足时（如批量工作区剩余空间不足）通过调试期断言（Trap）报告错误，不返回错误码。

## 约束说明

**通用约束**

- 仅支持UB_CTP与UBoE协议。
- 写入长度`len`（多SGE离散写模式为各段`len`之和）需大于0，且不超过256MB（`256 * 1024 * 1024`字节）。
- 远端写入区间（起始地址`dst`、长度为写入长度）和远端通知地址（起始地址`notify_addr`、长度为8字节）必须落在通道注册的远端注册内存范围内。

**普通接口**

- 调用前通信通道需已完成初始化，并通过[init](./init.md)提供临时工作区。
- `commit`模板参数设为`false`时，积攒的延迟提交任务槽位数之和不得超过`sqDepth`，需在SQ（Send Queue，发送队列）溢出前通过[commit](./commit.md)或自动commit全部提交，并按需通过[drain](./drain.md)回收完成记录。
- 延迟提交场景（多次延迟commit + 最后一次commit）下，仅最后一次commit应生成完成记录（即中间任务的`config.cqe`设为0，最后一次设为1）。

**批量接口**

- 调用前通信通道需已完成初始化，并通过[make_batch_handle](./make_batch_handle.md)创建批量句柄并绑定批量工作区，无需调用`init`提供临时工作区。
- `dst`访问区间和`notify_addr`必须属于创建或选择batch_handle时指定的同一远端注册内存。
- 添加完成后需要调用[batch_commit](./batch_commit.md)。多通道模式通过[get_handle_ref](./get_handle_ref.md)返回的句柄引用添加任务，并通过[make_batch_handle](./make_batch_handle.md)返回的多通道批量句柄提交。使用期间需要独占关联的通道资源。

## 调用示例

write_with_notify_nbi接口的调用示例如下。为聚焦调用流程，示例省略返回值检查与错误处理。

普通接口：

```cpp
// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;
// 写任务完成后写入远端通知地址的通知值
constexpr uint64_t NOTIFY_VAL = 1U;
// 初始化UB临时工作区大小：不得小于512字节
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void write_with_notify_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer,
    GM_ADDR notify_addr)
{
    // 准备UB临时工作区；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];

    // 创建asccomm对象并初始化UB临时工作区
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // 本端local_buffer数据写入远端remote_buffer，任务完成后向远端notify_addr写入通知值
    // 单个普通写通知任务占用2个任务提交槽位
    asccomm.write_with_notify_nbi(
        channel, remote_buffer, local_buffer, BYTES, notify_addr, NOTIFY_VAL);

    // 阻塞等待写通知任务完成
    asccomm.drain(channel);
}
```

批量接口：

```cpp
// 单次通信数据传输大小
constexpr uint64_t BYTES = 1024U;
// 写任务完成后写入远端通知地址的通知值
constexpr uint64_t NOTIFY_VAL = 1U;
// 单批添加的写通知任务数量
constexpr uint32_t TASK_NUM = 4U;
// 批量工作区大小：单个批量写通知任务占用2个任务槽位（128字节），需容纳整批任务（槽位总数需小于通道的任务提交容量）
constexpr uint32_t BATCH_BUF_SIZE = TASK_NUM * 128U;

extern "C" __vector__ __global__ __aicore__ void asccomm_batch_write_with_notify_nbi_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer,
    GM_ADDR notify_addr)
{
    // 声明批量UB工作区，批量接口不依赖Init；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];

    // 创建asccomm对象
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;

    // 创建单通道批量句柄并绑定批量工作区，remote_buffer用于选择远端注册内存
    auto batch_handle = asccomm.make_batch_handle(
        channel, asccomm_local, BATCH_BUF_SIZE, remote_buffer);

    // 向当前批次依次添加TASK_NUM个写通知任务，分别写入远端不同偏移，完成后均向notify_addr写入通知值
    for (uint32_t i = 0U; i < TASK_NUM; ++i) {
        asccomm.write_with_notify_nbi(
            batch_handle, remote_buffer + i * BYTES, local_buffer, BYTES, notify_addr, NOTIFY_VAL);
    }

    // 一次提交当前批次积攒的全部任务
    asccomm.batch_commit(batch_handle);

    // 阻塞等待整批任务生成的全部完成记录
    asccomm.drain(batch_handle);
}
```

普通多SGE接口：

本例使用[buf_desc](./buf_desc.md)数组描述本端偏移为0和512字节的两个内存段，每段256字节。单次调用将本端两个离散段按数组顺序拼接，写入远端连续的512字节。写入完成后向独立的远端通知地址写入通知值。

```cpp
extern "C" __vector__ __global__ __aicore__ void write_with_notify_nbi_multi_sge_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer, GM_ADDR notify_addr)
{
    constexpr uint32_t SGE_NUM = 2U;
    constexpr uint32_t SEG_BYTES = 256U;
    // 设置写入完成后的通知值。
    constexpr uint64_t NOTIFY_VAL = 1U;
    constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;
    // 分配并初始化AscComm工作区。
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    asccomm.init(asccomm_local, ASCCOMM_BUF_SIZE);

    // 构造本端离散内存段描述数组。
    asc::buf_desc src_descs[SGE_NUM] = {
        {local_buffer, SEG_BYTES},
        {local_buffer + 512U, SEG_BYTES}
    };
    // 添加多SGE写通知任务，使用调用方提供的远端通知地址。
    asccomm.write_with_notify_nbi(
        channel, remote_buffer, src_descs, SGE_NUM, notify_addr, NOTIFY_VAL);
    // 等待写入和通知任务完成。
    asccomm.drain(channel);
}
```

批量多SGE接口：

本例一次提交两个任务，每个任务使用两个SGE。本端每个任务的起始地址相隔1024字节，远端两个任务的数据区间连续，共1024字节。两个任务分别使用不同的8字节通知区间，通知区间与数据区间互不重叠，且位于同一远端注册内存中。

```cpp
extern "C" __vector__ __global__ __aicore__ void batch_write_with_notify_nbi_multi_sge_kernel(
    uint64_t channel, GM_ADDR local_buffer, GM_ADDR remote_buffer, GM_ADDR notify_addr)
{
    constexpr uint32_t SGE_NUM = 2U;
    constexpr uint32_t SEG_BYTES = 256U;
    // 设置每个任务的通知值。
    constexpr uint64_t NOTIFY_VAL = 1U;
    constexpr uint32_t TASK_NUM = 2U;
    // UB_CTP下，每个包含两个SGE的任务占用两个64字节槽位
    constexpr uint32_t BATCH_BUF_SIZE = TASK_NUM * 2U * 64U;
    // 分配批量任务工作区并创建批量句柄。
    alignas(32) __ubuf__ uint8_t asccomm_local[BATCH_BUF_SIZE];
    asc::asccomm<asc::COMM_PROTOCOL_UB_CTP> asccomm;
    auto batch_handle = asccomm.make_batch_handle(
        channel, asccomm_local, BATCH_BUF_SIZE, remote_buffer);

    for (uint32_t i = 0U; i < TASK_NUM; ++i) {
        GM_ADDR local_base = local_buffer + i * 1024U;
        GM_ADDR remote_base = remote_buffer + i * SGE_NUM * SEG_BYTES;
        // 构造当前任务的本端离散内存段描述数组。
        asc::buf_desc src_descs[SGE_NUM] = {
            {local_base, SEG_BYTES},
            {local_base + 512U, SEG_BYTES}
        };
        // 为当前任务选择独立的远端通知地址，并添加写通知任务。
        asccomm.write_with_notify_nbi(
            batch_handle, remote_base, src_descs, SGE_NUM, notify_addr + i * sizeof(uint64_t), NOTIFY_VAL);
    }
    // 提交批量任务。
    asccomm.batch_commit(batch_handle);
    // 等待写入和通知任务完成。
    asccomm.drain(batch_handle);
}
```
