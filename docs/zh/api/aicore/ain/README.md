# AI Core AIN API

AIN是AI Core侧面向Rank编程的单边通信API，基于对称窗口（Symmetric Window）与通信组（Team），根据对端Rank ID自动解析通信通道与通信内存地址，提供远端读写、本端同步、点对点同步与屏障同步能力。

- [ain类](./_dump_node_ain.md)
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
- [ain_barrier_session类](./_dump_node_ainbarriersession.md)
  - [ain_barrier_session](./ain_barrier_session.md)
  - [sync](./sync.md)
- [get_peer_pointer（辅助接口）](./get_peer_pointer.md)
