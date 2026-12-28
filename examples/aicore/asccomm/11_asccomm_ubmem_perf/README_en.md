# CommRW UB_MEM Read and Write Performance Example

## Overview

This sample uses the HCCL Resource API to establish a UB_MEM channel and obtain the address of the peer HCCL buffer. It uses the MTE on AIV cores to measure read and write latency and bandwidth across devices for different transfer sizes and block counts.

The sample supports single-machine and cross-machine two-device deployments. In single-machine mode, the executable forks rank 0 and rank 1 on Device 0 and Device 1. In multi-machine mode, each machine starts one rank process and specifies its local device ID (for example, Device 0 on both machines). The two ranks must have a `COMM_PROTOCOL_UB_MEM` link.

## Supported Products and CANN Versions

| Product | CANN Software Version |
| --- | --- |
| Ascend 950PR&950DT products | >= CANN 9.3.0 |

## Directory Structure

```text
11_asccomm_ubmem_perf
├── CMakeLists.txt          // Build configuration file
├── ubmem_perf.asc          // Host resource initialization, test execution, and reporting
├── ubmem_perf_kernel.cpp   // AIV data transfer and timing
├── ubmem_perf_def.h        // Definitions shared by the host and kernel
├── README.md               // Chinese sample documentation
└── README_en.md            // English sample documentation
```

## Example Description

### Functions

| `--test-type` | Operation | Data flow | Verified by |
| --- | --- | --- | --- |
| `read` | Rank 0 reads from rank 1. | rank 1 → rank 0 | Rank 0 checks `local_buf` |
| `write` | Rank 0 writes to rank 1. | rank 0 → rank 1 | Rank 1 checks its HCCL buffer destination region |
| `bi_read` | Each rank reads from its peer. | rank 0 ↔ rank 1 | Each rank checks its `local_buf` |
| `bi_write` | Each rank writes to its peer. | rank 0 ↔ rank 1 | Each rank checks its HCCL buffer destination region |
| `all` | Run all four tests in order (default). | — | Same as each type above |

### Data transfer

Each block moves `DataSize` bytes per round. Within a block, data is split into tiles by the UB buffer size specified by `--ub_size`, and one UB buffer is used for GM → UB → GM transfers. `--ub_size` defaults to 32 KiB and ranges from 32 B to 256 KiB. Each tile waits for GM → UB to complete, writes back to GM, and then waits for the writeback to complete. Reads transfer data from the source region of the peer HCCL buffer to a local buffer. Writes transfer data from a local buffer to the destination region of the peer HCCL buffer.

Each rank divides its HCCL buffer equally into source and destination regions. The region capacity is half of the smaller value between the locally visible local and peer HCCL buffer sizes, exchanged over the control channel and agreed on by both ranks. Each rank also allocates a local buffer `local_buf`: it is the landing buffer for reads and the source buffer for writes.

The stride between adjacent blocks is `max(DataSize, 512 B)`, and block `b` accesses `[b × stride, b × stride + DataSize)`. The sample skips configurations where the stride times the block count exceeds the region capacity. Padding is neither transferred nor validated and does not count toward bandwidth.

The sample generates source data based on rank and address. The pattern encodes the full block number and rank in every 32-byte block, so block misalignment and direction errors are detected. After each test, the host checks the payload in the destination buffer byte by byte. Both ranks must pass validation before results are reported. A failure on either rank stops subsequent tests.

### Performance metrics

Each kernel launch starts with `min(100, rounds)` warm-up rounds on every block, followed by `SyncAll` to synchronize blocks on the same device. Each block then uses `GetSystemCycle` to time all `rounds` iterations as `Cycles`, excluding warm-up, host dispatch, and validation.

The host uses the largest `Cycles` among all blocks to calculate the slowest block's average time per round (latency) and the effective bandwidth for this direction. Each round waits for writeback to complete before the next round starts, so the bandwidth is the effective bandwidth of single-buffer serialized transfers. The Ascend 950 system counter runs at 1 GHz.

