# CCU Dataplane Interface Latency/Bandwidth Profiling Sample

## Overview

This sample targets performance measurement of CCU dataplane interfaces, with two goals: **interface latency** (end-to-end time of a single call) and **bandwidth of data movement interfaces** (bytes moved per unit time). The measurement flow: msprof collects the trace of in-kernel markers, `ccu_marker.py` analyzes it automatically and prints the loop count, total time, and average per-loop time; bandwidth follows directly from `bytes moved / average per-loop time`. The sample measures performance only and does not verify data; successful marker extraction prints `test pass` (used by the smoke-test script for pass judgment).

The measurement mode and the measured primitive are selected through two orthogonal compile-time parameters (multi-scenario style follows 10_ccu_transfer): `SCENARIO_NUM` selects the mode, and `CCU_API` selects the primitive within the corresponding family (mapped by CMake to `CCU_API_ID`):

- Scenario 1 (default, Mem2Mem family, default `ReadMem2Mem`): the kernel top level brackets `CCU_PROF_REPEAT` serialized calls of the measured primitive with start/end probes (zero-cost `event_wait` markers, each call confirmed by `event_wait` on completion), and the paired-probe interval is the end-to-end latency of a single call. Suited for **latency and bandwidth of mem2mem interfaces**. Available primitives:
  - `ReadMem2Mem`: `read(ch, local, remote)` — remote on-chip memory -> local;
  - `LocalMem2Mem`: `local_copy(local, local)` — local in-place copy (no cross-card traffic);
  - `LocalReduceMem2Mem`: `local_reduce(local, local)` — local in-place reduction (FP32 SUM, no cross-card traffic);
  - `WriteMem2Mem`: `write(ch, remote, local)` — local -> remote on-chip memory;
  - `WriteReduceMem2Mem`: `write_reduce(ch, remote, local)` — local -> remote reduction write (FP32 SUM);
  - `ReadReduceMem2Mem`: `read_reduce(ch, local, remote)` — remote -> local reduction read (FP32 SUM).
- Scenario 2 (ccu_buffer family, default `ReadMem2Buf`): one config-based loop plus `loop_group` cloning (clone_num=15, max_loop_num=16) expands into 16 concurrent clones. Each clone uses its own 32KB ccu_buffer region (8 consecutive MS slices, the per-CCUA-segment transfer limit) and its own event, and the transfer window (remote for the Read/Write family, local for the Local family) is covered by splitting it with `segBytes = total bytes / 16`: for large segments (segBytes > 32KB) each iteration moves a full 32KB in an interleaved fashion (+32KB between clones, +512KB between iterations); for small segments each clone moves one contiguous segment. The concurrent clones saturate the link and LoopEngines, making it suited for **bandwidth of data movement interfaces that involve ccu_buffer**. Scenario 2 adds no probes (`event_wait` inside a loop body produces no type15 markers): the `loop_group` itself produces a type16 `LoopGroup` trace event whose `dur` is the total concurrent transfer time. Available primitives:
  - `ReadMem2Buf`: `read(ch, ccu_buffer, remote)` — remote on-chip memory -> local CCU Buffer;
  - `WriteBuf2Mem`: `write(ch, remote, ccu_buffer)` — local CCU Buffer -> remote on-chip memory;
  - `LocalMem2Buf`: `local_copy(ccu_buffer, local)` — local on-chip memory -> local CCU Buffer (no cross-card traffic);
  - `LocalBuf2Mem`: `local_copy(local, ccu_buffer)` — local CCU Buffer -> local on-chip memory (no cross-card traffic).

Both scenarios share the same link setup and pre-synchronization flow: rank1 writes the source address and token into rank0's variable slots with `write_variable_with_notify` (the hardware guarantees the value lands before the notification); the rank0 kernel first waits on `notify_wait` for pre-synchronization, then performs the measured transfer. The CCU instance is not created automatically via HcclCommQueryCcuIns; instead it is explicitly created with a customized CCU_BUF (memory slice) count of 1536 (all MS of a die: 4 CCUAs with 1.5M usable each / 4KB), and the per-die resource counts are read back and printed after creation.

## Supported Products and CANN Versions

| Product | CANN Version |
| --- | --- |
| Ascend 950PR&950DT series products | >= CANN 9.1.0 |

