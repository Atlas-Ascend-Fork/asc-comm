# SIMT Work Queue API Performance Sample

English | [简体中文](./README.md)

## Overview

This sample measures submission latency and end-to-end bandwidth for SIMT work queue writes.
Both ranks write to each other concurrently and validate the data they receive. Each rank
reports its own results. By default, the sample runs both suites. Use `--lat-only` or
`--bw-only` to run one suite at a time.

## Supported products and CANN versions

| Product | CANN version |
| --- | --- |
| Ascend 950PR and 950DT series | 9.3.0 or later |
| Ascend 960DT series | 9.3.0 or later |

## Files

| File | Purpose |
| --- | --- |
| `CMakeLists.txt` | Configure ASC compilation and linking and locate the asc-comm headers. |
| `README.md`, `README_en.md` | Provide instructions in Chinese and English. |
| `simt_work_queue_api_perf.asc` | Set up communication, generate cases, cap rounds, validate data, and report results. |
| `op_kernel.cpp` | Query queue parameters and run warmup and timed operations. |
| `simt_work_queue_api_perf_def.h` | Define constants and structures shared by the host and device. |

## Sample description

### Configurations and measurements

| Posting mode | Publication mode | Latency cases per configuration | Bandwidth cases per configuration |
| --- | --- | ---: | ---: |
| thread (lane 0 posts, the warp publishes) | final | 7 | 26 |
| warp (32 threads) | inline, final | 12 | 77 |
| group (128 threads, 4 warps) | final | 12 | 77 |

Each rank runs 43 latency cases and 257 bandwidth cases across the four configurations.
Ringing the doorbell requires at least 16 active lanes. Inline publication also limits
the participating threads to one warp.

- **thread/final** launches 32 threads. Only lane 0 posts requests, one per round.
  At the end of the batch, lane 0 broadcasts the posting result. On success, the warp
  rings the doorbell once and waits for completion. The latency measurement includes
  the broadcast. This mode skips SGE cases and measures bandwidth only for contiguous writes.
  Compare this mode with warp/final at the same payload size to measure
  the effect of filling work queue entries (WQEs) cooperatively.
- **warp** posts one request per round. **group** posts four, one per warp. Only these
  two posting modes support the scatter-gather element (SGE) overload of `write_nbi`.
- **Latency** covers `write_nbi` and `write_with_notify_nbi` at 8 B and 1 MiB,
  `write_nbi` with 1, 2, 4, 8, or 12 SGEs of 4 KiB each, and `write_value_nbi`
  with 4, 8, or 16 B values.
- **Bandwidth** covers contiguous `write_nbi` and its 4-SGE and 12-SGE variants.
  The total payload per request doubles from 8 B to 256 MiB. The sample divides the
  payload evenly and assigns each remaining byte to a different SGE, starting with
  the first. The 12-SGE sweep starts at 16 B so every SGE has at least one byte.

Each case starts with a warmup. The latency window includes the posting loop and the
final group synchronization so that all warps finish posting before timing stops.
In inline mode, each request rings the doorbell inside the window. In final mode,
the batch rings the doorbell once after timing stops. Both latency modes exclude
the final `drain()`. The bandwidth window includes posting, publication, and `drain()`.

Latency cases request 1,000 rounds. Bandwidth cases request 1,000 rounds below 1 MiB
and 10 rounds at 1 MiB and above. The host limits latency rounds and final-mode
bandwidth rounds to the send queue (SQ) capacity. Warmup runs up to 100 rounds,
subject to the requested round count and SQ capacity.

After channel setup, each rank runs one query kernel outside the timing windows to read
the SQ depth, initial cursors, and `num_slots` for each operation. Latency and final-mode
bandwidth rounds are capped at `(sqDepth - 2) / BBPerRound`, rounded down. Final mode
reserves two BBs per batch for publication. Inline mode counts two additional BBs per
request and can reclaim completed requests during reservation in bandwidth runs.

### Data validation

Each rank registers 2304 MiB + 64 B. The buffer contains a 256 MiB read-only source,
two 1 GiB destination regions for warmup and measurement, and two sets of four
8 B notification flags. Source words vary by rank and word offset to expose SGE ordering errors.

