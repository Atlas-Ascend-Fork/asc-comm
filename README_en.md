<div align="center">

# asc-comm

English | [简体中文](./README.md)

<h4>Targets cluster scenarios, providing efficient, flexible and reliable programming capabilities for custom communication and communication-computation fusion operators</h4>

[![docs](https://img.shields.io/badge/docs-repo-blue.svg?style=flat)](./docs)
[![examples](https://img.shields.io/badge/examples-repo-orange.svg?style=flat)](./examples)
[![license](https://img.shields.io/badge/license-CANN_Open_2.0-lightgrey.svg)](./LICENSE)
[![contributing](https://img.shields.io/badge/CONTRIBUTING-teal)](./CONTRIBUTING_en.md)

</div>

## 🔥 Latest News

- [2026/12] Key features of v9.3.0

### 🚀 Key Features

- Exposes the AI Core-side [urma_jetty](./docs/en/api/aicore/asccomm_work_queue/README.md) low-level communication interface: directly constructs and submits WQE communication tasks to work queues, handing the control of queues, submission and completion timing to users, designed for deep customization of high-performance communication operators; currently supports remote write, inline-value write and write-with-notify tasks.
- Exposes [CCU](./docs/en/api/ccu/index.md) communication interfaces, covering resource management, parameter load/store, data movement, reduction, synchronization and flow control.
- Exposes unified-semantics CommRW communication interfaces, currently covering the AI Core and AI CPU+TS communication engines:
  - AI Core side: exposes [CommRW](./docs/en/api/aicore/asccomm/README.md) point-to-point communication primitives, covering remote read/write, multi-SGE scattered read/write, remote write-with-reduce, atomic operations, notification synchronization and batch submission.
  - AI CPU+TS side: exposes [CommRW](./docs/en/api/aicpu_ts/asccomm/index.md) point-to-point communication primitives, covering local/remote read/write and reduce, notification synchronization, barriers and batch transfer.

### 🎯 Sample Updates

- Provides communication samples for urma_jetty, CCU, CommRW, AIN and MC², covering one-sided communication, collective communication and communication-computation fusion scenarios. See the [Samples Directory](./examples/README_en.md).

### 📖 Documentation

- Added the [Communication Programming Guide](./docs/en/guide/index.md), covering quick start, programming model, CCU programming and per-engine communication operator development guides.
- Updated the [API Reference](./docs/en/api/index.md), covering currently published interfaces: AI Core-side urma_jetty, CommRW and AIN interfaces, AI CPU+TS-side CommRW interfaces, and CCU communication interfaces.

For historical versions and updates, see [CHANGELOG_en.md](./CHANGELOG_en.md).

## 🚀 Overview

asc-comm is an Ascend C open-source repository for device-to-device communication scenarios on Ascend AI processors. Together with [HCOMM](https://gitcode.com/cann/hcomm/blob/master/README.md), it adopts a control-plane/data-plane decoupled architecture: HCOMM hosts the control plane, responsible for Host-side topology query, communication relationship setup, communication memory registration and synchronization resource preparation; asc-comm hosts the Device-side data plane, completing communication operations within kernels based on the resources prepared by the control plane, and provides API documentation, samples and UT verification.

### Design Goals

- **Open data plane**: Exposes data-plane programming interfaces for the AIV, AI CPU+TS and CCU communication engines.
- **Customizable**: Provides multi-layer programming entries, allowing developers to customize communication algorithms and data-plane behaviors within kernels.
- **Ultimate performance**: Continuously optimized for low-latency, high-bandwidth and communication-computation fusion scenarios, fully unleashing the hardware communication potential.

### Layered Architecture

asc-comm builds a layered API system with Rank and Channel as the core communication objects. Developers can flexibly choose development interfaces based on service scenarios, networking conditions and performance targets. The figure below shows the two programming levels of asc-comm with their communication engines and underlying hardware:

![asc-comm layered architecture diagram](./figures/asc-comm-architecture-en.svg)

asc-comm is divided top-down into two programming levels — Rank-oriented programming and Channel-oriented programming:

- **Rank-oriented programming (AIN, MC²)**: Takes communication entities (Ranks) as the core communication objects and provides two programming entries — one-sided communication and collective communication:
  - **AIN API**: A one-sided communication API built on symmetric windows (Symmetric Window) and communication groups (Team). It automatically resolves communication channels and memory addresses based on the peer Rank ID, and provides remote read/write, local synchronization, point-to-point synchronization and barrier synchronization. Currently only the AIV engine with direct-drive URMA is supported.
  - **MC² API** (Matrix Computation & Communication): The collective communication implementation of the proxy mode, where the AI Core kernel acts as the Client to submit communication tasks through the MC² high-level API and AI CPU+TS or CCU acts as the Server to drive the communication; provides collective communication APIs such as AllGather, AllReduce, ReduceScatter, AlltoAll and AlltoAllV, covering general collective communication scenarios.
- **Channel-oriented programming (CommRW, urma_jetty, CCU)**: Takes communication channels (Channels) as the core communication objects and is divided top-down into two layers:
  - **Unified-semantics programming interfaces (CommRW)**: Provides CommRW communication primitives with unified semantics, covering remote read/write, notification synchronization, atomic operations, batch submission and completion waiting. Currently covers the AIV and AI CPU+TS engines: the AIV engine provides C++ interfaces, and the AI CPU+TS engine provides C interfaces.
  - **Low-level open interfaces (urma_jetty, CCU)**: Opens lower-level hardware capabilities for more flexible control than the unified-semantics interfaces: the low-level interfaces open up the control of queues, resources and execution flows, supporting scenario-specific customization of communication behaviors to fully unleash the hardware communication potential. Two categories are included:
    - **urma_jetty low-level programming interface**: Directly constructs and submits WQE communication tasks to work queues, handing the control of queues, submission and completion timing to users — the most flexible programming level, closest to hardware queues, designed for deep customization of high-performance communication operators.
    - **CCU low-level programming interface**: Provides resource abstractions such as variables, events and Buffers, together with data movement, reduction, synchronization and flow control primitives; communication logic is compiled and executed by the CCU hardware.

### How to Use Communication APIs for Operator Development

For development guides based on each API, see the [Communication Programming Guide](./docs/en/guide/index.md); for interface parameter constraints, see the [API Reference](./docs/en/api/index.md). The communication protocol is determined by the networking topology; use the protocol type returned by the control plane to match the data-plane interfaces.

## 🔍 Directory Layout

This repository mainly contains asc-comm communication APIs, device-side implementations, samples, documentation and UT cases. The structure is as follows (major directories only):

```text
├── cmake                              # CMake helper modules for asc-comm
├── docs                               # Project documentation
├── examples                           # asc-comm API sample projects
│   ├── aicore/asccomm                 # AI Core CommRW point-to-point communication samples
│   ├── aicore/ain                     # AI Core AIN one-sided communication samples
│   ├── aicore/asccomm_work_queue      # AI Core urma_jetty communication samples
│   ├── aicore/utils                   # Host-side utilities shared by AI Core samples
│   ├── aicpu_ts                       # AI CPU CommRW custom-operator communication samples (with UDMA/SDMA performance tests)
│   ├── cc                             # MC² builtin collective samples (AI CPU+TS/CCU) initiated by AI Core
│   ├── ccu                            # CCU communication and data plane development samples
│   └── common                         # Common sample code
├── include                            # asc-comm API declarations
│   ├── aicore/asccomm                 # Public AI Core CommRW communication interfaces (incl. Host side)
│   ├── aicore/ain                     # Public AI Core AIN one-sided communication interfaces
│   ├── aicore/asccomm_work_queue      # Public AI Core urma_jetty communication interfaces
│   ├── aicpu_ts/asccomm               # Public AI CPU CommRW communication interfaces
│   ├── cpu_ts                         # Public CPU-side CommRW communication interfaces
│   └── ccu                            # Public CCU communication interfaces
├── pkg_inc                            # External HCCL/HCOMM compatibility headers
├── scripts                            # Build, test, and packaging scripts
├── src                                # asc-comm API implementation
│   ├── aicore/asccomm                 # AI Core CommRW primitive implementation
│   ├── aicore/ain                     # AI Core AIN one-sided communication implementation
│   ├── aicore/asccomm_work_queue      # AI Core urma_jetty implementation
│   ├── aicpu/asccomm                  # AI CPU CommRW primitive implementation
│   ├── cpu                            # CPU-side communication primitive implementation
│   └── ccu                            # CCU communication interface implementation
├── tests                              # asc-comm API UT cases
│   ├── package                        # Package installation tests
│   ├── standalone                     # Standalone tests
│   └── ut
│       ├── aicore/asccomm             # AI Core CommRW UT project
│       ├── aicore/ain                 # AI Core AIN UT project
│       ├── aicore/asccomm_work_queue  # AI Core urma_jetty UT project
│       ├── aicpu/asccomm              # AI CPU CommRW UT project
│       ├── cpu                        # CPU-side UT project
│       └── ccu                        # CCU UT project
└── tools                              # Companion tools (API performance testing)
```

## ⚡️ Quick Start

To quickly experience project build, UT verification and communication sample execution, refer to the following documents for a simple tutorial:

- [Quick Start](./docs/quick_start_en.md): environment preparation, Docker configuration, source compilation and UT verification.
- [Build & Test](./docs/en/compilation/build_and_test.md): CANN environment configuration, UT build, and development-verification run package creation and installation.
- [Samples Directory](./examples/README_en.md): directory descriptions and running constraints for each engine's communication samples.

## 🧰 Clangd / IDE Support

- Install clangd; version 15 or later is recommended.
- When configuring a local IDE, add the CANN header directory and the repository `include/` directory to the index paths.
- Before modifying asc-comm Kernel-side code, run `source /path/to/cann/set_env.sh` to ensure CANN environment variables are configured.
- If you use VS Code, combine C/C++ and clangd extensions for code navigation, syntax checking and header indexing.

## 📖 Related Resources

- **Documentation**

  | Document | Description |
  | --- | --- |
  | [Documentation Index](./docs/README_en.md) | Main entry for asc-comm documentation. |
  | [Quick Start](./docs/quick_start_en.md) | Environment setup, source compilation and UT verification. |
  | [API Reference](./docs/en/api/index.md) | List of published asc-comm interfaces. |
  | [Communication Programming Guide](./docs/en/guide/index.md) | Entry point for programming model and communication operator development guides. |
  | [Build & Test](./docs/en/compilation/build_and_test.md) | CANN environment, development run package, UT and sample build instructions. |
  | [Third-party Dependencies & Compatibility](./docs/en/compilation/dependencies.md) | Direct dependencies, sample runtime dependencies, installation configuration and integration boundaries. |
  | [Samples Directory](./examples/README_en.md) | Entry point for asc-comm API samples. |

- **Contribution Guides**

  | Document | Description |
  | --- | --- |
  | [CANN Community Contribution Guide](https://gitcode.com/cann/community) | General workflow for CANN community Issues and PRs. |
  | [asc-comm Contribution Guide](./CONTRIBUTING_en.md) | Repository-specific rules for Issues, development, checks and PR submission. |
  | [API Documentation Contribution Guide](./docs/en/contributing/api_contributing.md) | Structure, constraints and checklist for adding or updating API docs. |
  | [Documentation Contribution Guide](./docs/en/contributing/doc_contributing.md) | Specification for maintaining README, docs, examples and other documentation. |

- **Others**

  | Document | Description |
  | --- | --- |
  | [Changelog](./CHANGELOG_en.md) | Release change records. |
  | [Security Statement](./SECURITY_en.md) | Guidelines for vulnerability reporting and handling. |
  | [Third_Party_Open_Source_Software_List.yaml](./Third_Party_Open_Source_Software_List.yaml) | Inventory of third-party open-source software. |
  | [Third_Party_Open_Source_Software_Notice](./Third_Party_Open_Source_Software_Notice) | Notices for third-party open-source software. |

## 📌 Roadmap

- Continuously enrich samples, documentation and UT coverage for each communication engine's APIs.
- Continuously improve build verification and UT coverage across products and protocol paths.
- Continuously supplement API constraints, usage instructions and FAQs.

## 📝 Related Links

- [Contribution Guide](./CONTRIBUTING_en.md)
- [Security Statement](./SECURITY_en.md)
- [License](./LICENSE)
