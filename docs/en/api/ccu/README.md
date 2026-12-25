# Overview

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T08:51:53.168Z pushedAt=2026-12-23T09:31:20.249Z nl=2 -->

The CCU programming APIs are classified into control plane and data plane APIs. The control plane API is called on the Host side and is responsible for preparatory work such as link establishment, resource reservation, and Kernel translation and delivery. For details about the API, see [HCOMM control plane API](https://gitcode.com/cann/hcomm/tree/9.3.0/docs/en/api_ref/comm_opdev/control_plane_api) and [host](./host/README.md). The data plane API is called within the Kernel function body and is responsible for describing communication logic such as data movement and synchronization. For details, see [device](./device/README.md). A CCU communication task is completed through the cooperation of the two types of APIs: the control plane passes the prepared links and resources into the Kernel, and the communication logic described by the data plane is executed by the CCU hardware after translation.

## Execution Mechanism of the Data Plane API

The lifecycle of the data plane API consists of two phases: translation and execution.

- **Translation phase**: During `<<<>>>` direct invocation, the Kernel function body is executed once. The data plane API calls within it do not trigger hardware operations; instead, they are translated into CCU instructions one by one.
- **Execution phase**: After `<<<>>>` delivers the task, the CCU hardware executes the translated instruction sequence to complete the actual data movement and synchronization.

## API Type

The CCU data plane APIs are classified into the following two types based on the call location:

- [Device](./device/README.md): Data plane API.
- [Host](./host/README.md): Control plane API.

## Data Type Definition

For the data type definitions used by the CCU APIs, see [Data Type Definition](./datatype_definition/README.md).
