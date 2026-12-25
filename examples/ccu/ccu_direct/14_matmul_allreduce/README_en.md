# CCU Custom Compute MatMul + AllReduce Performance Sample

## Overview

This sample demonstrates how to execute MatMul computation on AICore and use the computation results as input to perform AllReduce through CCU direct launch (`<<<>>>`), implementing compute/communication fusion.

- Inputs `A[M,K]` and `B[K,N]` are `half`, output `C[M,N]` is `float32`; `B` is stored transposed as `B^T[N,K]`.
- K is split by rank: `KLocal = KK / rankSize`, where `rankSize` is determined by visible NPU devices.
- Compute is split across cores along N (`SINGLE_CORE_N = NN / 8`); M is covered by one core along M (`SINGLE_CORE_M = MM`).
- `tempGm` uses ping-pong double buffering: only `PP_NUM * BASE_M * NN * sizeof(float)` is allocated.

## Supported Products and CANN Versions

| Product | CANN Version |
| --- | --- |
| Ascend 950PR&950DT series products | >= CANN 9.1.0 |

## Directory Structure

```text
14_matmul_allreduce
├── CMakeLists.txt    // CMake build file
├── README.md         // Chinese sample description
├── README_en.md      // English sample description
├── run.sh            // One-step build-and-run script
├── main.asc          // Host flow
├── data_utils.h      // File I/O and slice reader utilities
├── matmul_kernel.h   // MatMul kernel implementation and CcuMappedAddrs
├── allreduce_kernel.h // CCU AllReduce kernel implementation
└── scripts
    ├── gen_data.py   // Input and golden data generator
    └── verify_result.py // Result verification script
```

## Sample Description

### Sample Specification

| Item | Description |
| --- | --- |
| Communication mode | CCU AllReduce in an HCCL communication domain |
| Invocation | Direct AICore kernel launch `<<<>>>`, direct CCU kernel launch `<<<>>>` |
| Data type | Inputs A/B are half, output C is float32 |
| Matrix shape | Specified by `M/K/N` parameters; supported scenarios are listed below |
| Supported ranks | Determined by visible NPU devices; must not exceed `CCU_MAX_RANK_SIZE`, and `K` must be divisible by `rankSize` |

Target scenarios (no shape restriction in code):

| Scenario | Bottleneck | Input A shape / dtype | Input B shape / dtype | Output C shape / dtype |
| --- | --- | --- | --- | --- |
| Scenario 1 (default) | Compute-bound (compute time > communication time) | `[4096, 16384]` / `half` | `[16384, 8192]` / `half` | `[4096, 8192]` / `float32` |
| Scenario 2 | Communication-bound (communication time > compute time) | `[4096, 8192]` / `half` | `[8192, 8192]` / `half` | `[4096, 8192]` / `float32` |

Both scenarios share the same M and N, so output and AllReduce communication volume are identical. Scenario 1 has larger K and compute time exceeds communication time; scenario 2 halves K and communication time exceeds compute time.

### Implementation Flow

1. Environment and communication domain initialization
   - Initialize ACL and the HCCL communication domain, query visible NPU devices, and determine `rankSize`.
   - Create one rank per device; read each rank's slice from `input/x1_gm.bin` and `input/x2_gm.bin` according to `KLocal = KK / rankSize` to obtain `A_local[M,KLocal]` and `B^T_local[N,KLocal]`.
2. Data preparation (Host)
   - Allocate `tempGm` (ping/pong buffers, each `BASE_M * NN * sizeof(float)`) and full `outGm` (`MM * NN * sizeof(float)`).
   - Obtain CCU memory tokens for `tempGm` and `outGm`; reserve CKE events: forward ready (reused per buffer and core group) and reverse free (ping/pong).
   - Reserve CCU channels and CCU instance on the HCCL communication domain; assemble `CcuMappedAddrs` (`eventVa[]`, `freeEventVa[]`, `kLocal`) and `CcuAllReduceKernelArg` (channels, addresses/tokens, `eventMask`, etc.).
3. AIC MatMul computation
   - AIC computes `baseM × baseN` sub-tiles, accumulating along K in `baseK` steps, and writes fp32 results to `tempGm` via `Fixpipe`; loop order is `mBlockIdx` (row-block/communication tile) outer, `nBlockIdx` middle, `kBlockIdx` inner.
   - Each row-block covers `BASE_M × NN`; `CopyOut` writes to ping/pong by tile parity: tile `t` writes to `buffer[t & 1]`.
   - Base tiling parameters remain compile-time constants; `kLocal = KK / rankSize` is passed at runtime via `CcuMappedAddrs.kLocal` for GM offsets, `kLoopCount`, and `DataCopy` strides, supporting different `rankSize/KK`.
4. Forward sync (AIC -> CCU)
   - After writing a tile, each N-direction core sets its bit in the corresponding buffer's CKE event (8 cores set bit0..7, mask `0xFF`); CCU waits until all bits are set.
   - `SignalTile` uses `SetFlag/WaitFlag<HardEvent::FIX_S>` for PIPE_S to wait for PIPE_FIX, ensuring `Fixpipe` finishes writing `tempGm` before setting the event.
   - Forward ready events are reused per ping/pong buffer and cleared automatically by `ccu::event_wait`; before reusing a buffer, AIC waits for the reverse free event, so new bits do not collide with unconsumed old bits.
