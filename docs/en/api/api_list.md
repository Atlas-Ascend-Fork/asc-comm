# asc-comm Communication API List

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T08:53:32.906Z pushedAt=2026-12-23T09:31:20.252Z nl=2 -->

asc-comm provides a hierarchical communication API system. It opens data plane programming APIs for three communication engines: AIV, AI CPU+TS, and CCU. Developers can flexibly select development APIs according to business scenarios, networking conditions, and performance goals.

The APIs are divided top-down into two programming levels: Rank-oriented programming and Channel-oriented programming. Rank-oriented programming uses the communication entity (Rank) as the core communication object and provides two programming entry points: AIN one-sided communication and MC² collective communication. Channel-oriented programming uses the communication channel (Channel) as the core communication object and is further divided into programming APIs with unified semantics (CommRW) and underlying open APIs (urma_jetty and CCU). Among these, the underlying open APIs open the control of queues, resources, and execution processes to users, making them the most flexible programming level.

## API Classification Overview

The following table shows the overall classification of asc-comm communication APIs. It helps developers quickly locate the required APIs according to the communication engine and programming level.

**Table 1** asc-comm communication API classification

| API Level-1 Classification | API Level-2 Classification | Classification Description |
| --- | --- | --- |
| [AIV](./aicore/README.md) | [AIN](./aicore/ain/README.md) | Rank-oriented programming. One-sided communication APIs based on Symmetric Window and Team. The communication channel and communication memory address are automatically resolved according to the peer Rank ID. Provides remote read/write, local synchronization, point-to-point synchronization, and barrier synchronization capabilities. Currently supports only the AIV engine directly driving URMA. |
| [AIV](./aicore/README.md) | [CommRW](./aicore/asccomm/README.md) | Programming API with unified semantics, Channel-oriented programming. Point-to-point communication primitives on the AIV side. Provides C++ APIs covering remote read/write, multi-SGE scattered read/write, remote reduction write, atomic operations, notification synchronization, and batch submission. |
| [AIV](./aicore/README.md) | [urma_jetty](./aicore/asccomm_work_queue/README.md) | Underlying open API, Channel-oriented programming. Directly constructs and submits WQE communication tasks to the work queue. Opens the control of queue, submission, and completion timing to users. Targets deep customization scenarios of custom high-performance communication operators. Currently supports remote write, value inline write, and write with notification tasks. |
| [AI CPU+TS](./aicpu_ts/README.md) | [CommRW](./aicpu_ts/asccomm/README.md) | Programming API with unified semantics, Channel-oriented programming. Point-to-point communication primitives on the AI CPU+TS side. Provides C language APIs covering local/remote read/write and reduction, notification synchronization, barrier, and batch transfer. |
| [CCU](./ccu/README.md) | [CCU](./ccu/README.md) | Underlying open API, Channel-oriented programming. Provides resource abstractions such as variables, events, and buffers, as well as data movement, reduction, synchronization, and process control primitives. The data plane communication logic is executed by the CCU hardware after compilation. |

Note: The MC² collective communication API adopts a proxy mode and does not belong to a single communication engine. The AI Core Kernel acts as the Client to submit communication tasks, while AI CPU+TS or CCU acts as the Server to advance communication. It belongs to Rank-oriented programming and provides collective communication APIs such as AllGather, AllReduce, ReduceScatter, AlltoAll, and AlltoAllV. For details, see [HCCL Communication Class (MC²)<a name="sub_menu"></a>](https://gitcode.com/cann/asc-devkit/blob/9.3.0/docs/en/api/SIMD-API/adv_api/HCCL_communication/HCCL_communication.md).

## Header Files Required for Calling APIs

After the software package is installed, the header files of the asc-comm APIs can be referenced when compiling and running applications. You can include the dependent files according to the asc-comm APIs actually used. The header files are listed by communication engine as follows.

**Table 2** AIV communication engine header file list

| Programming Level | Header File | Description |
| --- | --- | --- |
| Rank-oriented programming | aicore/ain/ain.h | Provides the AIN external API on the AI Core side. |
| Channel-oriented programming | aicore/asccomm/asccomm.h | Provides the CommRW external API on the AI Core side. |
| Channel-oriented programming | aicore/asccomm/asccomm_host.h | Provides the Host-side multi-channel resource management external API of CommRW. |
| Channel-oriented programming | aicore/asccomm_work_queue/asccomm_work_queue.h | Provides the SIMD programming external API of urma_jetty on the AI Core side. |
| Channel-oriented programming | aicore/asccomm_work_queue/asccomm_work_queue_simt.h | Provides the SIMT programming external API of urma_jetty on the AI Core side. |

**Table 3** AI CPU+TS communication engine header file list

| Programming Level | Header File | Description |
| --- | --- | --- |
| Channel-oriented programming | aicpu_ts/asccomm/asccomm_primitives.h | Provides the AI CPU+TS CommRW external API. |

**Table 4** CCU communication engine header file list

| Programming Level | Header File | Description |
| --- | --- | --- |
| Channel-oriented programming | ccu/ccu_api/asc_ccu.h | Provides the CCU external API. The data plane APIs and type definitions are all contained in it. |