Before each launch, the host clears the measured destinations and any notification flags
used for measurement. Each warp reuses its own destination across rounds. The
`--solo-sge8` run keeps latency and bandwidth results in separate regions.
Outside the timing windows, the host checks the final contents for each warp and phase.
It checks every byte for payloads up to 1 MiB and samples five 4 KiB pages for larger
payloads. Even a full comparison cannot verify every round. The host samples the
source region at the end of the run.

## Build and run

### Set up the environment

From the repository root, load CANN. Adjust the default `install_path` if needed.

```bash
install_path=/usr/local/Ascend
source "${install_path}/cann/set_env.sh"
```

You can build the sample separately. It uses `examples/aicore/utils` from this repository
and asc-comm headers that provide SIMT `num_slots`. If matching headers are missing,
run `bash build.sh --pkg` at the repository root to generate local build artifacts.
See [Build and test](../../../../docs/en/compilation/build_and_test.md).

### Build and run the sample

```bash
cd examples/aicore/asccomm_work_queue/04_simt_asccomm_work_queue_perf
mkdir -p build
cd build
# For Ascend 960DT, replace dav-3510 with dav-9201 in the CMake command.
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j8
```

CMake searches the explicit include directory first, then the CANN installation, then
the repository build output. If the installed headers are outdated, append
`-DASC_COMM_INCLUDE=../../../../../build/package/asc-comm/payload/asc/include/comm_api/aicore`
to the CMake configuration command above.

Run one of the following commands from the sample's `build` directory. The endpoint is followed
by the rank count (always 2) and the physical device IDs for ranks 0 and 1, respectively.
For example, replace `2 0 1` with `2 2 3` to use devices 2 and 3.

```bash
./simt_work_queue_api_perf tcp://127.0.0.1:29629 2 0 1
./simt_work_queue_api_perf tcp://127.0.0.1:29629 2 0 1 --lat-only
./simt_work_queue_api_perf tcp://127.0.0.1:29629 2 0 1 --bw-only
```

### Verify the results

Each `PERF_DATA` line identifies the rank, API, configuration, metric, payload size,
round count, and cycle count. `Threads` counts posting threads and `PublishThreads`
counts the threads participating in publication. Single-thread posting appears as
`Coop=thread | Threads=1 | PublishThreads=32 | Commit=final`.

Each rank queries the vector core frequency once at startup and estimates elapsed
microseconds as `Cycles / ClockMHz`. If the frequency is unavailable, that rank warns
once and reports only raw `Cycles` alongside case metadata. Testing and validation continue.
Bandwidth counts only the bytes sent by that rank. In group mode, `AvgPost` averages over
`Rounds × 4` requests. The average cycle count per round is `Cycles / Rounds`. Only
`Metric=bw` includes the wait for completion. When all selected cases and data checks
pass, the program prints `RESULT | Example=simt_work_queue_api_perf | Status=PASS`.

## Run group/final with eight SGEs

From the sample's `build` directory, use `--solo-sge8` to run only the 32 KiB case with eight
4 KiB SGEs. The optional positive integer sets the requested rounds for both metrics.

```bash
# 100 warmup rounds and 1,000 rounds per metric
./simt_work_queue_api_perf tcp://127.0.0.1:29715 2 0 1 --solo-sge8

# 10 rounds each for warmup, latency, and bandwidth
./simt_work_queue_api_perf tcp://127.0.0.1:29716 2 0 1 --solo-sge8 10
```

Each of the four warps posts one WRITE per round. The group publishes once per phase.
Check `Warmup`, `LatRounds`, and `BwRounds` in `DIAG_CASE` for the actual round counts
after the SQ capacity limit. `AB_TARGET` reports the initial SQ and completion queue
(CQ) cursors. An HCCL error before `AB_TARGET` means the case has not started.
`AB_RESULT` reports each rank's result.

If the first `drain()` in the latency or bandwidth phase fails after all preceding
steps succeeded, solo mode waits once more for the same completion without posting
another WQE or ringing the doorbell again. The first failure still fails the case.
A latency drain failure on this path skips the bandwidth phase.
In `DIAG_RESULT`, `RetryDrain=0` means the second wait succeeded, `-1` means it failed,
and `1` means the sample skipped the retry.
Omit all mode flags to run the full suite.

## Notes

- Use two idle devices that can establish a UB_CTP channel. A host without NPUs can only verify compilation and linking.
- A warmup failure stops the test. Only solo SGE8 waits a second time to diagnose an initial drain timeout.