```text
TotalSize (B) = DataSize × BlockDim
AvgCycles = Cycles / Rounds
SingleCoreTime (us) = AvgCycles / 1000
Bandwidth (GB/s) = TotalSize / SingleCoreTime / 1000
```

Only rank 0 reports unidirectional results. For bidirectional tests, each rank reports its own direction's bandwidth, not the sum of both directions.

### Specifications

| Item | Description |
| --- | --- |
| Communication Mode | Selected by `--test-type`: `read`/`write` (unidirectional, only rank 0 issues) or `bi_read`/`bi_write` (bidirectional, both ranks concurrently); `all` covers all four |
| Invocation Method | HCCL Resource API for UB_MEM channel creation + AIV-side AscendC DataCopy |
| Test Types | `read`, `write`, `bi_read`, `bi_write` |
| Metrics | Per-round latency (`SingleCoreTime`) and effective bandwidth (`Bandwidth`); each round waits for writeback to complete before starting the next round |
| UB Buffer | Single buffer configured by `--ub_size`, range 32 B to 256 KiB |
| Supported Ranks | 2 |
| Deployment | Single machine with two devices or two machines with one device each |
| Data Scale | `DataSize` from 8B to 256MB with `BlockDim × max(DataSize, 512 B)` not exceeding the region capacity; 8B to 128KB by default |

## Build and Run

Perform the following steps in the sample root directory to compile and run the sample. This sample supports NPU run mode only.

- Configure environment variables

  Configure the environment variables according to the CANN development toolkit [installation method](../../../../docs/quick_start_en.md).

  ```bash
  source ${install_path}/cann/set_env.sh
  ```

  > **Note:** `${install_path}` is the CANN package installation directory. If not specified, the default installation directory is `/usr/local/Ascend`.

- Single-machine run with two devices

  Run the following commands in the sample directory. In single-machine mode, the executable internally forks rank 0 and rank 1 on Device 0 and Device 1:

  ```bash
  mkdir -p build
  cd build
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  make -j
  cd ..
  ./build/ubmem_perf tcp://127.0.0.1:29627
  ./build/ubmem_perf tcp://127.0.0.1:29627 -t read,bi_write --block_dim 1,8,16 --exponent-range 10 20
  ./build/ubmem_perf tcp://127.0.0.1:29627 -t bi_read --block_dim 1,8,16 --exponent-range 15 24
  ```

- Cross-machine run with two devices

  When each of two machines has one NPU, start one rank process on each machine. Both processes use the same `<tcp://ip:port>` pointing to the rank 0 machine. Start the rank 0 machine first; rank 1 fails after retries if started first. Both machines must use the same measurement options:

  ```bash
  # Machine A: rank 0 on local Device 0
  ./build/ubmem_perf tcp://<machine_A_IP>:29627 2 0 0 -t all --block_dim 1,8,16 --exponent-range 10 20
  # Machine B: rank 1 on local Device 0
  ./build/ubmem_perf tcp://<machine_A_IP>:29627 2 1 0 -t all --block_dim 1,8,16 --exponent-range 10 20
  ```

