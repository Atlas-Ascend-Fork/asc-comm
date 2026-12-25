# Overview

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:50:59.923Z pushedAt=2026-12-23T09:31:20.185Z nl=2 -->

The AI Core (AIV) engine provides data-plane programming APIs. The APIs are organized top-down into two programming levels: Rank-oriented programming centers on AIN one-sided communication; Channel-oriented programming is divided into the CommRW API with unified semantics and the low-level open urma_jetty API.

## API Type

- [AIN](./ain/README.md): Rank-oriented programming. A one-way communication API based on Symmetric Window and Team, which automatically resolves the communication channel and communication memory address according to the peer Rank ID. It provides remote read/write, local synchronization, point-to-point synchronization, and barrier synchronization.
- [CommRW](./asccomm/README.md): A unified-semantics programming API for Channel-oriented programming. It provides C++ APIs covering remote read/write, multi-SGE scattered read/write, remote reduction write, atomic operations, notification synchronization, and batch submission. It is accompanied by the host-side multi-channel resource management API [Host CommRW](./asccomm/README.md).
- [urma_jetty](./asccomm_work_queue/README.md): A low-level open API for Channel-oriented programming. It constructs and submits WQE communication tasks directly to the work queue, opening the control of queue, submission, and completion timing to users. It provides both SIMD and SIMT APIs.
