# AI Core Work Queue API

Low-level point-to-point communication interfaces on the AI Core side based on work queues: after resolving peer metadata via `asccomm_peer`, single-segment write, inline-value write and write-with-notify tasks are asynchronously submitted to remote Device memory. SIMD (`asc::asccomm_work_queue`) and SIMT (`asc::simt::asccomm_work_queue`) interface sets are provided.

- [asccomm_work_queue class](../../../../zh/api/aicore/asccomm_work_queue/_dump_node_asccomm_work_queue.md)
  - [asccomm_work_queue](../../../../zh/api/aicore/asccomm_work_queue/asccomm_work_queue.md)
  - [asccomm_peer](../../../../zh/api/aicore/asccomm_work_queue/asccomm_peer.md)
  - [write_nbi](../../../../zh/api/aicore/asccomm_work_queue/write_nbi.md)
  - [write_value_nbi](../../../../zh/api/aicore/asccomm_work_queue/write_value_nbi.md)
  - [write_with_notify_nbi](../../../../zh/api/aicore/asccomm_work_queue/write_with_notify_nbi.md)
  - [drain](../../../../zh/api/aicore/asccomm_work_queue/drain.md)
  - [ring_doorbell](../../../../zh/api/aicore/asccomm_work_queue/ring_doorbell.md)
- [SIMT asccomm_work_queue class](../../../../zh/api/aicore/asccomm_work_queue/_dump_node_simt_asccomm_work_queue.md)
  - [asccomm_work_queue](../../../../zh/api/aicore/asccomm_work_queue/simt_asccomm_work_queue.md)
  - [asccomm_peer](../../../../zh/api/aicore/asccomm_work_queue/simt_asccomm_peer.md)
  - [write_nbi](../../../../zh/api/aicore/asccomm_work_queue/simt_write_nbi.md)
  - [write_value_nbi](../../../../zh/api/aicore/asccomm_work_queue/simt_write_value_nbi.md)
  - [write_with_notify_nbi](../../../../zh/api/aicore/asccomm_work_queue/simt_write_with_notify_nbi.md)
  - [drain](../../../../zh/api/aicore/asccomm_work_queue/simt_drain.md)
  - [ring_doorbell](../../../../zh/api/aicore/asccomm_work_queue/simt_ring_doorbell.md)
- [Data Structures](../../../../zh/api/aicore/asccomm_work_queue/_dump_node_data_structures.md)
  - [asccomm_sge](../../../../zh/api/aicore/asccomm_work_queue/asccomm_sge.md)
