# signal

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

通过指定通信组team和对端rank ID，对远端signal执行原子加操作。

`signal`会根据`team`、`peer`和`ain`实例的`context_index`解析通信通道，根据`action.signal_window`及`action.signal_offset`解析远端signal地址，并通过底层asccomm提交原子加任务。

## 函数原型

```cpp
template <
    typename remote_action,
    typename descriptor_ubuf = ain_descriptor_ubuf,
    ain_commit_flags commit_flags = AIN_COMMIT_IMMED,
    auto const& config = URMA_DEFAULT_CFG>
__aicore__ inline void signal(
    HcommTeamHandle team,
    uint32_t peer,
    remote_action action,
    const descriptor_ubuf& ubuf = descriptor_ubuf{});
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `remote_action` | signal动作类型，支持`ain_signal_inc`和`ain_signal_add`，见表3。 |
| `descriptor_ubuf` | UBuf（Unified Buffer，统一缓冲区）临时工作区描述类型，默认`ain_descriptor_ubuf`。 |
| `commit_flags` | 任务提交方式。`AIN_COMMIT_IMMED`表示组装WQE（Work Queue Element，工作队列元素）后立即触发提交；`AIN_COMMIT_DELAYED`表示只组装WQE，需后续调用一个`AIN_COMMIT_IMMED`任务统一触发提交。 |
| `config` | UB_CTP WQE控制配置，默认`URMA_DEFAULT_CFG`（执行序为relax order + CQE保序上报 + 启用fence + 需要上报CQE）。自定义`config`可调整`cqe`等字段。 |

**表2** 接口参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `team` | 输入 | 通信组team句柄。 |
| `peer` | 输入 | team内的对端rank ID。 |
| `action` | 输入 | signal动作，支持`ain_signal_inc`和`ain_signal_add`。 |
| `ubuf` | 输入 | 底层asccomm使用的UBuf（Unified Buffer，统一缓冲区）临时工作区描述。 |

其中，`ubuf`的类型`ain_descriptor_ubuf`包含三个字段：`addr`（`__ubuf__ uint8_t*`，UBuf工作区起始地址）、`bytes`（`uint32_t`，工作区大小，单位为字节）和`event_id`（`uint32_t`，预留用于与底层通信引擎同步的事件ID，当前固定填`0`）。

**表3** Signal动作说明

| Signal动作 | 描述 |
| --- | --- |
| `ain_signal_inc{signal_window, signal_offset}` | 对远端signal执行原子加1。 |
| `ain_signal_add{signal_window, signal_offset, value}` | 对远端signal执行原子加`value`。 |

其中，`signal_window`为目的signal所在的对称window句柄，`signal_offset`为signal在`signal_window`内的字节偏移，`value`为原子加的值。

## 返回值说明

无返回值。

## 约束说明

- 调用前Host侧需完成team创建及signal所在对称window注册。
- `team`和`action.signal_window`需要是有效的device侧句柄；`peer`需要是team内有效rank ID。
- `action.signal_offset`对应地址需要落在`peer`的signal所在对称window注册内存范围内。
- signal地址应按`uint64_t`访问要求准备。
- `ubuf.addr`和`ubuf.bytes`需要提供可供底层asccomm初始化使用的UBuf临时工作区；`descriptor_ubuf`当前必须提供不小于512B且起始地址按32字节对齐的UBuf临时工作区。
- 使用`AIN_COMMIT_DELAYED`时，本次任务不会立即触发提交，需要后续至少提交一次`AIN_COMMIT_IMMED`的任务来保证之前任务已被提交。
- 使用`AIN_COMMIT_DELAYED`时，积攒的任务需在底层SQ（Send Queue，发送队列）溢出前通过`AIN_COMMIT_IMMED`提交积攒的任务（积攒任务的槽位数之和不得超过通道的任务提交容量，即SQ深度sqDepth，否则后续任务将因SQ溢出而失败），并通过`flush`等待完成以回收完成记录。本接口占2个任务槽位。
- 批量提交场景（多次`AIN_COMMIT_DELAYED` + 最后一次`AIN_COMMIT_IMMED`）下，仅最后一次提交应产生CQE（Completion Queue Entry，完成队列项），需将中间任务的`config`中`cqe`字段设为0、最后一次任务设为1；默认`URMA_DEFAULT_CFG`/`URMA_INLINE_CFG`的`cqe`为1，未调整配置时每个任务均会产生CQE。
- `signal`提交的是非阻塞通信任务；需要调用[flush](./flush.md)等待team内所有peer通道任务完成，或通过[flush_async](./flush_async.md)获取指定peer通道后调用[wait](./wait.md)等待完成。
- 当前只支持UB_CTP协议。

## 调用示例

signal接口的调用示例如下。

```cpp
// 初始化UBuf（Unified Buffer，统一缓冲区）工作区大小：不得小于512B
constexpr uint32_t ASCCOMM_BUF_SIZE = 512U;

extern "C" __vector__ __global__ __aicore__ void ain_signal_kernel(
    GM_ADDR team, GM_ADDR signal_window,
    uint32_t rank_num, uint32_t rank_id)
{
    // 准备UBuf工作区；alignas(32)保证起始地址按32字节对齐
    alignas(32) __ubuf__ uint8_t asccomm_local[ASCCOMM_BUF_SIZE];
    asc::ain_descriptor_ubuf ubuf{asccomm_local, ASCCOMM_BUF_SIZE, 0U};
    // 创建ain对象
    asc::ain ain;
    // 对端rank_id
    uint32_t peer = (rank_id + 1) % rank_num;
    // signal原子加的值
    uint64_t value = 1U;

    // 对远端signal执行原子递增操作，每次调用加1
    ain.signal<asc::ain_signal_inc>(team, peer,
        asc::ain_signal_inc{signal_window, 0U}, ubuf);

    // 对远端signal执行原子加value操作
    ain.signal<asc::ain_signal_add>(team, peer,
        asc::ain_signal_add{signal_window, 0U, value}, ubuf);

    // 等待team内所有peer通道通信任务完成
    ain.flush(team);
}
```