- Launch parameter description

  Single-machine mode:

  ```bash
  ./build/ubmem_perf <tcp://ip:port> [options]
  ```

  Cross-machine mode:

  ```bash
  ./build/ubmem_perf <tcp://ip:port> <rank_size> <rank> <device> [options]
  ```

  | Parameter | Default | Description |
  | --- | --- | --- |
  | `<tcp://ip:port>` | None | Control channel address that rank 0 listens on, used for root info exchange and Host-side barriers; in cross-machine mode, use the IP and port of the rank 0 machine; use different ports when running multiple instances in parallel |
  | `<rank_size>` | None (cross-machine mode only) | Total number of ranks; fixed to 2 in this sample |
  | `<rank>` | None (cross-machine mode only) | Rank ID of this process, 0 or 1 |
  | `<device>` | None (cross-machine mode only) | Local device ID; both machines may use the same device ID |
  | `--exponent-range` | `3 17` | Data size exponent range of one block (`DataSize` = 2^exp, both ends included; supported range 3-28, default 3 17, i.e. 8B-128KB) |
  | `--exponent` | None | Single exponent (equivalent to `--exponent-range exp exp`, runs one case only) |
  | `-t`/`--test-type` | `all` | Test types to measure: `all` or `read`/`write`/`bi_read`/`bi_write` separated by commas; for `read`/`write` only rank 0 issues, for `bi_read`/`bi_write` both ranks issue |
  | `--block_dim` | `1` | AIV core count per initiator, from 1 to 64. Separate multiple values with commas. |
  | `--ub_size` | `32768` | UB buffer size in bytes used to split tiles; range 32 to 262144 |
  | `--rounds` | `1000` | Timed iterations per case (warm-up is fixed to `min(100, rounds)` and is not exposed) |

- Build options description

  | Option | Allowed Values | Description |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu` (default) | Run mode; this sample supports NPU execution only |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` | NPU architecture, corresponding to Ascend 950PR&950DT products |

- Expected output

  The log order may vary due to multi-process concurrency, and the values depend on the environment. One `PERF_DATA` line is printed for each combination of test type, data size, and block count. `DataSize/B` is the data size of one block, `UBBytes` is the UB buffer size in bytes, `TotalSize/B` is the total bytes moved in one round, and `Direction` is `uni` or `bi`, for example:

  The following values illustrate the output format and are not benchmark results.

  ```text
  PERF_DATA | Rank=0 | API=read | DataSize/B=4096 | BlockDim=1 | UBBytes=32768 | TotalSize/B=4096 | Direction=uni | Rounds=1000 | Cycles=2100000 | AvgCycles=2100.0000 | SingleCoreTime/us=2.100000 | Bandwidth/GB/s=1.9505
  [rank 0] case=4096B op=read direction=uni block_dim=1 validation: PASS
  PERF_DATA | Rank=0 | API=write | DataSize/B=131072 | BlockDim=8 | UBBytes=32768 | TotalSize/B=1048576 | Direction=bi | Rounds=1000 | Cycles=31000000 | AvgCycles=31000.0000 | SingleCoreTime/us=31.000000 | Bandwidth/GB/s=33.8250
  [rank 0] case=131072B op=write direction=bi block_dim=8 validation: PASS
  RESULT | Example=ubmem_perf | Status=PASS
  ```

  Only ranks with `PERF_DATA` rows write `perf_data_rank<rank>.csv` in the running directory. If all tests are unidirectional, only rank 0 writes a CSV file. In cross-machine mode, each rank process outputs its own logs, `PERF_DATA`, and `RESULT` lines; for bidirectional tests, both machines write CSV files in their own working directories, so collect both files. The sample succeeds when the `RESULT` line is `PASS` and the validation of every case is `PASS`.

## Notes

- Running the sample requires two NPUs in total (two devices on one machine or one device on each of two machines); a single-card environment supports compilation verification only.
- Single-machine mode requires Device 0 and Device 1 to be available; cross-machine mode requires a valid local device ID on each machine. A `COMM_PROTOCOL_UB_MEM` link must exist between rank 0 and rank 1. The message `no UB_MEM link found` means that no `COMM_PROTOCOL_UB_MEM` link is available between the two ranks.
- In cross-machine mode, both machines must use the same `<rank_size>` and `<tcp://ip:port>` (pointing to the rank 0 machine), `<rank>` must cover 0 and 1 without duplicates, and the measurement options must match.
- The `<tcp://ip:port>` control channel is used only for `HcclRootInfo` exchange and Host-side synchronization; it does not select the HCCL data link.
- `--block_dim` must not exceed 64 or the available AIV core count on the initiating device.
- `--ub_size` must be in the range 32 B to 256 KiB.
- Compilation depends on the CANN ASC CMake capability and links against the CANN `hcomm` library.
