# AICPU SDMA Performance Test

## Sample Introduction

Measure issue latency and bandwidth for local copy and reduce through the ASCCOMM AICPU C ABI.

`--memory-type` selects the source memory. `device` uses the communicator CCL buffer. `host` explicitly requests 1 GiB hugetlb pages with `mmap(MAP_HUGETLB | MAP_HUGE_1GB)` and falls back to ordinary system-page-aligned memory on failure. Logs identify the actual allocation method. The destination is always local device CCL memory. For peer reads, the testcase registers the mapped device VA with the communicator and passes the registration handle to the operator.

The host memory is mapped with `HcommMemHostMap2Dev`. On Ascend 950 with a PCIe H2D connection this interface registers through `rtHostRegisterByPciAtu` (PCIe ATU), while plain `aclrtHostRegister` bypasses the ATU and returns an address that SDMA cannot decode. The sample loads `HcommMemHostMap2Dev`/`HcommMemHostUnmapFromDev` with `dlopen`. **Testing host memory requires CANN 9.3.0 or a later matching release**; earlier CANN builds do not export these symbols and the sample exits with a missing-symbol error. Device-memory tests do not depend on them.

`--target` selects where the host memory lives: `local` reads the local host memory into the local device through `asccomm_local_copy_on_thread` without peer channels, while `peer` reads the peer host memory through `asccomm_read_on_thread` and requires at least two NPUs.

`mte` is a retained CLI name for AICPU plain pointer reads/writes, not AIV MTE instructions. Logs and CSV use `aicpu_direct_read`. All modes still use the multi-rank control plane and require at least two visible NPUs. The sample validates timing records, not copied data; a successful run alone does not prove data correctness.

`--memory-type host` does not support `-t reduce`; the combination is rejected by the CLI and by the operator entry. With host memory, `all` runs the host access selected by `--target`. `mte` times a synchronous whole-batch read/write and therefore requires `--drain`; its time must not be compared directly with SDMA API issue latency.

| Test type | AICPU interface |
| --- | --- |
| `copy` | `asccomm_local_copy_on_thread` |
| `reduce` | `asccomm_local_reduce_on_thread` |
| `all` | Run `copy` followed by `reduce` |

`reduce` uses `INT32 + SUM`. The source and destination are initialized to `rankId + 1`, so one reduction produces `2 × (rankId + 1)`.

## Directory Layout

```text
sdma_perftest/
├── CMakeLists.txt
├── inc/
│   ├── asccomm_custom_sdma_perftest.h
│   └── common.h
├── op_host/sdma_perftest.cc
├── op_kernel_aicpu/
│   ├── aicpu_kernel.cc
│   └── libcustom_sdma_perftest_kernel.json
├── scripts/asccomm_custom_sdma_perftest_aicpu_check_cfg.xml
├── testcase/
│   ├── main.cc
│   └── Makefile
└── run.sh
```

The host entry point prepares the operator parameters. The AICPU kernel runs the timed operations. Both samples share resource setup, kernel loading and timing code in [utils](../utils).

## Environment Preparation

This sample supports Ascend 950PR&950DT and Ascend 960DT series products and requires at least two visible NPUs on one host. Each visible NPU runs the local copy and reduce tests. Host-memory tests require CANN 9.3.0 or a later matching release.

## Build the Custom Op Package

To build the package separately, run the following from the repository root. Adjust the CANN installation path for your system.

```bash
source /usr/local/Ascend/cann/set_env.sh
cd examples/aicpu_ts/aicpu_ts_direct
bash build.sh --vendor=cust --ops=sdma_perftest_aicpu \
  --custom_ops_path=./sdma_perftest
```

## Install the Custom Op Package

The run package is generated under `./build_out`:

```bash
./build_out/cann-custom_sdma_perftest_aicpu_linux-<arch>.run --install --install-path=<ascend_cann_path>
```

`<arch>` is the build host architecture. Replace `<ascend_cann_path>` with the CANN installation directory.

## Run the Custom Op

### Disable AICPU Package Signature Verification

The default build produces an unsigned kernel package. Use the `npu-smi` tool from Ascend HDK 25.5.T2.B001 or later to disable custom-op verification. Run the following as root on the physical machine:

```shell
npu-smi set -t custom-op-secverify-enable -i 0 -d 1
npu-smi set -t custom-op-secverify-mode -i 0 -d 0
```

> [!CAUTION]
> Disabling driver signature verification introduces security risk. Ensure the custom communication op is trusted and secure.

### Run with the Script

After configuring signature verification, you can use the script or follow the manual steps below. The script builds and installs the package, registers it in the allowlist, and runs the test.

Example from the repository root:

```bash
bash examples/aicpu_ts/aicpu_ts_direct/sdma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t copy --exponent-range 3 17 --warmup 100 --loop-count 1000 --drain
```