5. Reverse sync (CCU -> AIC)
   - Before reusing a buffer, AIC must wait until CCU finishes reading the previous tile in the same buffer.
   - After the tile's `GroupCopy` and all peer `write_reduce` operations complete, CCU sets the buffer's free event via `ccu::event_record` (when the buffer will still be reused).
   - Before writing a tile (before the first nBlock's `CopyOut`), AIC polls bit0 of the free event Va via `ReadGmBypassDCache` (with `Nop` backoff); after seeing it set, AIC writes the ping/pong buffer. Placing the wait after the first nBlock computation and before its `CopyOut` overlaps sub-tile computation with CCU release.
   - When CCU processes the next tile in the same buffer, after waiting for that tile's forward ready (which proves AIC has read the previous free bit and finished writing), it clears the previous free bit via `event_wait`; the last two tiles do not set free, so state is cleared automatically at round end without Host counter reset.
6. CCU AllReduce (per-tile processing, unrolled at translation time in `__ccu_host__`)
   1. Execute `ccu::event_wait` on each core-group event, waiting for AIC readiness on that buffer.
   2. `GroupCopy`: copy local `tempGm[tile]` to local `outGm[tile]` through MS/ccu_buffer using `loop`/`loop_group`.
   3. `INIT_SYNC`: all ranks synchronize via `notify_record`/`notify_wait` to ensure `outGm[tile]` is initialized.
   4. `write_reduce`: reduce local `tempGm[tile]` into peers' `outGm[tile]` with FP32 SUM, and `event_wait` for all peers to complete.
   5. Release buffer: set the free event via `ccu::event_record` to notify AIC that the buffer can be reused.
   - Finally `outGm` holds the complete `[M,N]` fp32 row-major result; Host copies it to `output/output.bin`.
7. Two-stream launch and multi-round execution
   - Two-stream launch: AIC(matmul) on `streamAic`, CCU(allreduce) on `streamCcu`, running concurrently; synchronize both streams after each round.
   - A non-zero `binary_cache_tag` demonstrates CCU kernel cache hits (registered in the first round, reused afterwards).
8. Result verification and resource release
   - Copy `outGm` back to Host and write `output/output.bin`, print part of the output and golden reference values, and verify with `scripts/verify_result.py`.
   - Destroy the HCCL communication domain, streams, and device memory.

## Build and Run

Run the following steps in the sample root directory to build and run the sample. This sample only supports NPU run mode.

- Configure environment variables

  Configure environment variables according to the CANN installation and enable CCU scheduling mode.

  ```bash
  source ${install_path}/cann/set_env.sh
  export HCCL_OP_EXPANSION_MODE=CCU_SCHED
  ```

  > **Note:** `${install_path}` is the CANN installation directory; the default is `/usr/local/Ascend` if not specified.

- Run the sample

  Run the following commands in the sample directory.

  Scenario 1 (default, compute-bound):

  ```bash
  python3 scripts/gen_data.py
  bash run.sh
  python3 scripts/verify_result.py output/output.bin output/golden.bin
  ```

  Scenario 2 (communication-bound):

  ```bash
  python3 scripts/gen_data.py -M=4096 -K=8192 -N=8192
  bash run.sh -M=4096 -K=8192 -N=8192
  python3 scripts/verify_result.py output/output.bin output/golden.bin
  ```

  > **Note:** `-M/-K/-N` in `run.sh` are compile-time macros; changing shape triggers recompilation. `scripts/gen_data.py` must be rerun with the same arguments to regenerate inputs and golden.

- Build options

  | Option | Values | Description |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu` (default) | Run mode; this sample only supports NPU |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` | Corresponds to Ascend 950PR&950DT series products; default is `dav-3510` |
  | `MATMUL_MM` / `MATMUL_KK` / `MATMUL_NN` | Positive integers | Matrix M/K/N sizes; defaults correspond to Scenario 1, overridable via `run.sh -M/-K/-N` |

- Execution result

  On success, the terminal prints rank file-write information, CCU kernel cache status (`HIT`/`MISS`), and part of the output and golden reference values; `verify_result.py` prints `test pass!` when results are correct.

## Notes

- At least 2 NPUs are required to run the sample; a single-NPU environment supports compilation verification only.
- Set `HCCL_OP_EXPANSION_MODE=CCU_SCHED` before running.
- The sample uses all visible NPU devices; device count must not exceed `CCU_MAX_RANK_SIZE`.
- All N-direction cores of a tile must be simultaneously resident; `NUM_BLOCKS` must not exceed concurrently schedulable AIC cores, otherwise scheduling deadlock may occur.
- Reverse sync uses a free event: CCU sets free, AIC polls it, and CCU clears it after waiting for the next tile's ready; state is cleared at round end. Rerun `gen_data.py` with the same `-M/-K/-N` after changing shape.
