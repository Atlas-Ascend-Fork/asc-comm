---
okftype: concept
description: "Ascend 950PR、Ascend 950DT 与 UnionS 的芯片约束，覆盖 Doorbell、传输上限、并发、内存注册与资源规格。"
tag:
  - roles: [communication]
dependencies: []
version: ">=9.2.0"
status: draft
aliases:
  - 芯片约束
  - Doorbell
  - 128B
  - UMMU
---
# Ascend 950 系列芯片约束

本文档用于说明 Ascend 950PR、Ascend 950DT、UnionS 三款芯片的芯片约束，用于支撑计算产品线、华为云基于芯片约束进行相关特性开发。

本文是事实来源文档，不是编程指南；条目按主题归类，原文中的数值与故障现象保持不变。

## Doorbell 写入

### 64 位完整写入

URMA 的 Doorbell 为 64bit，只接受完整的 64bit 写入，不支持 Mask 模式。

### 128B 写粒度与虚拟地址限制

Aicore 从 MTE3（包含 Fixpipe）、MainScalar、Simt 写数据最小颗粒度为 128B。若数据不满足 128B 时，通过 Mask 掩掉不需要的位；故无法支持写 URMA 的 Doorbell 映射的虚拟地址（Vaddr）。

#### 影响说明

若使用 MTE3（包含 Fixpipe）、MainScalar、Simt 写 Doorbell 映射的虚拟地址（Vaddr），单核超时挂死。

建议：通过 `st_dev` 指令写 Doorbell 映射的虚拟地址。注意：同 Core 连续 2 次的 `st_dev` 不保序，若要求保序必须插入 `dsb` 指令。

### 多核 Reduce Atomic 读取同步

算子开多核场景，在执行 reduce atomic 写操作后，若紧接着需要读取该 atomic 地址中的数据，必须插入多核同步指令；否则，由于硬件执行顺序的不确定性，读取结果可能仍为操作前的旧值，导致获取到过期数据。

【约束原因】

考虑性能提升，reduce atomic 请求 allocate/hit L2 时，芯片打开同地址并行窗口，此时同地址 reduce atomic 请求间不进行同地址阻塞，仅存在基本的 hash 冲突处理。在 Protocol Queue 和访问 L2 Cache 时，串行执行 Atomic 运算，但 Comp 可提前返回。因此，在所有核的 atomic 操作未执行完时，如果有核去读取返回值，结果就不能保证。

### 多 NPU Flag 排布

对称内存案例：同时向 n 个 NPU 写一个 flag（n>=128），如果这 n 个 flag 低位 3bit 值相同，耗时会达几个网络 RTT。解决办法是把发往 n 个 NPU 的 flag 错开（推荐 128B），这样就避免了往同一个队列集中的问题。原文附有 flag 原始排布和错开之后的排布示意图。

## 传输与协议

### URMA READ/WRITE 单 WQE 上限

URMA read/write 单 WQE 数据大小 <=256MB（客户可见）。

传输的数据 >=256MB 时，芯片会上报 jfs 的 AE，jfs 的状态将被置为 error，业务需要重建 jetty。

### URMA CTP SEND 单 WQE 上限

URMA CTP send 操作单 WQE 数据量 <=4KB（客户可见）。

传输的数据 >4KB 时，芯片会上报 jfs 的 AE，jfs 的状态将被置为 error，业务需要重建 jetty。

### 多流量并发与 CIR/PIR

同一端口多种流量（UBMEM/CTP/TP/转发流量）并发时流量控制不保证 CIR（Committed Information rate），只保证 PIR（Peak Information rate）。因此，针对要求保证 URMA 流量达到 CIR 的场景避免同一端口多种流量（UBMEM/CTP/TP/转发流量）并发。

同一端口多种流量（UBMEM/CTP/TP/转发流量）并发时芯片无法按照设定比例实现流量发送，比例随机。

### 单 U DIE RCT 并发

使用 URMA 流量在单 U DIE 上并发的 RCT 总数 >12 时，可能出现芯片调度卡住问题，需要复位芯片。

由于 RCT 是 FE 资源，创建 FE 时需限制单 FE 使用的 RCT 个数，同时限制 FE 的总个数，达到 U DIE 上并发 RCT 总数 <=12 的目标。

### 多进程共享 TP 的 RQE 风险

