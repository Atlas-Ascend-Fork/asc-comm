# asccomm_work_queue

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

头文件路径：`"asccomm_work_queue/asccomm_work_queue_simt.h"`。

`asc::simt::asccomm_work_queue`是SIMD（Single Instruction Multiple Data，单指令多数据）路径`asc::asccomm_work_queue`在SIMT（Single Instruction Multiple Threads，单指令多线程）执行空间的对应接口模板，提供写入、读取和原子加等点对点通信接口，适用于LocalTensor和pipe同步原语不可用的SIMT Kernel侧代码。接口通过协同线程组（Group）参数协作提交：默认情况下调用即发布（`do_commit`为`true`），`do_commit`为`false`时任务驻留在SQ中，由[ring_doorbell](./simt_ring_doorbell.md)统一发布。

`asc::simt::asccomm_work_queue`与SIMD路径描述同一组硬件SQ（Send Queue，发送队列）与CQ（Completion Queue，完成队列），通过UB（Unified Buffer，统一缓冲区）中的描述符交换元数据。本类支持连续写和多SGE写[write_nbi](./simt_write_nbi.md)、[read_nbi](./simt_read_nbi.md)和[atomic_faa_nbi](./simt_atomic_faa_nbi.md)。

典型使用流程如下：

1. 构造[asccomm_peer](./simt_asccomm_peer.md)解析对端元数据，构造`asccomm_work_queue`绑定工作队列（同一通道列表与同一`channel_idx`）。
2. 通过对应接口提交请求（默认立即发布；批量提交时`do_commit`为`false`入队、[ring_doorbell](./simt_ring_doorbell.md)发布）。
3. 调用[drain](./simt_drain.md)等待已发布的预期完成项，结果广播给组内全部线程。

## 函数原型

```cpp
template <asc::CommProtocol comm_protocol = asc::COMM_PROTOCOL_UB_CTP>
class asccomm_work_queue;
```

构造函数：

```cpp
__simt_callee__ __forceinline__ asccomm_work_queue(
    __ubuf__ work_queue* wq_buff, __ubuf__ uint8_t* wqe_buff, GM_ADDR channels, uint32_t channel_idx);
```

## 参数说明

**表1** 模板参数说明

| 参数名 | 描述 |
| --- | --- |
| `comm_protocol` | 通信协议类型，当前仅支持`COMM_PROTOCOL_UB_CTP`，默认值为`COMM_PROTOCOL_UB_CTP`，选定协议即确定对应通信路径。完整枚举定义见[CommProtocol](../asccomm/CommProtocol.md)。 |

**表2** 接口参数说明（构造函数）

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| `wq_buff` | 输出 | 工作队列描述符`asccomm_work_queue_info`在UB中的地址，大小为sizeof(work_queue_info)，各成员由构造函数填充，用户无需初始化字段内容。 |
| `wqe_buff` | 输出 | SIMT批次状态在UB中的地址，按batch_state的类型大小和对齐要求分配。 |
| `channels` | 输入 | Host下发的设备侧通道列表（channel_list）基址，表项为uint64通道句柄数组，需在通道建立完成后使用。 |
| `channel_idx` | 输入 | 通道在通道列表中的下标，需与[asccomm_peer](./simt_asccomm_peer.md)构造时使用的下标一致。 |

## WQE配置与完成语义

自动预留接口通过最后一个模板参数`config`配置WQE。连续写、多SGE写、带通知写、READ和FAA默认使用`ASCCOMM_DEFAULT_WQE_CFG`（`inline_en=0`）。立即数写默认使用`ASCCOMM_SIMT_INLINE_CFG`（`inline_en=1`）。两种默认配置均关闭显式CQE和自动轮询。旧配置的`inlineEn`与`inline_en`等价，缺少`auto_poll_cq`字段时按0处理。

| 提交方式 | 完成项（CQE） |
| --- | --- |
| 延迟提交的非尾请求 | `cqe=1`请求一个CQE，`cqe=0`不请求。 |
| 延迟批次的最后一条请求 | 发布时强制请求一个CQE。若已设置`cqe=1`，只计一次。 |
| 立即提交 | 当前请求作为尾项，即使`cqe=0`也请求一个CQE。 |

收尾时设置`fence=1`、`cqe=1`和`odr`的第2位，保留`odr`的低两位。发布追加的两个NOP不请求CQE。指定SQ位置写由调用方管理完成计数，详见[write_nbi](./simt_write_nbi.md)。

`auto_poll_cq=1`仅允许与`do_commit=true`组合，接口在发布后等待队列上所有预期CQE，包括更早的请求。轮询失败时返回`-1`，请求已发布，不能据此直接重发。特别是重发FAA可能导致重复累加。

## 返回值说明

任务提交类接口（`write_nbi`、`write_value_nbi`、`write_with_notify_nbi`、`read_nbi`、`atomic_faa_nbi`）正常场景下返回`0`；参数或队列状态不满足要求时返回`-1`（如`num_bytes`超范围、发送队列空间预留失败、`do_commit`为`true`时协同线程组规模不在16至32线程范围内），描述符或通道上下文无效时调试模式下触发Trap；[drain](./simt_drain.md)在完成记录错误或轮询超时时返回`-1`。`ring_doorbell`无返回值。各接口的具体返回值见对应API文档。