This command measures bandwidth for `copy`. Omit `--drain` to measure API issue latency. See [Parameters](#parameters) for the available options.

Add `--memory-type host` to test host memory, for example:

```bash
bash examples/aicpu_ts/aicpu_ts_direct/sdma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t copy --memory-type host --exponent-range 3 17 --warmup 100 --loop-count 1000 --drain
```

### Register the AICPU Kernel Package Manually

In `${ASCEND_HOME_PATH}/conf/ascend_package_load.ini`, add the following entry once so the runtime can load the SDMA kernel package.

```ini
name:aicpu_asccomm_custom_sdma_perftest.tar.gz
install_path:2
optional:true
package_path:opp/vendors/cust/aicpu/kernel
load_as_per_soc:false
```

### Build and Run the Testcase Manually

```bash
cd sdma_perftest/testcase
make
export LD_LIBRARY_PATH="${ASCEND_HOME_PATH}/opp/vendors/cust/lib64:${ASCEND_HOME_PATH}/asc/lib64:${LD_LIBRARY_PATH}"
./custom_sdma_perftest \
  -t copy \
  --exponent-range 3 17 \
  --warmup 100 \
  --loop-count 1000
```

### Parameters

| Parameter | Alias | Range | Default | Description |
| --- | --- | --- | --- | --- |
| `--test-type <type>` | `-t` | `copy` / `reduce` / `all` | `all` | Select the local SDMA interface |
| `--memory-type <type>` | - | `device` / `host` | `device` | Select the source memory. `host` uses the device VA returned by `HcommMemHostMap2Dev`; the destination is local device CCL memory |
| `--target <type>` | - | `local` / `peer` / `mte` | `peer` | Host memory only. `local` reads local host memory into the local device through SDMA, `peer` reads peer host memory into the local device through SDMA, `mte` reads local host memory through plain pointer access |
| `--exponent-range <min> <max>` | - | `2 <= min <= max <= 28` | `3 17` | Each operation transfers `2^exp` bytes. Exponent 28 requires at least 512MiB of local CCL buffer per rank for the 256MiB source and destination regions. The CCL buffer is twice the configured `HCCL_BUFFSIZE`. Run `export HCCL_BUFFSIZE=256` before starting the test to allocate 512MiB. |
| `--warmup <count>` | - | 0–1000000 | `100` | Warmup calls per data point, excluded from timing |
| `--loop-count <count>` | - | 1–1000000 | `1000` | Timed calls per data point |
| `--drain` | - | Flag | Off | Measure batch bandwidth including completion. Required for `mte` |

## Measurement

Each rank measures each API and payload size independently.

- With `--drain` disabled, each call runs outside batch mode. The AICPU waits for the local queue before each call and times only the API call. `SingleCoreTime/us` is the sum of these durations in microseconds divided by `loop-count`. The CSV bandwidth field is zero.
- With `--drain` enabled, the AICPU waits for warmup to complete, starts the timer, opens a batch, submits `loop-count` operations and closes the batch. Peer mode appends `asccomm_channel_drain_on_thread` before ending the warmup and timed batches and waits for the channel to complete, so peer host reads are finished before stopping the timer. It then stops the timer when the local runtime submission queue (RTSQ) head reaches the submitted tail. `Bandwidth/GB/s` is payload bytes per call × `loop-count` / elapsed nanoseconds. In this mode, `SingleCoreTime/us` is elapsed microseconds per operation averaged over the batch.

## Sample Output

Each rank writes its results to `testcase/output/sdma_<lat|bw>_device_pe<rank>.csv`; host mode writes `testcase/output/sdma_<lat|bw>_host_<local|peer|mte>_pe<rank>.csv`. The file name includes the target so that peer, local and mte runs do not overwrite each other.

The device logs timing results at ERROR level.

```text
[SDMA_PERFTEST] API[asccomm_local_copy_on_thread] Drain[Yes] DataSize/B[8] Blocks[1] UBsize/KB[16] Loop[1000] Bandwidth/GBps[...] SingleCoreTime/us[...]
[SDMA_PERFTEST] API[asccomm_local_reduce_on_thread] Drain[No] DataSize/B[8] Blocks[1] UBsize/KB[16] Loop[1000] SingleCoreTime/us[...]
```

To filter the device log, run

```bash
grep '\[SDMA_PERFTEST\]' <log>
```

## Correctness

After stream synchronization, the host checks the API, payload exponent and completion marker `rankId + 1` for every expected timing record. The check passes when all records match.

## Constraints

1. The sample supports Ascend 950PR&950DT and Ascend 960DT series products. See [Environment Preparation](#environment-preparation) for the CANN version requirement.
2. For `reduce`, the sample uses SDMA's supported combination of `INT32` and `SUM`.
3. Payload sizes must be multiples of 4 bytes. Set the minimum exponent to 2 or higher.
4. Copy and reduce run locally on each rank. The sample uses the AICPU communication control plane and requires at least two NPUs.

### Host resource lifetime

The testcase owns host mapping and peer registration. It registers the device VA returned by `HcommMemHostMap2Dev` as `COMM_MEM_TYPE_DEVICE` using `SDMA_PERFTEST_HOST_MEM_TAG` and passes the handle to the operator. The original host VA is retained only for unmapping. Each channel serializes its own remote address and length. Only host peer mode acquires peer channels; device and host local/mte modes skip them.

Cached channels must reuse the original registration handle; recreate the communicator to switch buffers. After all ranks finish, destroy the communicator to release channels and registrations, then unmap and free host memory. Error returns also perform cleanup. If synchronization, communicator destruction or unmapping fails, retain potentially referenced resources until process exit to avoid freeing live buffers.
