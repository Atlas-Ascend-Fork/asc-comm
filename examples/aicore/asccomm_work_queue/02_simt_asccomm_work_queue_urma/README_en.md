# SIMT WORK QUEUE Sample

## Overview

This sample demonstrates work queue point-to-point communication from an AscendC SIMT Kernel through the `asccomm_work_queue/asccomm_work_queue_simt.h` interface. The warp-level `write` mode uses the contiguous-source interface and `write-sge` uses the multi-SGE interface. The `read` and `faa` modes exercise `read_nbi` and `atomic_faa_nbi`.

The Kernel side resolves queue and remote metadata directly from the GM work queue table through the `asccomm_peer` and `asccomm_work_queue` interfaces and submits data-plane communication tasks. Both WRITE modes move the same compile-time SGE count of data, so `write` and `write-sge` can be compared directly.

Both WRITE modes build the WQE, write the SQ, and publish the DWQE within one `write` call. After `write` returns, the warp calls the cooperative `drain` interface to wait for completion.

This is a point-to-point verification: `<nranks>` may be >= 2, but only rank 0 (sender) and rank 1 (receiver) establish channels and run; the remaining ranks print `SKIP` and exit without joining the communicator.

## Supported Products and CANN Versions

| Product | CANN Version |
| --- | --- |
| Ascend 950PR&950DT products | >= CANN 9.3.0 |
| Ascend 960DT products | >= CANN 9.3.0 |

## Directory Structure

```text
02_simt_asccomm_work_queue_urma
├── CMakeLists.txt          // Build project file
├── simt_work_queue.asc          // Host-side communicator, memory registration, and verification flow
├── op_kernel.cpp           // Kernel-side asccomm_work_queue calls
├── simt_work_queue_common.h     // Definitions shared by host and kernel
├── README.md               // Chinese README
└── README_en.md            // English README
```

## Sample Description

### Functionality Description

The sample provides four warp-level test modes, all of which can be run sequentially through `all` (default):

| Mode | Description |
| --- | --- |
| `write` | A warp calls the contiguous-source WRITE interface |
| `write-sge` | A warp calls the multi-SGE WRITE interface; each SGE covers one slot |
| `read` | Rank 0 reads four remote slots and checks the local results. Rank 1 checks the source buffer. |
| `faa` | Rank 0 fetches the old values while adding to four remote slots. Rank 1 checks the updated values. The four operations use `uint64_t`, `int64_t`, `uint32_t` and `int32_t`. |

**Correctness and stress verification**: for WRITE, in every round rank 0 launches the kernel once, and the receiver verifies all slots (slots outside the written range must stay zeroed) and then zeroes the target buffer before the next round. Therefore `--iterations N` is also the number of repeated stress rounds on the same channel/SQ, and a later round that fails to submit cannot be masked by earlier results.

In READ and FAA modes, each round submits two immediate requests, draining after each one.
The warp then posts two deferred requests, publishes them with `ring_doorbell`, and drains
the tail CQE. Rank 0 checks the local buffer, rank 1 checks the remote buffer, and the
buffers are restored to their initial state for the next round.

### Specifications

| Item | Description |
| --- | --- |
| Communication mode | SIMT point-to-point communication: rank 0 submits requests to rank 1 |
| Communication protocol | `COMM_PROTOCOL_UB_CTP` |
| Invocation | asccomm_work_queue interfaces called directly inside the SIMT Kernel |
| Test modes | `write`, `write-sge`, `read`, `faa`, `all` (default) |
| Supported ranks | Any >= 2 (rank 2 and above do not participate) |

### Implementation Flow

1. The executable directly launches all rank processes (in-process fork, see `examples/aicore/utils/process_manager.h`);
   rank 2 and above exit immediately, while rank 0 and rank 1 exchange root info over the TCP control channel
   specified on the command line (`examples/aicore/utils/rank_sync.h`) and create the communicator.
2. Rank 0 and rank 1 each register `send_buf` and `recv_buf`, create a UB_CTP channel, and write the channel
   handle into a device-side work queue table for the kernel to resolve.
3. In correctness mode the kernel is launched round by round; each round goes through the `written`/`checked`
   barriers. In WRITE modes the sender waits for its WQEs to land, and the receiver verifies and re-zeroes the buffer
   before the next round is released. In READ and FAA modes, rank 0 checks the local result buffer and rank 1 checks
   and restores its remote buffer.
4. The receiver verifies every slot of `recv_buf` against the expected values and outputs PASS/FAIL; the parent
   process aggregates the results of all modes.

## Compilation and Execution

Perform the following steps in the root directory of this sample to compile and run it. This sample supports NPU run mode only.

- Configure environment variables

  The sample builds against the asc-comm headers installed into the CANN directory. If they are not yet installed, first generate and install the development
  verification run package from the repository root. For parameter details, see [`docs/en/compilation/build_and_test.md`](../../../../docs/en/compilation/build_and_test.md):

  ```bash
  bash build.sh --pkg
  ./build_out/cann-asc-comm_9.3.0_linux-<arch>.run --full
  ```

  Then load the CANN environment variables:

  ```bash
  source ${install_path}/cann/set_env.sh
  ```

  > **Note:** `${install_path}` is the CANN package installation directory. If no installation directory is specified, the default is `/usr/local/Ascend`.

