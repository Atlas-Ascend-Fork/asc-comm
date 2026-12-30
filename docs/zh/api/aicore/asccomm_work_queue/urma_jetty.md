---
okftype: concept
description: "asc::urma_jetty是AIV侧基于工作队列的底层点对点通信接口模板"
tag:
  - roles: [communication]
dependencies:
  - path: include/aicore/asccomm_work_queue/asccomm_work_queue.h
    kind: constrained_by
aliases:
  - 批量
version: ">=9.2.0"
---
# urma_jetty

## 产品支持情况

<!-- npu="960" id7 -->
- Ascend 960DT系列产品：支持
<!-- end id7 -->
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

头文件路径：`"asccomm_work_queue/asccomm_work_queue.h"`。

`asc::urma_jetty`提供AIV侧的SIMD点对点通信接口。[write_nbi](./write_nbi.md)、[write_value_nbi](./write_value_nbi.md)和[write_with_notify_nbi](./write_with_notify_nbi.md)向远端写入数据，[read_nbi](./read_nbi.md)从远端读取数据，[read_reduce_nbi](./read_reduce_nbi.md)读取远端数据并与本端数据归约。通过[wqe_config](./wqe_config.md)配置请求的执行顺序、完成通知和轮询方式。

通道的底层通信资源包含SQ与CQ：添加任务时，任务描述（WQE，Work Queue Element，工作队列元素）记录一次任务的对端地址、本地地址与长度等信息，先组装在WQE暂存缓冲中再写入SQ；任务完成后生成完成记录（CQE）写入CQ。任务提交容量即SQ深度（sqDepth），完成记录容量即CQ深度（cqDepth），均由Host侧创建通道资源时设置为2的次幂。单个任务的WQEBB（WQE Basic Block，WQE基本块，即SQ中64字节的基本存储单元）占用：`write_nbi`、`write_value_nbi`、`read_nbi`与`read_reduce_nbi`各占1个WQEBB，`write_with_notify_nbi`占2个WQEBB。

写接口默认入队即发布（`do_commit`模板参数为`true`）；批量提交时将`do_commit`设为`false`连续入队多笔任务，最后调用[ring_doorbell](./ring_doorbell.md)一次性发布。读接口的发布方式与之相同。

典型使用流程如下：

1. 构造[asccomm_peer](./asccomm_peer.md)解析对端元数据，构造`urma_jetty`绑定工作队列（同一通道列表与同一`channel_idx`）。
2. 调用[set_wqe_buff](./set_wqe_buff.md)绑定WQE暂存缓冲和同步事件ID。
3. 通过读/写接口异步提交任务（默认立即发布；批量提交时`do_commit`为`false`入队、[ring_doorbell](./ring_doorbell.md)发布）。
4. 调用[drain](./drain.md)阻塞等待全部任务完成。

## 函数原型

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm_work_queue;

template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
using urma_jetty = asccomm_work_queue<comm_protocol>;
```

构造函数：

```cpp
__aicore__ inline asccomm_work_queue(
    __ubuf__ work_queue* wq_buff, GM_ADDR channels, uint32_t channel_idx);