## Directory Structure

```text
99_ccu_prof
├── CMakeLists.txt          // CMake build file
├── README.md               // Chinese sample description
├── README_en.md            // English sample description
├── run.sh                  // One-step build + msprof collection + trace export + latency/bandwidth summary
├── main.asc                // Host flow (communication domain/channel/CCU instance/kernel launch)
├── ccu_prof_probe_kernel.h // Kernel-side implementation (scenario 1 probes + scenario 2 loop_group)
└── ccu_marker.py           // Trace marker extraction and summary (probe pairing/LoopGroup events, prints test pass on success)
```

## Sample Description

### Sample Specification

| Item | Description |
| --- | --- |
| Communication mode | CCU data transfer in an HCCL communication domain (read/write/local copy/reduction) |
| Invocation | Direct CCU kernel launch with `<<<>>>` |
| Application scenario | Selected through the compile-time parameters `SCENARIO_NUM` (1 through 2) and `CCU_API` (10 choices) |
| Measured API | Mem2Mem family: `ccu::read`/`write`/`local_copy`/`read_reduce`/`write_reduce`/`local_reduce`; buffer family: the ccu_buffer overloads of `ccu::read`/`write`/`local_copy` |
| Measurement targets | Scenario 1: interface latency and bandwidth; scenario 2: ccu_buffer transfer bandwidth |
| Supported ranks | Fixed at 2 |
| Result criteria | Performance measurement only, no data verification; successful marker extraction prints `test pass` |

### Implementation Flow

