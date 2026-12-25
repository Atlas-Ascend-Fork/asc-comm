# AI Core AIN API

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T07:14:13.741Z pushedAt=2026-12-23T09:31:20.147Z nl=2 -->

AIN is a one-sided communication API on the AI Core side for Rank programming. Based on the Symmetric Window and the communication group (Team), it automatically resolves the communication channel and communication memory address according to the peer Rank ID, providing remote read/write, local synchronization, point-to-point synchronization, and barrier synchronization capabilities.

- [ain Class](./_dump_node_ain.md)
  - [ain](./ain.md)
  - [put](./put.md)
  - [put_value](./put_value.md)
  - [get](./get.md)
  - [flush](./flush.md)
  - [flush_async](./flush_async.md)
  - [wait](./wait.md)
  - [signal](./signal.md)
  - [read_signal](./read_signal.md)
  - [wait_signal](./wait_signal.md)
- [ain_barrier_session Class](./_dump_node_ainbarriersession.md)
  - [ain_barrier_session](./ain_barrier_session.md)
  - [sync](./sync.md)
- [get_peer_pointer (Auxiliary API)](./get_peer_pointer.md)
