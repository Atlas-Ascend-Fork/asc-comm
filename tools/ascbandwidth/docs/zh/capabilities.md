# 通信能力矩阵

选择测试路径时先确定谁发起操作，再确定用哪层接口、如何编程、通过什么协议访问对端。例如，AI Core 上的 SIMT 可以直接读写映射内存，也可以通过 Channel 批量提交请求，或操作 Work Queue。三者的资源、请求数和完成条件都不同。

![通信引擎、接口、编程模型和协议之间的关系](../figures/capabilities.drawio.svg)

[可编辑图源（draw.io）](../figures/capabilities.drawio.svg) · [架构与测量方法](design.md)

实线表示工具已有实现，虚线表示候选方向。图中也标出了非 AI Core 引擎的调用方式和本地访问范围，只有下表列出的值可用作相应筛选参数。

| 维度 | 参数 | 取值及含义 |
|---|---|---|
| 通信引擎 | `--engine` | `runtime`、`aicore`、`aicpu_ts`、`ccu` 决定执行主体 |
| 接口层次 | `--api` | AI Core 的 `direct` 直接访存、`channel` 通道接口、`wq` 工作队列接口 |
| 编程模型 | `--prog-mode` | AI Core 的 `simd` 或 `simt`，内部用 `ProgrammingModel` 表示 |
| 数据搬移方式 | `--transport` | Direct 的 `load_store`、`mte` 或 AICPU_TS 的 `sdma`、`udma` |
| 通信协议 | `--protocol` | `ub_mem` 映射对端内存，`ub_ctp` 通过通信资源访问对端 |
| 请求提交 | `--mode` | `immediate` 立即发布、`deferred` 延迟发布、`batch` 批处理 |
| 线程协作 | `--coop` | `thread`、`warp`、`group` 标识 SIMT 请求的协作范围 |

## 路径与场景

“支持”表示源码有对应实现和用例。“否”表示当前工具未覆盖该组合。表中 “—” 表示该维度不适用。设备能否运行还取决于构建选项、CANN 版本、链路、内存注册和可用队列。`--plan` 只做离线规划。

| 引擎 | API | 编程模型 | Host ↔ NPU | NPU 本地 | UB_MEM 跨卡 | UB_CTP 跨卡 | RoCE 跨卡 |
|---|---|---|---|---|---|---|---|
| runtime | — | — | 支持 | 复制 | 否 | 否 | 否 |
| aicore | direct | simd | 否 | MTE 复制、读 | MTE 读写 | 否 | 否 |
| aicore | direct | simt | 否 | Load/Store 复制、读、写 | Load/Store 读写、依赖读 | 否 | 否 |
| aicore | channel | simd | 否 | 否 | 否 | 读写、通知应答 | 否 |
| aicore | channel | simt | 否 | 否 | 否 | 批量读写 | 否 |
| aicore | wq | simd | 否 | 否 | 否 | 读写 | 否 |
| aicore | wq | simt | 否 | 否 | 否 | 读写，协作方式见下表 | 否 |
| aicpu_ts | — | — | 否 | SDMA 复制 | 否 | UDMA 读写 | 否 |
| ccu | — | — | 否 | 否 | 否 | 单 die 双卡读写 | 否 |

- **本地和 Host 路径**没有远端协议。H2D、D2H 说明数据方向。SDMA、UDMA 说明搬移方式。CCU 直调也无需指定 AI Core 的 `--api direct`。
- **两卡读写**支持单向和双向。多卡扇入、扇出用例覆盖 Direct SIMT 和 Channel SIMD。`channel_scaling` 在 Channel SIMD 上比较每个对端的通道数。两卡支持不能直接推断为支持多卡或多通道。
- **[AICPU_TS](aicpu_ts.md)** 是默认开启的基础引擎。离线版可列举和规划用例，设备版编译并运行后端。该引擎依赖 HCOMM 私有接口，设备侧加载、版本和队列检查均须通过。
- **候选扩展**包括通过 Channel 接入 RoCE，以及通过 AIN 后端测试对称窗口的 Put/Get。两者尚无可选路径，暂不接受相应命令行值。

## 通信请求提交与线程协作方式

以下各行描述已注册的请求变体。用例会进一步限制变体，例如 `notify_ack` 只测通知应答。立即发布只表示发起发布动作，完成仍需另行确认。

| 路径 | 协作方式 | immediate | deferred | batch | 每片请求数 | 完成条件 |
|---|---|---|---|---|---|---|
| Channel SIMD | — | 读写 | 读写 | 读写 | 1 | 按配置 drain |
| Channel SIMT | group | 否 | 否 | 读写 | 32 | 整组提交，一条 lane 执行 drain |
| WQ SIMD | — | 读写 | 读写 | 否 | 1 | 发布 WQE，等待 CQE |
| WQ SIMT | thread | 否 | 仅写 | 否 | 1 | 单线程构造，warp 协作发布并等待完成 |
| WQ SIMT | warp | 读写 | 读写 | 否 | 1 | 单个 warp 协作发起和等待 |
| WQ SIMT | group | 否 | 仅写 | 否 | 4 | 四个 warp 各负责一段，整组等待 |
| AICPU_TS | — | 复制、读写 | 否 | 复制、读写 | 1 | RTSQ 完成，UDMA 还需 drain |

