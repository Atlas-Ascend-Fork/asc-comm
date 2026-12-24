# WORK QUEUE WRITE/READ Sample

## Overview

This sample demonstrates how to submit WQEs directly to the SQ from an AIV Kernel to perform point-to-point one-sided communication between multiple NPUs. The sample adopts a multi-rank
symmetric execution model: each rank calls `asccomm_work_queue::write_nbi` and `asccomm_work_queue::write_value_nbi` once for each of the other ranks, then calls `asccomm_work_queue::read_nbi`
once on each peer's send region and `asccomm_work_queue::read_reduce_nbi` once on each peer's reduce source region (element-wise uint32 SUM reduction),
and waits for the WQEs of each peer with `asccomm_work_queue::drain`. The Host side prepares the communication domain, registers memory, and creates the URMA channels; the data plane
does not require Host involvement for each operation. Each rank then verifies the received and read-back data, and the parent process finally aggregates the results of all ranks.

## Supported Products and CANN Software Versions

| Product | CANN Software Version |
| --- | --- |
| Ascend 950PR&950DT products | >= CANN 9.3.0 |
| Ascend 960DT products | >= CANN 9.3.0 |

## Directory Structure

```text
01_asccomm_work_queue_urma
├── CMakeLists.txt          // CMake build file
├── asccomm_work_queue.asc   // Host resource setup, AIV Kernel-side asccomm_work_queue calls, and shared definitions
├── README.md               // Chinese sample documentation
└── README_en.md            // English sample documentation
```

## Sample Description

### Functionality Description

Each rank writes a block of local data into the receive slot of every other rank, and writes an identifier value to a separate marker address; meanwhile it reads back a block of data
from each peer's send region into a local read result slot, and reduces each peer's reduce source region into a local reduce result slot with element-wise uint32 reduction
(the slot is pre-filled by the Host with an initial value, so the result is the initial value combined with the source data by the selected op). On the Kernel side,
`asccomm_peer<COMM_PROTOCOL_UB_CTP>` and `asccomm_work_queue<COMM_PROTOCOL_UB_CTP>` are used to build and submit WQEs directly: for each peer it calls the interfaces
selected by the mode argument in turn — `write_nbi` (moves 256 bytes of data), `write_value_nbi` (writes an 8-byte marker), `read_nbi` (reads back 256 bytes), and
`read_reduce_nbi` (reduces 64 uint32 elements with the op selected by `--reduce-op`, SUM/MAX/MIN) — then waits for all WQEs of that peer to complete with `drain`. After all
ranks' WQEs land, each rank checks the received data slots and markers, as well as the local read/reduce result slots, against the agreed values per the mode.

### Sample Specifications

| Item | Description |
| --- | --- |
| Communication Mode | Many-to-many point-to-point communication in which all ranks read from and write to each other |
| Communication Protocol | `COMM_PROTOCOL_UB_CTP` |
| Communication Engine | `COMM_ENGINE_AIV` |
| Invocation Method | `asccomm_work_queue::write_nbi`/`write_value_nbi`/`read_nbi`/`read_reduce_nbi`/`drain` within an AIV Kernel |
| Test Modes | Single-interface modes `write`, `write_value`, `read`, `read_reduce`, and the all-interface mode `all` (default); the mode mechanism matches [04_simt_asccomm_urma](../../asccomm/04_simt_asccomm_urma/README_en.md) |
| Configurable Option | Reduction op (`--reduce-op`), only meaningful for modes that include a reduce interface, default `sum` |
| Supported Rank Count | 2 to 16, not exceeding the number of available NPUs |

### Implementation Flow

1. The executable directly launches all rank processes (in-process fork, see `examples/aicore/utils/process_manager.h`);
   ranks exchange root info through the TCP control channel specified on the command line (`examples/aicore/utils/rank_sync.h`) and
   create the communication domain.
2. Each rank prepares the data to send, the reduce source region data, and the initial values of the reduce result slots, registers the communication memory,
   and builds a `COMM_PROTOCOL_UB_CTP` channel description for every peer, then creates the channels.