多进程共用 EID 时，进程间使用的 TP 共享时，某一个进程在用户态发送 send 请求太快导致 jfr 的 rqe 不足时，将导致 TP error 时，另一进程也将无法使用该 TP，从而触发跨进程的 DDos 攻击。

### RC 模式多路径与接收确认

RC 模式 jetty 传输时，软件单 WQE 走多路径传输场景需按照目标路径个数创建多 jetty。

远端软件保证传输数据正确收到。

### UB 性能并发

URMA jetty 或者 jfs 并发度 <57 且 RTP 并发度 <=64 才能发挥 UB 最优性能（客户感知）。

### SEND 操作的 RQE 供给

URMA 使用 send 操作时需保证 RQE 充足（客户可见）。

软件根据业务场景提前准备充足的 RQE 或者在 RQE 被硬件消耗完毕之前完成 RQE 补充。

### 直连拥塞控制与 CNP

节点之间直连的 UB 接口（比如 david 与 david 直连，david 与 1650 直连），开启拥塞控制功能后，节点上拥塞打标功能将同步打开，则芯片内部短期 burst 下发大量报文，从而引入打标，导致 CNP 报文较多，然后导致降速。

### CTP 拥塞控制与 Port Group CNA

开启 CTP 拥塞控制功能后，通信目的地不支持使用 port group cna。

#### 影响说明

开启 CTP 拥塞控制功能后，若使用 port group cna 作为通信目的地，则拥塞控制功能失效，无法根据网络拥塞状态进行流量退避。

### 环回功能仅支持 RTP

环回功能只支持使用 RTP，不支持使用 CTP。

#### 影响说明

若使用 CTP 用作环回功能，则 CTP 无法识别环回端口的状态是否是 linkup，有可能将报文送往 link down 或者悬空的 port，导致业务失败。

## Jetty 与 TP 资源

### 单 RTP 的 Jetty/JFS 数量

URMA 单 RTP 绑定的 jetty/jfs 个数 <50；PC16 的 UBG 单 RTP 绑定的 jetty/jfs 个数 <100。

1. 软件规划使用每个 TP 的 jetty/jfs 总数。当软件 jetty/jfs 总数 >50 时，软件使用多个 TP。
2. PC16 的 UBG 或者 SERVER 的 UBOE 情况，参数面每个 TP 包含 2 个 RTP，此时每 TP 绑定的 jetty/jfs 个数 <100。

单 TP 绑定的 jetty/jfs 个数 >=50 时，可能导致 TP 中的 WQE 由于 TP buff 不足而多次重传，从而导致性能下降。严重时重传次数达到 TP 的最大重传次数，将 TP 状态影响为 error。

### 单 RCT 的 Jetty 请求容量

read 和 write 综合使用 min：单 RCT 可接受的 jetty 请求个数 = 50 个。

以 PC16 的 david 为例：

1. H2D 口占 1 个 RCT，所以 H2D 口并发的对端 jetty 个数 max = 50。
2. CLOS-SU 口占 4 个 RCT，所以 CLOS-SU 口并发的 jetty 个数 max = 200。
3. MESH-SU 口占 8 个 RCT，所以 MESH-SU 口并发的 jetty 个数 max = 400。
4. SO 口占 1 个 RCT，所以 SO 口并发的对端 jetty 个数 max = 50。

当 RTT 时间内发往同一个 NPU 的请求个数大于 RCT 的接受能力，接收端无法继续接受新的请求并返回 RNR。如果源端 jetty 是 continue 模式，则可忽略 error cqe 继续下发 wqe；若源端 jetty 是 suspend 模式，则必须重建 jetty。

### 单 Jetty 多目的的问题

1. 单 jetty 多目的时，若 wqe 携带 so/fence 会存在头阻，导致不同目的的 wqe 被堵住，影响带宽。
2. 单 jetty 多目的时，若 wqe 使用 read，则会存在单目的地的 incast 问题，影响带宽。

## 内存管理

### UMMU 页表粒度

为达 URMA 带宽目标和 ub memory 时延目标，需使用 2M 粒度创建 UMMU 页表。

UMMU TLB miss 之后 UMMU 页表翻译耗时达 us 级别，影响 URMA 带宽和 ub mem 时延，因此建议使用 2M 粒度创建 UMMU 页表。

1. UMMU TLB miss 之后硬件每次上总线读写数据增加 1~2us，导致 URMA 带宽下降到芯片出口带宽的约 60%。ub mem 时延增加 1~2us。
2. David 默认已开，无影响。
3. 1650 软件按照 2M 粒度在 UMMU 创建业务。

