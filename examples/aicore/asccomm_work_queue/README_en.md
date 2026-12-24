# WORK QUEUE Samples

English | [简体中文](./README.md)

This directory provides communication samples for the low-level work queue resource. The samples submit WQEs directly to the SQ through the `asccomm_work_queue/asccomm_work_queue.h` and `asccomm_work_queue/asccomm_work_queue_simt.h` interfaces, covering both the AIV Kernel direct-drive and SIMT Kernel execution models.

## Sample List

| Sample | Description |
| --- | --- |
| [01_asccomm_work_queue_urma](./01_asccomm_work_queue_urma/README_en.md) | Demonstrates an AIV Kernel submitting WQEs directly to the SQ through `asccomm_work_queue::write_nbi` and `asccomm_work_queue::write_value_nbi` in a multi-card scenario, with `drain` used for completion and verification. |
| [02_simt_asccomm_work_queue_urma](./02_simt_asccomm_work_queue_urma/README_en.md) | Demonstrates a SIMT Kernel building and submitting WQEs directly through `asccomm_work_queue::write_nbi` with warp cooperation, covering the contiguous-source `write` mode and the multi-SGE `write-sge` mode, with `drain` used for completion and verification. |
| [03_asccomm_work_queue_perf](./03_asccomm_work_queue_perf/README_en.md) | Jetty SIMD performance sample measuring the issue latency and end-to-end bandwidth of `write_nbi`, `read_nbi`, `write_value_nbi`, and `write_with_notify_nbi`, with p2p/ring topologies; results are printed as PERF_DATA rows and gathered into a csv file. |
| [04_simt_asccomm_work_queue_perf](./04_simt_asccomm_work_queue_perf/README_en.md) | Jetty SIMT performance sample with thread, warp, and group posting. Two NPUs write to each other concurrently. Each rank reports submission latency for `write_nbi` (contiguous and multi-SGE), `write_value_nbi`, and `write_with_notify_nbi`, plus end-to-end bandwidth for both forms of `write_nbi`, in `PERF_DATA` rows. |

## Usage Notes

- The samples support Ascend 950PR&950DT products and Ascend 960DT products. See each sample README for the exact CANN version requirement.
- At least two NPUs are required to run the samples. Single-NPU environments only support compilation verification.
- Sample build relies on CANN ASC CMake utilities and links against the CANN `hcomm` library.

See the README in each sample directory for build commands, expected results, and notes.
