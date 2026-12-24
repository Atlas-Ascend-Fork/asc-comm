# Jetty asccomm_work_queue performance sample

## Overview

This sample measures four interfaces of the Jetty SIMD `asccomm_work_queue` path:

| Interface | Description |
| --- | --- |
| `write_nbi` | Plain write; data comes from local registered memory |
| `read_nbi` | Reads from peer registered memory into local memory; validated after drain |
| `write_value_nbi` | Inline value write (1B / 2B / 4B / 8B / 16B); no local source needed |
| `write_with_notify_nbi` | Writes data and a 64-bit value to the remote notify address on completion |

Each interface supports two commit modes:

| Commit mode | Description |
| --- | --- |
| `inline` | `do_commit=true`, doorbell rung on every post |
| `final` | `do_commit=false`, one `ring_doorbell` at the end of the timed window |

Each interface supports two metrics:

| Metric | Timed window | Purpose |
| --- | --- | --- |
| `lat` | Submission only, no `drain` | Issue latency |
| `bw` | Submission plus `drain` | End-to-end bandwidth |

`--api all` (default) runs `write`, `read` and `notify`. `write_value` has a fixed `DataSize` of `sizeof(T)` (1B / 2B / 4B / 8B / 16B) and does not take part in the exponent length ladder; run it alone with `--api value`.

Both `p2p` (two ranks exchange traffic) and `ring` topologies are supported. Results are printed as `PERF_DATA` rows and gathered by rank 0 into `perf_data.csv`.

## Supported products and CANN versions

| Product | CANN version |
| --- | --- |
| Ascend 950PR&950DT series | >= CANN 9.3.0 |
| Ascend 960DT products | >= CANN 9.3.0 |

## Directory structure

```text
03_asccomm_work_queue_perf
├── CMakeLists.txt
├── asccomm_work_queue_perf.asc
├── asccomm_work_queue_perf_kernel.cpp
├── asccomm_work_queue_perf_def.h
├── README.md
└── README_en.md
```

## Memory layout

Each rank registers 2304MB+8B, shared by all cases and refilled before each case. The proportions match
channel example 12: a 256MB source and 512MB destination regions, so the largest 256MB case uses
only the first half of a destination region:

```text
[0, 256MB)              source: local send source (for write/notify and for the peer read_nbi), filled with 100+rank (int32)
[256MB, 768MB)          write destination
[768MB, 1280MB)         read destination (read_nbi pulls the peer source here)
[1280MB, 1792MB)        write_value destination (first 16 bytes only)
[1792MB, 2304MB)        notify data destination
[2304MB, 2304MB+8B)     notify flag slot
```

## Implementation flow

1. The host parses the command line, builds the communicator, registers memory, and creates AIV channels by topology.
2. Before each case, the initial values are refilled (destination regions cleared, source refilled with the pattern), followed by an all-rank barrier.
3. For each selected interface, the kernel runs warmup (fixed posts + drain), then `lat`, then `bw`; `write_value_nbi` expands over the value widths (1B / 2B / 4B / 8B / 16B), one case per width.
   `read_nbi` uses the recv-direction channel: it reads from the `recv_rank` (upstream in a ring) source region into the local `READ_BASE`. Commit mode (`inline` / `final`) is an independent dimension and combines orthogonally with interface and metric.
4. The `lat` window contains only the post loop; `drain` is outside it. The `bw` window contains posts and `drain`.
5. The kernel reports raw cycles for each interface and metric; the host computes average cycles, single-core time and bandwidth.
6. After each case, the destination data and the notify flag are validated, and all ranks merge the verdict; any failing rank stops the remaining cases.
7. Rank 0 gathers all result rows and writes `perf_data.csv`.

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

  Execute the following commands in the sample directory. The executable internally forks all rank processes, so it can be run directly:

  ```bash
  mkdir -p build
  cd build
  # For Ascend 960DT, replace dav-3510 with dav-9201 in the CMake command.
  cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
  make -j
  # Use a distinct control channel port for each instance when running instances in parallel
  # Default: 2 ranks, all data sizes for write/read/notify
  ./asccomm_work_queue_perf tcp://127.0.0.1:29630 --ranks 2
  # Test write_value_nbi only, covering u8/u16/u32/u64/u128 inline value widths
  ./asccomm_work_queue_perf tcp://127.0.0.1:29630 --ranks 2 --api value
  ```

- Launch argument description

  | Argument | Default | Description |
  | --- | --- | --- |
  | `<ip:port>` | None | Control channel address (`tcp://ip:port` format) that rank 0 listens on, used for root info exchange and Host-side barriers; use different ports when running multiple instances in parallel |
  | `--ranks` | `2` | Number of rank processes to start; must not exceed the number of available NPUs |
  | `--perf_type` | `p2p` | Topology type, either `p2p` or `ring` |
  | `--exponent-range` | `3 17` | Data size range as powers of two (2^exp), 3-28 supported; the default corresponds to 8B..128KB |
  | `--exponent` | None | Run a single data size; mutually exclusive with `--exponent-range` |
  | `--api` | `all` | Interfaces to test: `all`/`write`/`read`/`notify`/`value`; `all` means `write`+`read`+`notify`, and `value` must be run alone |
  | `--commit` | `inline` | Commit mode: `inline` (ring the DB on every post) or `final` (ring the doorbell once at the end of the timing window) |
  | `--metric` | `all` | Metrics to measure: `all`/`lat`/`bw` |
  | `--value_type` | `all` | Inline value width of `write_value_nbi`: `all`/`u8`/`u16`/`u32`/`u64`/`u128` |
  | `--rounds` | `1000` | Timed iterations per case |

- Build options description

  | Option | Values | Description |
  | --- | --- | --- |
  | `CMAKE_ASC_RUN_MODE` | `npu` (default) | Execution mode; this sample only supports NPU execution |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510` / `dav-9201` | Use `dav-3510` (default) for Ascend 950PR&950DT and `dav-9201` for Ascend 960DT. |

- Execution result

  On a successful run, each data size prints a validation message, each interface and metric prints one `PERF_DATA` line, and the final line is:

  ```text
  RESULT | Example=asccomm_work_queue_perf | Status=PASS
  ```

  A `Status=FAIL` line or any rank error means the performance run failed.

## Notes

- At least two NPUs in the same device group are required.
- The `lat` window does not drain, so all `rounds` requests must fit in the SQ; reduce `--rounds` if post fails. `final` mode is subject to the same limit and rings the doorbell once at the end of the window.
- `write_value_nbi` `DataSize` and bandwidth are based on the actual value size (`u8`/`u16`/`u32`/`u64`/`u128` = 1B/2B/4B/8B/16B).
