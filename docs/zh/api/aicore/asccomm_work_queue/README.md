# AI Core Work Queue API

AI Core侧基于工作队列的底层点对点通信接口，通过`asccomm_peer`解析对端元数据后，向远端Device内存异步提交单段写、值内联写与带通知写任务，提供SIMD（`asc::asccomm_work_queue`）与SIMT（`asc::simt::asccomm_work_queue`）两套接口。

- [asccomm_work_queue类](./_dump_node_asccomm_work_queue.md)
  - [asccomm_work_queue](./asccomm_work_queue.md)
  - [asccomm_peer](./asccomm_peer.md)
  - [write_nbi](./write_nbi.md)
  - [write_value_nbi](./write_value_nbi.md)
  - [write_with_notify_nbi](./write_with_notify_nbi.md)
  - [drain](./drain.md)
  - [ring_doorbell](./ring_doorbell.md)
- [SIMT asccomm_work_queue类](./_dump_node_simt_asccomm_work_queue.md)
  - [asccomm_work_queue](./simt_asccomm_work_queue.md)
  - [asccomm_peer](./simt_asccomm_peer.md)
  - [write_nbi](./simt_write_nbi.md)
  - [write_value_nbi](./simt_write_value_nbi.md)
  - [write_with_notify_nbi](./simt_write_with_notify_nbi.md)
  - [drain](./simt_drain.md)
  - [ring_doorbell](./simt_ring_doorbell.md)
- [数据结构](./_dump_node_data_structures.md)
  - [asccomm_sge](./asccomm_sge.md)