**Direct、Channel 与 Work Queue 如何区分？** Direct 对 GM 地址执行 Load/Store 或 MTE 搬移。Channel 借助通信句柄提交请求，由接口管理批次。Work Queue 走更低层的队列接口，显式操作工作队列项（WQE）并检查完成队列项（CQE）。即使底层都涉及 Jetty 资源，Channel 和 Work Queue 也有各自的调用路径。`--prog-mode simt` 只约束编程模型，需再用 `--api` 区分三条路径。

**批量提交和完成通知是两件事。** `--cqe` 按计划的完成通知策略筛选，`auto` 保留用例配置。下表中的 `every` 表示每个请求都产生 CQE，`tail` 表示使用组尾完成通知。一次 drain 可以等待多个 CQE。

| 路径 | immediate | deferred | batch |
|---|---|---|---|
| Channel SIMD | every 或 tail | tail | tail |
| Channel SIMT | — | — | every |
| WQ SIMD | every | every | — |
| WQ SIMT | every | tail | — |

**Work Queue 的 SIMT 读有构建条件。** 构建时需要探测到 SDK 的 SIMT `read_nbi` 接口。缺少该接口时，即使同一路径的写入可用，读也不可用。

**请求数为什么不同？** Channel SIMT 和 WQ SIMT 当前每个对端只用一个通道。Channel SIMT 的 32 条 lane 各生成一条请求，深度固定为 32。WQ SIMT 的 thread 和 warp 每片各产生一条请求，group 由四个 warp 合作，每片四条请求。例如 1 MiB 负载只分一片时，这三种请求数对应的有效载荷都是 1 MiB。比较请求速率时应同时查看分片大小、协作方式和每片请求数。

## 规划阶段的约束

| 适用路径 | 静态检查 |
|---|---|
| Direct SIMT | 负载为 4 B 的倍数。依赖读只用一个 block，工作集大于 128 B，且为 8 B 的倍数 |
| Direct MTE | tile 为 32 B 的倍数，负载为 `32 × blocks` B 的倍数 |
| Channel SIMD | 多通道时每通道至少分到 1 B。ACK 要求单通道、深度 1，且请求不分片 |
| Channel SIMD、WQ SIMD | 队列深度上限为 1024，实际可用容量还需运行时检查 |
| Channel SIMT | 深度固定为 32。每片（含末片）至少 64 B，每条 lane 至少 2 B |
| WQ SIMT | thread 和 warp 深度为 1～1024，实际可用值受 SQ/CQ 容量限制。group 深度固定为 4。每片（含末片）每个请求至少 1 B |
| AICPU_TS | 立即提交深度为 1，批处理深度不超过 1000，受实际 RTSQ 和 JFS 容量约束 |
| CCU | 单片小于 256 MiB |

多 block 仅适用于 Direct，多通道仅适用于 Channel SIMD。静态检查只排除明确不合法的配置。通过检查之后，设备仍需为每个对端提供足够的独立资源。

## 对比测试用例与分析要点

| 对比维度 | 用例名称 | 结果分析要点 |
|---|---|---|
| 通信请求发起端 | `same_direction` | 保持数据源端和目的端不变，比较源端发起写操作与目的端发起读操作的带宽 |
| 映射访存与通道访问 | `access_paths` | 区分通信协议、数据搬移方式和完成机制的差异 |
| UB_CTP 协议下的执行路径 | `engine_comparison` | 比较各引擎的带宽时，核对接口层次、编程模型和请求提交方式 |
| Channel 与 Work Queue 接口 | `api_comparison` | 按编程模型分组，核对每个数据分片的请求数 |
| 同一接口下的 SIMD 与 SIMT 编程模型 | `pm_comparison` | 在有效载荷相同的条件下，区分请求粒度和批次大小的差异 |
| Work Queue 的线程协作方式 | `wq_cooperation` | 在延迟发布的写操作中，比较 `thread`、`warp` 和 `group` 三种协作方式 |

### 执行计划示例

以下命令分别生成 Channel SIMT 批量写、Work Queue 四个 warp 协作写和 SIMD 与 SIMT 编程模型对比的双卡执行计划。

```bash
./build/ascbandwidth --plan --devices 0,1 -t d2d_write_channel_simt
./build/ascbandwidth --plan --devices 0,1 -t wq_cooperation --coop group
./build/ascbandwidth --plan --devices 0,1 -t pm_comparison
```

多个筛选条件取交集。若没有匹配的执行路径，工具不会自动切换后端。例如，`--api direct --protocol ub_ctp` 不匹配任何路径，`--api wq --prog-mode simt --coop thread` 仅支持写操作。