## 约束说明

- Host创建通道时，SQ与CQ深度均须为2的次幂。

**协议约束**

- 当前仅支持`COMM_PROTOCOL_UB_CTP`协议。

**通用约束**

- 调用前通道资源需已完成初始化（通道建立完成、通道列表下发完成），违反时调试模式下触发Trap。
- `asccomm_peer`与`asccomm_work_queue`需使用同一通道列表`channels`与同一`channel_idx`构造配对。
- 用户缓冲区大小：对端描述符48字节、工作队列描述符按类型大小分配、批次状态按sizeof(batch_state)分配并按alignof(batch_state)对齐，均在UB中由用户分配。
- `do_commit`为`true`时协同线程组规模须为16至32线程，超出范围时接口返回`-1`；`do_commit`为`false`的批量提交由[ring_doorbell](./simt_ring_doorbell.md)统一发布。

各接口的任务占用、协同要求等细节约束见对应API文档，如[simt_write_nbi](./simt_write_nbi.md)、[simt_drain](./simt_drain.md)。

SIMD初始化队列后，SIMT可用双参数构造函数`asccomm_work_queue(wq_buff, batch_buf)`绑定已有描述符。`wq_buff`取自SIMD的`get_wq_buff()`。`batch_buf`在首次绑定前清零，与SIMD的WQE暂存区分别分配。所有使用者须在SIMD初始化完成后访问描述符。

## 调用示例

asccomm_work_queue接口的调用示例如下，分Host侧与Kernel侧两部分。为聚焦调用流程，示例省略返回值检查与错误处理，完整样例参见[02_simt_asccomm_work_queue_urma](../../../../../examples/aicore/asccomm_work_queue/02_simt_asccomm_work_queue_urma/README.md)。

Host侧建链为每个peer获取通道句柄后（参见[`HcclChannelAcquire`](https://gitcode.com/cann/hcomm/blob/master/docs/zh/api_ref/comm_opdev/control_plane_api/comms_domain_resource_mgmt/HcclChannelAcquire.md)），将句柄按peer组装为`channels`并拷入Global Memory，基址经kernel入参下发。

```cpp
// Host侧：建链获取的各peer通道句柄组装为channel_list，表项下标即kernel侧使用的channel_idx
// channels[i]为第i个peer建链获取的通道句柄
std::vector<uint64_t> channel_list_host(channels.size(), 0U);
for (size_t idx = 0U; idx < channels.size(); ++idx) {
    channel_list_host[idx] = static_cast<uint64_t>(channels[idx]);
}
// channel_list拷入Global Memory，基址经kernel入参下发
void* dev_channel_list = nullptr;
aclrtMalloc(&dev_channel_list, channels.size() * sizeof(uint64_t), ACL_MEM_MALLOC_HUGE_ONLY);
aclrtMemcpy(dev_channel_list, channels.size() * sizeof(uint64_t),
    channel_list_host.data(), channels.size() * sizeof(uint64_t), ACL_MEMCPY_HOST_TO_DEVICE);
```

Kernel侧通过入参拿到channel_list基址与对端channel_idx，解析对端元数据并提交写任务：

```cpp
// 每个CQE的最大轮询重试次数
constexpr int64_t TIMEOUT_CYCLES = 1000000;
// 单次写入的数据长度，单位：字节
constexpr uint64_t BYTES = 256;

using work_queue = asc::simt::asccomm_work_queue<asc::COMM_PROTOCOL_UB_CTP>;
using peer_info = work_queue::peer_info;
using peer_entity = peer_info::peer_entity;
using work_queue_info = work_queue::work_queue;

__simt_vf__ __launch_bounds__(1024) inline void simt_work_queue_write_vf(
    GM_ADDR channel_list, uint32_t channel_idx, GM_ADDR local_buffer, GM_ADDR remote_buffer)
{
    // warp级协同线程组
    const asc::simt::asccomm_coop_warp warp{};
    // 用户分配的UB缓冲：对端描述符48字节、工作队列描述符按类型大小分配、独立的SIMT批次状态
    __ubuf__ uint8_t peer_buf[sizeof(peer_entity)];
    __ubuf__ uint8_t wq_buf[sizeof(work_queue_info)];
    alignas(work_queue::batch_state) __ubuf__ uint8_t batch_buf[sizeof(work_queue::batch_state)]{};

    // 解析对端元数据并绑定工作队列，二者使用同一通道列表与同一channel_idx
    const peer_info peer(reinterpret_cast<__ubuf__ peer_entity*>(peer_buf), channel_list, channel_idx);
    work_queue queue(reinterpret_cast<__ubuf__ work_queue_info*>(wq_buf), batch_buf, channel_list, channel_idx);
    warp.sync();

    // 本端local_buffer数据写入远端remote_buffer
    queue.write_nbi(warp, peer, remote_buffer, local_buffer, BYTES);

    // 阻塞等待写任务完成，结果广播给warp内全部线程
    queue.drain<TIMEOUT_CYCLES>(warp);
}
```
