# WORK QUEUE 样例

简体中文 | [English](./README_en.md)

本目录提供面向底层资源work queue的通信样例。样例通过`asccomm_work_queue/asccomm_work_queue.h`和`asccomm_work_queue/asccomm_work_queue_simt.h`接口直接向SQ提交WQE，分别覆盖AIV Kernel直驱和SIMT Kernel两种执行模型。

## 样例列表

| 样例 | 说明 |
| --- | --- |
| [01_asccomm_work_queue_urma](./01_asccomm_work_queue_urma/README.md) | 演示多卡场景下AIV Kernel通过`asccomm_work_queue::write_nbi`和`asccomm_work_queue::write_value_nbi`直接向SQ提交WQE，并通过`drain`等待完成与校验结果。 |
| [02_simt_asccomm_work_queue_urma](./02_simt_asccomm_work_queue_urma/README.md) | 演示多卡场景下SIMT Kernel以warp协作方式通过`asccomm_work_queue::write_nbi`直接构造并提交WQE，覆盖连续源内存`write`与多SGE`write-sge`两种模式，并通过`drain`等待完成与校验结果。 |
| [03_asccomm_work_queue_perf](./03_asccomm_work_queue_perf/README.md) | Jetty SIMD性能样例，测量`write_nbi`、`read_nbi`、`write_value_nbi`、`write_with_notify_nbi`四个接口的下发时延和端到端带宽，支持p2p/ring拓扑，结果输出PERF_DATA行并汇总为csv。 |
| [04_simt_asccomm_work_queue_perf](./04_simt_asccomm_work_queue_perf/README.md) | Jetty SIMT性能样例，覆盖thread、warp和group三种提交方式。双卡双向写入时，测量`write_nbi`（连续源和多SGE）、`write_value_nbi`和`write_with_notify_nbi`的提交时延，以及两种`write_nbi`的端到端带宽。各rank分别输出`PERF_DATA`。 |

## 使用说明

- 样例支持Ascend 950PR&950DT系列产品和Ascend 960DT系列产品，具体CANN版本要求以各子样例README为准。
- 运行样例需要至少2张NPU；单卡环境仅支持编译验证。
- 样例编译依赖CANN ASC CMake能力，并在链接阶段依赖CANN `hcomm`库。

各样例的编译命令、执行结果和注意事项参见对应目录下的README。