- Run the sample

  Execute the following commands in the sample directory. The executable internally forks all rank processes, so it can be run directly:

  ```bash
  mkdir -p build
  cd build
  # For Ascend 960DT, replace dav-3510 with dav-9201 in the CMake command.
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  make -j
  ./simt_work_queue tcp://127.0.0.1:29628 2
  ```

  A single mode can also be run to avoid a failing case polluting the SQ/CQ state of subsequent cases (each mode uses its own process group and they do not affect each other):

  ```bash
  ./simt_work_queue tcp://127.0.0.1:29628 2 write
  ./simt_work_queue tcp://127.0.0.1:29628 2 write-sge
  ./simt_work_queue tcp://127.0.0.1:29628 2 read
  ./simt_work_queue tcp://127.0.0.1:29628 2 faa
  ```

  Stress verification:

  ```bash
  # Repeat the check 100 times on the same channel/SQ
  ./simt_work_queue tcp://127.0.0.1:29628 2 write-sge --iterations 100
  ```

- Launch parameter description

  ```bash
  ./simt_work_queue <tcp://ip:port> <nranks> [all|write|write-sge|read|faa] [options]
  ```

  | Parameter | Default | Description |
  | --- | --- | --- |
  | `<ip:port>` | None | Control channel address (`tcp://ip:port` format) that rank 0 listens on, used for root info exchange and Host-side barriers; use different ports when running multiple instances in parallel |
  | `<nranks>` | None | Number of rank processes to launch; must be an integer >= 2 (only rank 0/1 participate) |
  | `[mode]` | `all` | Test mode, see the sample description; `all` runs all four modes in order; an unrecognized mode is rejected instead of silently falling back |
  | `--iterations` | `1` | Correctness verification rounds per mode |

- Build options description

  | Option | Allowed Values | Description |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu` (default) | Execution mode; this sample only supports NPU execution |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` / `dav-9201` | Use `dav-3510` (default) for Ascend 950PR&950DT and `dav-9201` for Ascend 960DT. |
  | `SIMT_WORK_QUEUE_SGE_NUM` | `12` | Compile-time SGE count for the multi-SGE write mode; the contiguous write moves the same amount of data, range 1 to 12 |
  | `HCOMM_CCE_RES_USAGE` | `OFF` | When enabled, prints the SIMT VF stack and register usage at build time for resource checking without hardware |

- Expected output

  Taking the `write` mode on two cards as an example:

  ```text
  [rank 1] simt_work_queue write iterations 1 PASS
  RESULT | Example=simt_work_queue Mode=write | Status=PASS
  ```

  The sample succeeds when every requested mode prints `PASS` and the final status is `Status=PASS`.

## Notes

- At least two NPUs are required to run the sample; a single-card environment only supports build verification.
- The sample only actually uses rank 0 and rank 1; the remaining ranks print `SKIP` and exit without joining the communicator.
- This sample only supports single-node multi-card execution and does not support multi-node execution.
- The kernel-side write source and target addresses are passed in by the host: the local write source is the
  registered `send_buf` address, and the remote write target is the peer's recv buffer address looked up by tag
  through `HcclChannelGetRemoteMems`.
- The build relies on the CANN ASC CMake utilities and links against the CANN `hcomm` library.

## Migration Notes

- This change removes the SIMT CommRW public header `asccomm/asccomm_simt.h` and compatibility header `hcomm/hcomm_simt.h` without deprecated forwarding stubs; code using `asc::simt::asccomm`, `asc::simt::get_local_buffer_addr`, or `asc::simt::get_remote_buffer_addr` must be migrated.
- Address-resolution migration: the kernel-side `get_local_buffer_addr(channel, send_buf_idx)` becomes the host-side registered `send_buf` address; `get_remote_buffer_addr(channel, recv_buf_idx)` becomes the host-side lookup of the peer's recv buffer address via `HcclChannelGetRemoteMems` by tag (`RECV_BUF_TAG` in this sample); both are passed to the kernel directly as the `local_src`/`remote_dst` arguments of `launch_simt_work_queue`.
- For point-to-point communication in the SIMT execution space, migrate to the AI Core Work Queue interface (`asccomm_work_queue/asccomm_work_queue_simt.h`); for non-SIMT paths, use the SIMD CommRW interface (`asccomm/asccomm.h`).

## Queue operations

The VF initializes the queue from the channel table and uses the second UB buffer for batch state. A 32-lane warp posts a contiguous WRITE in `write` mode or a multi-SGE WRITE in `write-sge` mode, then calls `drain`. In `read` and `faa` modes, the warp posts and drains two immediate requests individually, then publishes two deferred requests with one `ring_doorbell`. A final `drain` verifies that the iteration consumed three CQEs in total.

[write_nbi](../../../../docs/zh/api/aicore/asccomm_work_queue/simt_write_nbi.md)
