# Operator Development

<!-- md-trans-meta sourceCommit=2b91cda73cb3a8737cf60aa8727f573d622e0bf9 translatedAt=2026-12-22T07:26:20.096Z pushedAt=2026-12-23T09:31:28.282Z nl=2 -->

This directory provides operator development guidance for communication operators and compute-communication fusion operators based on the APIs of various communication engines, covering direct-drive communication on the AI Core side, proxy communication on the AI CPU side, and CCU compute-communication fusion communication scenarios. Before development, it is recommended to understand the [Programming Model](../programming_model/README.md).

| Section | Description |
| --- | --- |
| [AIV Direct-Drive Communication Operator Development Based on CommRW](./aiv_asccomm_operator_impl.md) | Describes the communication operator development process based on the CommRW point-to-point communication API on the AI Core side, covering control-plane preparation on the host side and data-plane execution on the kernel side. |
| [AIN-Based Communication Operator Development](./ain_operator_impl.md) | Describes the communication operator development process based on the AIN one-sided communication API on the AI Core side. |
| [MC² Operator Development](./mc2_operator_impl/README.md) | Describes the MC² operator development process based on the MC² proxy mode, comparing two development approaches: sharing a single Kernel Launch for computation and communication, and issuing Kernel Launches separately. |
| [CCU Communication Operator Development](./ccu_comm_op_dev.md) | Describes the full process of developing CCU communication operators, covering resource preparation and task dispatch on the host side and communication execution on the kernel side. |
| [CCU MC² Operator Development](./ccu_comm_compute_op_dev.md) | Describes the full process of developing CCU MC² operators, fusing computation on the AI Core and collective communication on the CCU into a single operator. |