1. Initialize ACL and create a fixed 2 rank threads; rank1 fills the source buffer with a deterministic pattern and copies it to the device via H2D.
2. Acquire the CCU channel to the peer, explicitly create the customized CCU instance (CCU_BUF=1536) and bind it to the communication domain.
3. rank1 launches the pre-synchronization kernel (writing the source address/token with notify); rank0 launches the measured kernel:
   - Scenario 1: after pre-synchronization, probe(0x1) -> loop `CCU_PROF_REPEAT` times of the measured primitive + completion wait(0x4) -> probe(0x2) (the primitive is one of the six Mem2Mem APIs selected by `CCU_API`);
   - Scenario 2: after pre-synchronization, submit the loop_group (16 concurrent clones cover the whole transfer window by segment splitting; each loop-body iteration executes the measured primitive into/out of its own clone's ccu_buffer region and confirms with `event_wait`; the primitive is one of the four ccu_buffer APIs selected by `CCU_API`).
4. run.sh wraps the application with msprof to collect the trace (`--task-time=l1 --hccl=on`) and exports the Chrome trace JSON.
5. `ccu_marker.py --summary` is invoked automatically to extract markers: scenario 1 pairs probes (mask 1->2), scenario 2 extracts `LoopGroup` event durs; it prints the loop count, total time, and average per-loop time, and prints `test pass`/`test fail` according to the extraction result.

## Build and Run

Perform the following steps in the sample root directory to build, collect, and run the sample. This sample supports only the NPU run mode.

- Configure environment variables

  ```bash
  source ${install_path}/cann/set_env.sh
  ```

- Run the sample

  ```bash
  bash run.sh                        # Scenario 1 ReadMem2Mem: read(ch, local, remote) for latency/bandwidth
  CCU_API=WriteMem2Mem bash run.sh   # Scenario 1 with another Mem2Mem primitive
  SCENARIO_NUM=2 bash run.sh         # Scenario 2 ReadMem2Buf: read(ch, ccu_buffer, remote) loop_group for bandwidth
  SCENARIO_NUM=2 CCU_API=LocalBuf2Mem bash run.sh # Scenario 2 with another ccu_buffer primitive
  ```

- Build options

  | Option | Possible values | Description |
  | --- | --- | --- |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` | NPU architecture for the Ascend 950PR&950DT series products. The default value is `dav-3510` (msprof collection currently supports `dav-3510` only) |
  | `SCENARIO_NUM` | `1`/`2` | Measurement mode: 1 mem2mem primitives with serialized probes (latency/bandwidth), 2 ccu_buffer primitives with a loop_group of 16 concurrent clones (bandwidth). The default value is `1` |
  | `CCU_API` | see the API list above | Measured primitive: scenario 1 takes the Mem2Mem family (default `ReadMem2Mem`), scenario 2 takes the ccu_buffer family (default `ReadMem2Buf`); a family/scenario mismatch aborts with an error |
  | `CCU_PROF_REPEAT` | Positive integer | Number of measured-op iterations for scenario 1 (injected at compile time), `100` by default; not used by scenario 2 |
  | `CCU_PROF_BYTES` | Positive integer | Bytes to move (`1048576` by default): per-transfer length for scenario 1, and the transfer window covered by the 16 concurrent clones for scenario 2 (remote for the Read/Write family, local for the Local family) |

  Except for `CMAKE_ASC_ARCHITECTURES`, which is passed as a CMake variable, all options can be overridden via same-named environment variables at run.sh. Build and profile data directories are separated per scenario and API (`build-s<N>_<API>`, `prof_data_s<N>_<API>`).

- Expected result

  The console output contains the per-die CCU instance resource counts, the measured transfer scale, the three summary statistics, and `test pass`. Scenario 1:

  ```text
  ccu_prof_probe: ccu ins on die 0, res: ADDRESS=400 LOOP=16 CCU_BUF=1536 VARIABLE=400 EVENT=48 CCU_THREAD=2
  ccu_prof_probe: scenario 1 [ReadMem2Mem]: 1048576 bytes x 100 repeats done.
  循环次数: 100
  interval_us 总耗时: 12345.6
  平均单次循环耗时: 123.456
  test pass
  ```

  Scenario 2:

  ```text
  ccu_prof_probe: ccu ins on die 0, res: ADDRESS=400 LOOP=16 CCU_BUF=1536 VARIABLE=400 EVENT=48 CCU_THREAD=2
  ccu_prof_probe: scenario 2 [ReadMem2Buf]: 1048576 bytes via 16 concurrent clones done.
  循环次数: 1
  interval_us 总耗时: 2972.0
  平均单次循环耗时: 2972.0
  test pass
  ```

  The collected trace JSON is located under `prof_data_s<N>_<API>/PROF_*/mindstudio_profiler_output/`; for per-pair probe details (scenario 1) or a trace copy with marker lanes, run `python3 ccu_marker.py <trace.json> [-o markers.json | --mark-trace]` manually.

## Latency and Bandwidth Calculation

- Scenario 1 (probe mode): interface latency = `average per-loop time` (issue + transfer + completion confirmation of one measured call; no cross-card leg for the Local family); bandwidth = `CCU_PROF_BYTES / average per-loop time`.
- Scenario 2 (loop_group mode): full-window concurrent transfer time = the `dur` of the `LoopGroup` event (the `average per-loop time` in the summary); bandwidth = `CCU_PROF_BYTES / LoopGroup event dur` (the Local family measures local-window transfer bandwidth).
- Bandwidth sweep: run the sample with a series of increasing `CCU_PROF_BYTES` values (for example 512KB/1MB/2MB/4MB), compute the bandwidth at each size with the formulas above, and observe how bandwidth saturates with size. Note that scenario 2 requires the window to be divisible by 16, and by 512KB (16 x 32KB) when above 512KB (512KB, 1MB, 2MB, and 4MB all qualify).

## Notes

- At least two NPUs are required to run the sample; a single-NPU environment supports compilation verification only (`BUILD_ONLY=1 bash run.sh`).
- Set `HCCL_OP_EXPANSION_MODE=CCU_SCHED` before running the sample (run.sh sets it by default).
- Scenario 2 split constraint: `CCU_PROF_BYTES` must be divisible by 16, and by 512KB when above 512KB; otherwise the sample prints an error and exits (the default 1MB satisfies the constraint).
- In the scenario 1 trace, the mask=0x6 Wait is the pre-synchronization wait and the mask=0x4 Wait is the per-transfer completion wait; neither counts toward the measured interval. Wait events without a Mask field are background events from the reporting layer and are skipped automatically by `ccu_marker.py`; the rank1 source lane has no Mask-bearing Wait, as expected.
- The scenario 2 trace has no mask 1/2 probes (`event_wait` inside a loop body produces no type15 markers); timing comes from the type16 `LoopGroup` event. See "Latency and Bandwidth Calculation" above for the statistics of both scenarios.