```

缓冲区管理接口见[get_wq_buff](./get_wq_buff.md)、[set_wq_buff](./set_wq_buff.md)、[get_wqe_buff](./get_wqe_buff.md)、[set_wqe_buff](./set_wqe_buff.md)。

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `comm_protocol` | 通信协议类型，当前仅支持UB_CTP协议，默认值为`COMM_PROTOCOL_UB_CTP`，选定协议即确定对应通信路径。完整枚举定义见[CommProtocol](../asccomm/CommProtocol.md)。 |

**表2** 接口参数说明（构造函数）

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `wq_buff` | 输出 | 工作队列描述符`asccomm_work_queue_info`在UB中的地址，按描述符类型大小分配，各成员由构造函数填充，用户无需初始化字段内容。 |
| `channels` | 输入 | Host下发的设备侧通道列表基址，表项为uint64通道句柄数组，需在通道建立完成后使用。 |
| `channel_idx` | 输入 | 通道在通道列表中的下标，需与[asccomm_peer](./asccomm_peer.md)构造时使用的下标一致。 |

## 返回值说明

任务提交类接口（`write_nbi`、`write_value_nbi`、`write_with_notify_nbi`）成功返回`0`，入队前回收遇到错误CQE时返回`-1`；[drain](./drain.md)在完成记录错误时返回`-1`，轮询超时触发Trap。`ring_doorbell`无返回值。各接口的具体返回值见对应API文档。

## 约束说明

- 当前仅支持UB_CTP协议。
- 调用前通道资源需已完成初始化（通道建立完成、通道列表下发完成），违反时调试模式下触发Trap。
- `asccomm_peer`与`urma_jetty`需使用同一通道列表`channels`与同一`channel_idx`构造配对。
- 用户缓冲区大小：对端描述符48字节、工作队列描述符按类型大小分配、WQE暂存缓冲不小于128字节，均在UB中由用户分配。

各接口的工作区要求、任务占用与发布方式等细节约束见对应API文档，如[write_nbi](./write_nbi.md)、[drain](./drain.md)。

### SQ/CQ游标交接

工作队列初始化时从GM载入SQ/CQ游标。以下接口读取UB描述符。与SIMT共享描述符时，SIMD须在V→S同步后读取SIMT更新的游标。

| 队列 | 生产者索引（PI） | 消费者索引（CI） | 总容量 | 单位 |
| --- | --- | --- | --- | --- |
| SQ | [get_sq_pi](./get_sq_pi.md) | [get_sq_ci](./get_sq_ci.md) | [get_sq_depth](./get_sq_depth.md) | WQEBB |
| CQ | [get_cq_pi](./get_cq_pi.md) | [get_cq_ci](./get_cq_ci.md) | [get_cq_depth](./get_cq_depth.md) | CQE |

在途量不超过队列深度时，按32位无符号数计算剩余容量`depth - (PI - CI)`。[指定位置写](./simt_write_nbi.md#指定sq位置写的游标与容量)在发布时推进PI。规划下一批时，须另行扣除已分配但尚未发布的WQEBB及其预期CQE。

每个队列由一个消费者回收CQE。SIMD回收时更新UB中的SQ CI和CQ CI，并通过 `WriteGmBypassDCache` 写回GM。跨核移交队列时，接收核在收到交接通知后初始化本核的工作队列描述符，从GM载入最新游标。

## 调用示例

urma_jetty接口的调用示例如下，分Host侧与Kernel侧两部分。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[01_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/01_asccomm_work_queue_urma/README.md)。

Host侧建链为每个peer获取通道句柄后（参见[`HcclChannelAcquire`](https://gitcode.com/cann/hcomm/blob/master/docs/zh/api_ref/comm_opdev/control_plane_api/comms_domain_resource_mgmt/HcclChannelAcquire.md)），将句柄按peer组装为`channels`并拷入Global Memory，基址经kernel入参下发。

Kernel侧通过入参拿到`channels`基址与对端`channel_idx`，解析对端元数据并提交写任务：

```cpp
// CQE轮询超时周期数，超时后触发Trap
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using peer_info = asc::urma_jetty<>::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = asc::urma_jetty<>::work_queue;

extern "C" __vector__ __global__ __aicore__ void work_queue_write_kernel(
    GM_ADDR channels, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer, uint32_t wqe_event_id)
{
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按类型大小分配、WQE暂存缓冲128字节
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    __ubuf__ uint8_t wqe_buf[128];

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channels, channel_idx);
    asc::urma_jetty<> jetty(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), channels, channel_idx);
    // 调用方为本队列预留有效事件号，供PIPE_S与PIPE_MTE3双向同步；不得与未完成的事件复用。
    jetty.set_wqe_buff(wqe_buf, static_cast<event_t>(wqe_event_id));

    // 本端local_buffer数据写入远端remote_buffer
    jetty.write_nbi(peer, remote_buffer, local_buffer, BYTES);

    // 阻塞等待写任务完成
    jetty.drain<TIMEOUT_CYCLES>();
}
```
