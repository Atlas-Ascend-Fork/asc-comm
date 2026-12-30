# asc-comm通信API列表

asc-comm提供了一套层次化的通信API体系，面向AIV、AI CPU+TS、CCU三类通信引擎开放数据面编程接口，开发者可根据业务场景、组网条件与性能目标灵活选择开发接口。

API自顶向下分为面向Rank编程和面向Channel编程两个编程层次。面向Rank编程以通信实体（Rank）为核心通信对象，提供AIN单边通信与MC²集合通信两类编程入口；面向Channel编程以通信通道（Channel）为核心通信对象，进一步分为统一语义的编程接口（CommRW）与底层开放接口（urma_jetty、CCU）。其中，底层开放接口将队列、资源与执行流程的控制权开放给用户，是灵活性最高的编程层次。

## API分类总览

下表展示了asc-comm通信API的总体分类，帮助开发者根据通信引擎和编程层次快速定位所需API。

**表1** asc-comm通信API分类

| API一级分类 | API二级分类 | 分类说明 |
| --- | --- | --- |
| [AIV](./aicore/README.md) | [AIN](./aicore/ain/README.md) | 面向Rank编程。基于对称窗口（Symmetric Window）与通信组（Team）的单边通信API，根据对端的Rank ID自动解析通信通道与通信内存地址，提供远端读/写、本端同步、点对点同步与屏障同步能力，当前仅支持AIV引擎直驱URMA。 |
| [AIV](./aicore/README.md) | [CommRW](./aicore/asccomm/README.md) | 统一语义的编程接口，面向Channel编程。AIV侧点对点通信原语，提供C++接口，覆盖远端读写、多SGE离散读写、远端归约写、原子操作、通知同步、批量提交。 |
| [AIV](./aicore/README.md) | [urma_jetty](./aicore/asccomm_work_queue/README.md) | 底层开放接口，面向Channel编程。直接向工作队列构造并提交WQE通信任务，将队列、提交与完成时机的控制权开放给用户，面向自定义高性能通信算子的深度定制场景，支持读写、立即数写、带通知写、SIMD读归约和SIMT原子加。 |
| [AI CPU+TS](./aicpu_ts/README.md) | [CommRW](./aicpu_ts/asccomm/README.md) | 统一语义的编程接口，面向Channel编程。AI CPU+TS侧点对点通信原语，提供C语言接口，覆盖本地/远端读写与归约、通知同步、屏障和批量传输。 |
| [CCU](./ccu/README.md) | [CCU](./ccu/README.md) | 底层开放接口，面向Channel编程。提供变量、事件、Buffer等资源抽象与数据搬运、归约、同步、流程控制原语，数据面通信逻辑经编译后由CCU硬件执行。 |

说明：MC²集合通信API采用代理模式，不归属单一通信引擎：由AI Core Kernel作为Client提交通信任务，由AI CPU+TS或CCU作为Server推进通信。属于面向Rank编程，提供AllGather、AllReduce、ReduceScatter、AlltoAll、AlltoAllV等集合通信API。详见[HCCL通信类（MC²）](https://gitcode.com/cann/asc-devkit/blob/9.3.0/docs/zh/api/SIMD-API/adv_api/HCCL_communication/HCCL_communication.md)。

## 调用接口依赖的头文件说明

安装软件包后，编译、运行应用程序时才能引用到asc-comm接口的头文件。您可以根据实际使用的asc-comm接口来include依赖的文件，各头文件按通信引擎分列如下。

**表2** AIV通信引擎头文件列表

| 编程层次 | 头文件 | 说明 |
| --- | --- | --- |
| 面向Rank编程 | aicore/ain/ain.h | 提供AI Core侧AIN对外接口。 |
| 面向Channel编程 | aicore/asccomm/asccomm.h | 提供AI Core侧CommRW的SIMD对外接口。 |
| 面向Channel编程 | aicore/asccomm/asccomm_simt.h | 提供AI Core侧CommRW的SIMT对外接口。 |
| 面向Channel编程 | aicore/asccomm/asccomm_host.h | 提供CommRW的Host侧多通道资源管理对外接口。 |
| 面向Channel编程 | aicore/asccomm_work_queue/asccomm_work_queue.h | 提供AI Core侧urma_jetty的SIMD编程对外接口。 |
| 面向Channel编程 | aicore/asccomm_work_queue/asccomm_work_queue_simt.h | 提供AI Core侧urma_jetty的SIMT编程对外接口。 |

**表3** AI CPU+TS通信引擎头文件列表

| 编程层次 | 头文件 | 说明 |
| --- | --- | --- |
| 面向Channel编程 | aicpu_ts/asccomm/asccomm_primitives.h | 提供AI CPU+TS CommRW对外接口。 |
| 面向Channel编程 | cpu_ts/asccomm_cpu_primitives.h | 提供AI CPU+TS CommRW的Host CPU侧Notify同步对外接口；接口实现在libasccomm_cpu.so中，调用方需要在链接阶段链接该动态库。 |

**表4** CCU通信引擎头文件列表

| 编程层次 | 头文件 | 说明 |
| --- | --- | --- |
| 面向Channel编程 | ccu/ccu_api/asc_ccu.h | 提供CCU对外接口，数据面接口与类型定义均包含于其中。 |