3. Each rank writes all work queue handles into a device-side table and downloads a per-peer context: the local buffer address, the remote data
   slot address, the remote marker address and marker value, plus the remote source addresses and local result slot addresses for read/read_reduce.
4. After all channels are established, the kernel is launched; on the Kernel side it calls `write_nbi`, `write_value_nbi`, `read_nbi`, and `read_reduce_nbi`
   for each peer in turn per the mode, and waits for completion with `drain`.
5. Each rank reads back the communication buffer, verifies the data slots and markers written by all peers plus its local read/reduce result slots, and the parent process reports the overall result.

## Compilation and Execution

Follow the steps below in the root directory of this sample to compile and run it. This sample only supports NPU execution mode.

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

  Execute the following commands in the sample directory. The executable internally forks all rank processes, so it can be run directly. Besides the
  required control channel address and rank count, an optional mode argument selects the interfaces to test:

  By default the sample drains explicitly. Configure CMake with `-DASCCOMM_EXAMPLE_AUTO_POLL_CQ=ON` to drain both writes inside the final inline write after ringing the SQ doorbell. Both modes verify the peer data and marker.

  ```bash
  mkdir -p build
  cd build
  # For Ascend 960DT, replace dav-3510 with dav-9201 in the CMake command.
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  make -j
  # Run all interfaces by default (mode=all)
  ./asccomm_work_queue tcp://127.0.0.1:29627 <rank_num>
  # Test only read_reduce with MAX reduction
  ./asccomm_work_queue tcp://127.0.0.1:29627 <rank_num> read_reduce --reduce-op max
  ```

- Launch parameter description

  | Parameter | Default | Description |
  | --- | --- | --- |
  | `<ip:port>` | None | Control channel address (`tcp://ip:port` format) that rank 0 listens on, used for root info exchange and Host-side barriers; use different ports when running multiple instances in parallel |
  | `<rank_num>` | None | Number of ranks to launch; must be in the range `2-16` and not exceed the number of available NPUs |
  | `[mode]` | `all` | Interfaces to test; one of `write`/`write_value`/`read`/`read_reduce`/`all`; an unrecognized mode is rejected directly instead of silently falling back |
  | `--reduce-op` | `sum` | Reduction op used by `read_reduce_nbi`; one of `sum`/`max`/`min`; only meaningful for modes that include a reduce interface, and explicitly passing it with a non-reduce mode is rejected |

- Build options description

  | Option | Allowed Values | Description |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu` (default) | Execution mode; this sample only supports NPU execution |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` / `dav-9201` | Use `dav-3510` (default) for Ascend 950PR&950DT and `dav-9201` for Ascend 960DT. |
  | `ASCCOMM_EXAMPLE_AUTO_POLL_CQ` | `OFF` (default), `ON` | With `OFF`, the sample calls `drain()` after publishing the batch. With `ON`, the final inline write rings the SQ doorbell and polls for completion of both the data write and the marker write. |

- Expected output

  After a successful two-card run, each rank prints a verification message and the parent process finally outputs:

  ```text
  [rank 0] asccomm_work_queue mode=all verified for 1 peer(s) | PASS
  [rank 1] asccomm_work_queue mode=all verified for 1 peer(s) | PASS
  RESULT | Example=asccomm_work_queue Mode=all | Status=PASS
  ```

  The mode in the PASS line is the interface mode actually executed and verified. A `Status=FAIL` in the parent-process output or an error from any rank means that
  this work queue read/write, reduction, or data verification did not pass.

## Notes

- Running the sample requires at least 2 NPUs; a single-card environment only supports compilation verification.
- The rank count must not exceed the number of available NPUs, and the running user must have device access permission.
- The sample only supports single-node multi-card execution; cross-node multi-machine execution is not supported.
- Compilation depends on the CANN ASC CMake capability and links against the CANN `hcomm` library.

## Queue operations

For each peer, the kernel constructs the SIMD queue from the channel table, then binds its 128-byte WQE staging buffer with set_wqe_buff(wqe_buf, EVENT_ID0). It posts a payload WRITE and an inline 64-bit marker, then drains before advancing to the next peer.

[write_nbi](../../../../docs/zh/api/aicore/asccomm_work_queue/write_nbi.md)
