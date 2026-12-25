# CPU_TS CommRW API Introduction

<!-- md-trans-meta sourceCommit=adb33c61e5182fa6188267a1542bd97e0cac35df translatedAt=2026-12-22T08:52:18.921Z pushedAt=2026-12-23T09:31:20.251Z nl=2 -->

CPU_TS CommRW provides a Notify synchronization C API for the Host CPU side, used to send notification signals and submit wait tasks between Host CPU and AI CPU execution threads.

After installation, the public header is `"cpu_ts/asccomm_cpu_primitives.h"`. The APIs are implemented in `libasccomm_cpu.so`; callers must link against this shared library.

Differences from the AICPU_TS CommRW API:

- The AICPU_TS CommRW API runs on the AI CPU and handles device-side local operations, remote data movement, and thread/channel synchronization. For details, see [AICPU_TS CommRW API Introduction](../../aicpu_ts/asccomm/README.md).
- The CPU_TS CommRW API runs in the Host CPU process and currently provides only Notify recording and wait capabilities. It does not provide data movement, Reduce, channel synchronization, or batch submission capabilities.
- The CPU_TS APIs use `uint64_t` values to carry thread object addresses exported by the control plane; the AICPU_TS APIs use `ThreadHandle` values that represent AI CPU thread resources.
