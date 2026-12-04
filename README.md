<div align="center">

# asc-comm

简体中文 | [English](./README_en.md)

<h4>面向集群场景，提供高效、灵活、可靠的自定义通信与通算融合算子编程能力</h4>

[![docs](https://img.shields.io/badge/docs-repo-blue.svg?style=flat)](./docs)
[![examples](https://img.shields.io/badge/examples-repo-orange.svg?style=flat)](./examples)
[![license](https://img.shields.io/badge/license-CANN_Open_2.0-lightgrey.svg)](./LICENSE)
[![contributing](https://img.shields.io/badge/CONTRIBUTING-teal)](./CONTRIBUTING.md)

</div>

## 🔥Latest News

- [2026/12] v9.3.0版本关键特性

### 🚀 关键特性

- 开放AI Core侧[urma_jetty](./docs/zh/api/aicore/asccomm_work_queue/README.md)底层通信接口：直接向工作队列构造并提交WQE通信任务，将队列、提交与完成时机的控制权开放给用户，面向自定义高性能通信算子的深度定制场景；当前支持远端写、值内联写与带通知写任务。
- 开放[CCU](./docs/zh/api/ccu/index.md)通信接口，覆盖资源管理、参数加载/存储、数据搬运、归约、同步和流程控制。
- 开放统一语义的CommRW通信接口，当前覆盖AI Core与AI CPU+TS两类通信引擎：
  - AI Core侧：开放[CommRW](./docs/zh/api/aicore/asccomm/README.md)点对点通信原语，覆盖远端读写、多SGE离散读写、远端归约写、原子操作、通知同步、批量提交。
  - AI CPU+TS侧：开放[CommRW](./docs/zh/api/aicpu_ts/asccomm/index.md)点对点通信原语，覆盖本地/远端读写与归约、通知同步、屏障和批量传输。

### 🎯 样例更新

- 提供urma_jetty、CCU、CommRW、AIN与MC²通信样例，覆盖单边通信、集合通信与通算融合场景，详见[样例目录](./examples/README.md)。

### 📖 资料文档

- 新增[通信编程指导](./docs/zh/guide/index.md)，覆盖快速入门、编程模型、CCU编程及各引擎通信算子开发指南。
- 更新[API参考](./docs/zh/api/index.md)，覆盖当前已公开的接口：AI Core侧urma_jetty、CommRW与AIN接口，AI CPU+TS侧CommRW接口，以及CCU通信接口。

有关历史版本及更新的详细信息，请参阅[CHANGELOG.md](./CHANGELOG.md)。

## 🚀概述

asc-comm是Ascend C面向昇腾AI处理器设备间通信场景的开源软件仓，与[HCOMM](https://gitcode.com/cann/hcomm/blob/master/README.md)协同采用控制面/数据面解耦架构：HCOMM承载控制面，负责Host侧拓扑查询、通信关系建立、通信内存注册与同步资源准备；asc-comm承载Device侧数据面，基于控制面准备的通信资源在Kernel内完成通信操作，并提供API文档、样例与UT验证。

### 设计目标

- **开放数据面**：开放AIV、AI CPU+TS、CCU三类通信引擎的数据面编程接口。
- **可定制**：提供多层次编程入口，开发者可在Kernel内定制通信算法与数据面行为。
- **极致性能**：面向低时延、高带宽与通算融合场景持续优化，充分释放硬件通信潜能。

### 分层架构

asc-comm以Rank与Channel为核心通信对象构建分层API体系，开发者可根据业务场景、组网条件与性能目标灵活选择开发接口。整体分层架构如下：

![asc-comm分层架构图](./figures/asc-comm-architecture.svg)

asc-comm自顶向下分为两个编程层次——面向Rank编程与面向Channel编程：

- **面向Rank编程（AIN、MC²）**：以通信实体（Rank）为核心通信对象，提供单边通信与集合通信两类编程入口：
  - **AIN API**：基于对称窗口（Symmetric Window）与通信组（Team）的单边通信API，根据对端的Rank ID自动解析通信通道与通信内存地址，提供远端读/写、本端同步、点对点同步与屏障同步能力，当前仅支持AIV引擎直驱URMA。
  - **MC² API**（Matrix Computation & Communication）：代理模式的集合通信实现，AI Core Kernel作为Client通过MC²高阶API提交通信任务，由AI CPU+TS或CCU作为Server推进通信；提供AllGather、AllReduce、ReduceScatter、AlltoAll、AlltoAllV等集合通信API，覆盖通用集合通信场景。
- **面向Channel编程（CommRW、urma_jetty、CCU）**：以通信通道（Channel）为核心通信对象，自顶向下分为两层：
  - **统一语义的编程接口（CommRW）**：提供远端读写、通知同步、原子操作、批量提交、完成等待等统一语义的CommRW通信原语，当前覆盖AIV与AI CPU+TS引擎，AIV提供C++接口，AI CPU+TS提供C语言接口。
  - **底层开放接口（urma_jetty、CCU）**：开放更底层的硬件能力，比统一语义接口更灵活：底层接口开放队列、资源与执行流程的控制权，支持按场景定制通信行为、充分释放硬件通信潜能，包含以下两类：
    - **urma_jetty底层编程接口**：直接向工作队列构造并提交WQE通信任务，将队列、提交与完成时机的控制权开放给用户，是灵活性最高、最贴近硬件队列的编程层次，面向自定义高性能通信算子的深度定制场景。
    - **CCU底层编程接口**：提供变量、事件、Buffer等资源抽象与数据搬运、归约、同步、流程控制原语，通信逻辑经编译后由CCU硬件执行。

### 如何使用通信API进行算子开发

基于各API的通信算子开发指南请参考[通信编程指导](./docs/zh/guide/index.md)，接口参数约束等信息详见[API参考](./docs/zh/api/index.md)。通信协议由组网结构决定，编程时应使用控制面返回的协议类型匹配数据面接口。

## 🔍目录结构说明

本仓主要包含asc-comm通信API、设备侧实现、样例、文档和UT用例，目录结构如下（仅列主要目录）：

```text
├── cmake                              # asc-comm CMake辅助模块
├── docs                               # 项目文档介绍
├── examples                           # asc-comm API样例工程
│   ├── aicore/asccomm                 # AI Core侧CommRW点对点通信样例
│   ├── aicore/ain                     # AI Core侧AIN单边通信样例
│   ├── aicore/asccomm_work_queue      # AI Core侧urma_jetty通信样例
│   ├── aicore/utils                   # AI Core侧样例共享Host侧工具
│   ├── aicpu_ts                       # AI CPU侧CommRW自定义通信算子样例（含UDMA/SDMA性能测试）
│   ├── cc                             # AI Core发起的AI CPU+TS、CCU集合通信MC² builtin样例
│   ├── ccu                            # CCU通信和数据面开发样例
│   └── common                         # 样例公共代码
├── include                            # asc-comm API声明源代码
│   ├── aicore/asccomm                 # AI Core侧CommRW通信公开接口（含Host侧）
│   ├── aicore/ain                     # AI Core侧AIN单边通信公开接口
│   ├── aicore/asccomm_work_queue      # AI Core侧urma_jetty通信公开接口
│   ├── aicpu_ts/asccomm               # AI CPU侧CommRW通信公开接口
│   ├── cpu_ts                         # CPU侧CommRW通信公开接口
│   └── ccu                            # CCU通信公开接口
├── pkg_inc                            # HCCL/HCOMM对外兼容头文件
├── scripts                            # 编译、测试与打包相关脚本
├── src                                # asc-comm API实现源代码
│   ├── aicore/asccomm                 # AI Core侧CommRW原语实现
│   ├── aicore/ain                     # AI Core侧AIN单边通信实现
│   ├── aicore/asccomm_work_queue      # AI Core侧urma_jetty实现
│   ├── aicpu/asccomm                  # AI CPU侧CommRW原语实现
│   ├── cpu                            # CPU侧通信原语实现
│   └── ccu                            # CCU通信接口实现
├── tests                              # asc-comm API UT用例
│   ├── package                        # 打包安装测试
│   ├── standalone                     # 独立运行测试
│   └── ut
│       ├── aicore/asccomm             # AI Core CommRW UT工程
│       ├── aicore/ain                 # AI Core AIN UT工程
│       ├── aicore/asccomm_work_queue  # AI Core urma_jetty UT工程
│       ├── aicpu/asccomm              # AI CPU CommRW UT工程
│       ├── cpu                        # CPU侧UT工程
│       └── ccu                        # CCU UT工程
└── tools                              # 配套工具（API性能测试）
```

## ⚡️快速入门

若您希望快速体验项目的构建、UT验证和通信样例的执行，请参考如下文档获取简易教程。

- [快速开始](./docs/quick_start.md)：介绍环境准备、Docker配置、源码编译和UT验证等操作。
- [构建与测试](./docs/zh/compilation/build_and_test.md)：介绍CANN环境配置、UT构建、开发验证run包制作与安装等说明。
- [样例目录](./examples/README.md)：提供各引擎通信样例目录说明与运行约束。

## 🧰clangd/IDE支持

- 安装clangd，推荐使用15或以上版本。
- 配置本地IDE时，需要将CANN头文件目录和本仓`include/`目录加入索引路径。
- 在修改asc-comm Kernel侧代码前，建议先`source /path/to/cann/set_env.sh`，确保CANN相关环境变量已配置。
- 如果使用VS Code，可结合C/C++、clangd等插件完成代码跳转、语法检查和头文件索引。

## 📖相关资源

- **文档**

  | 文档 | 说明 |
  | --- | --- |
  | [文档入口](./docs/README.md) | asc-comm文档总入口。 |
  | [快速开始](./docs/quick_start.md) | 环境准备、源码编译和UT验证。 |
  | [API参考](./docs/zh/api/index.md) | asc-comm当前公开接口列表。 |
  | [通信编程指导](./docs/zh/guide/index.md) | 编程模型与通信算子开发指南入口。 |
  | [构建与测试](./docs/zh/compilation/build_and_test.md) | CANN环境、开发验证run包、UT构建和样例构建说明。 |
  | [三方依赖与兼容性](./docs/zh/compilation/dependencies.md) | 本仓直接依赖、样例运行依赖、安装配置和集成依赖边界。 |
  | [样例目录](./examples/README.md) | asc-comm API样例入口。 |

- **贡献指南**

  | 文档 | 说明 |
  | --- | --- |
  | [CANN社区贡献指南](https://gitcode.com/cann/community) | CANN社区Issue、PR等通用处理流程。 |
  | [asc-comm贡献指南](./CONTRIBUTING.md) | 本仓Issue、开发、检查和PR提交流程。 |
  | [API文档贡献指南](./docs/zh/contributing/api_contributing.md) | 新增或修改API文档时的结构、约束和检查要求。 |
  | [资料贡献指南](./docs/zh/contributing/doc_contributing.md) | README、docs、examples等资料文档的补充规范。 |

- **其他**

  | 文档 | 说明 |
  | --- | --- |
  | [更新日志](./CHANGELOG.md) | 版本变更记录。 |
  | [安全声明](./SECURITY.md) | 安全问题反馈和处理说明。 |
  | [三方开源软件清单](./Third_Party_Open_Source_Software_List.yaml) | 本仓三方开源软件清单。 |
  | [三方开源软件声明](./Third_Party_Open_Source_Software_Notice) | 本仓三方开源软件声明。 |

## 📌相关规划

- 持续补充各通信引擎API的样例、文档和UT覆盖。
- 持续完善不同产品、协议下的构建验证和UT覆盖。
- 持续补充API约束、使用说明和常见问题。

## 📝相关信息

- [贡献指南](./CONTRIBUTING.md)
- [安全声明](./SECURITY.md)
- [许可证](./LICENSE)