### Segment 注册与系统内存

URMA Segment 注册内存大小应小于系统可用内存大小，否则可能出现系统 OOM。

urma segment 注册的内存大于系统内存大小时，将全部被 UB 驱动 pin 住，此时系统内存耗尽导致系统 OOM。当 OS 开启 swap，swap 的小块内存都被 pin 占用导致系统进程无内存可用，从而 OS 挂死。

### Segment 注册与注销顺序

urma_register_seg 注册内存之后，不调用 urma_unregister_seg，导致 UMMU 残留页表数据，内存泄露。

urma_unregister_seg 在 VA 释放之后再解除 UB 的内存注册，会导致 VA 对应的 PA 已经被 OS 分配给其他进程使用，但是 UMMU 还残留这页表数据，一旦 UB 触发访问，可能踩内存。

## 资源规格表

| 资源项 | 规格 | 业务感知规格 | 客户是否可见 | 备注 |
| --- | --- | --- | --- | --- |
| TP（RTP 和 UTP） | 8032 / NPU | G 项目 TP 系统配置为：两个 NPU 卡之间创建一个 RTP，包含 1 个 TPG + 2 REQ TPN + 2 RESP TPN；每 rank 预留 8K 个 TPN 资源，其中系统预留 160 个，剩余 8192-160 = 8032 个供业务使用；则每个 NPU 卡最多可以和 8032/4 = 2008 个对端创建 RTP。备注：受限于高安内存约束（256MB），无法扩。 | 可见 | 产品根据不同硬件形态刷新呈现 |
| TPG | 8032 / NPU | NA | 不可见 | |
| ipoverurma UTP | 160 / NPU | NA | 不可见 | |
| CTP | 10240 / NPU | 每个 NPU 卡最多可和 10240 个对端创建 CTP | 可见 | |
| 公知 jetty（包括 jfs 和 jfc） | 1024 / FE | NA | 不可见 | ascend 的公知 jetty 只在 ipoverurma 使用，最多使用 die 上的 eid_num 个公知 jetty |
| CCU jetty（包括 jfs 和 jfc） | 128 / FE | 每 die 可创建的 CCU jetty 个数 | 可见 | |
| hdc jetty（包括 jfs 和 jfc） | 64 / FE | NA | 不可见 | |
| cach_lock_jetty（stars）（包括 jfs 和 jfc） | 4096 / FE | NA | 不可见 | |
| user_ctrl_normal jetty（包括 jfs 和 jfc） | 4096 / FE | 每 udma 设备可创建的 normal jetty 个数 = 4096+2044 + 800（预估可使用的公知 jetty）= 6940 | 可见 | |
| normal jetty/jfs（包括 jfs 和 jfc） | 2044 / FE | 可见 | | |
| JFR | 3964 / FE | 每 udma 设备可创建的 jfr 个数 | 可见 | |
| 芯片 TLB cache | 512 个 | 点对点通信时内存地址范围 <=1GB | 可见 | |
| jetty cache | 56 个 | 高性能编程并发的 jetty 最大个数（TX） | 可见 | |
| TP cache | 64 个 | 高性能编程并发的 TP 最大个数（TX） | 可见 | |
| 接受端请求缓存 cache | SO：每 port 31K 个；SU-CLOS：每 2 port 31K 个；SU-MESH：每 port 31K 个；D2H：每 port 31K 个 | 每 port 可接收的对端请求个数，通过约束对端并发的 jetty 个数实现（RX）：SO 口并发的对端 jetty 个数 max = 50；SU-CLOS 口并发的对端 jetty 个数 max = 200；SU-MESH 口并发的对端 jetty 个数 max = 400；H2D 口并发的对端 jetty 个数 max = 50 | 可见 | |

## PCIe 与 SDMA

PCIe 部分业务场景大压力情况下，芯片间端到端处理时间可能超出 HOST 侧 RC 协商的 PCIe completion timeout 时间。当发生 CPL timeout 错误时，建议根据场景调整扩大 HOST 侧 RC 的 PCIe completion timeout 时长（例如调整到 1~1.5S）。

相比 A2/A3，在 D2D PCIe 互联场景下，SDMA 仅支持将其它卡的数据搬运到本卡（跨片读），不支持将本卡的数据搬运到其它卡（跨片写）。

