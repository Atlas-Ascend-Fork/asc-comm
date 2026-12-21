# AICPU UDMA Performance Test

## Sample Introduction

Measure issue latency and bandwidth for remote reads and writes through the ASCCOMM AICPU C ABI.

| Test type | AICPU interface |
| --- | --- |
| `write` | `asccomm_write_on_thread` |
| `write_reduce` | `asccomm_write_reduce_on_thread` |
| `write_with_notify` | `asccomm_write_with_notify_on_thread` |
| `write_reduce_with_notify` | `asccomm_write_reduce_with_notify_on_thread` |
| `read` | `asccomm_read_on_thread` |
| `read_reduce` | `asccomm_read_reduce_on_thread` |
| `batch_transfer` | `asccomm_batch_transfer_on_thread` |
| `all` | Run all interfaces in order |

## Directory Layout

```text
udma_perftest/
├── CMakeLists.txt
├── inc/
│   ├── asccomm_custom_udma_perftest.h
│   └── common.h
├── op_host/udma_perftest.cc
├── op_kernel_aicpu/
│   ├── aicpu_kernel.cc
│   └── libcustom_udma_perftest_kernel.json
├── scripts/asccomm_custom_udma_perftest_aicpu_check_cfg.xml
├── testcase/
│   ├── main.cc
│   └── Makefile
└── run.sh
```

The host entry point prepares the operator parameters. The AICPU kernel runs the timed operations. Both samples share resource setup, kernel loading and timing code in [utils](../utils).

## Environment Preparation

This sample supports Ascend 950PR&950DT and Ascend 960DT series products (CANN 9.3.0 or later) and requires two connected NPUs on the same host. It uses the first two visible NPUs. Use `ASCEND_RT_VISIBLE_DEVICES` to select the test devices.

## Build the Custom Op Package

To build the package separately, run the following from the repository root. Adjust the CANN installation path for your system.

```bash
source /usr/local/Ascend/cann/set_env.sh
cd examples/aicpu_ts/aicpu_ts_direct
bash build.sh --vendor=cust --ops=udma_perftest_aicpu \
  --custom_ops_path=./udma_perftest
```

## Install the Custom Op Package

The run package is generated under `./build_out`:

```bash
./build_out/cann-custom_udma_perftest_aicpu_linux-<arch>.run --install --install-path=<ascend_cann_path>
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
bash examples/aicpu_ts/aicpu_ts_direct/udma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t write_with_notify --exponent-range 8 20 --warmup 100 --loop-count 1000 --drain
```

This command measures bandwidth for `write_with_notify`. Omit `--drain` to measure API issue latency. See [Parameters](#parameters) for the available options.

### Register the AICPU Kernel Package Manually

In `${ASCEND_HOME_PATH}/conf/ascend_package_load.ini`, add the following entry once so the runtime can load the UDMA kernel package.

```ini
name:aicpu_asccomm_custom_udma_perftest.tar.gz
install_path:2
optional:true
package_path:opp/vendors/cust/aicpu/kernel
load_as_per_soc:false
```

### Build and Run the Testcase Manually

```bash
cd udma_perftest/testcase
make
export LD_LIBRARY_PATH="${ASCEND_HOME_PATH}/opp/vendors/cust/lib64:${ASCEND_HOME_PATH}/asc/lib64:${LD_LIBRARY_PATH}"
./custom_udma_perftest \
  -t write_with_notify \
  --exponent-range 8 20 \
  --warmup 100 \
  --loop-count 1000
```

### Parameters

| Parameter | Range | Default | Description |
| --- | --- | --- | --- |
| `-t, --test-type` | `write`, `write_reduce`, `write_with_notify`, `write_reduce_with_notify`, `read`, `read_reduce`, `batch_transfer`, `all` | `all` | Select one or all interfaces |
| `--exponent-range <min> <max>` | `2 <= min <= max <= 28` | `8 20` | Each operation transfers `2^exp` bytes. Exponent 28 requires at least 256MiB in both the local and remote CCL buffers. |
| `--warmup <count>` | 0–1000000 | `100` | Warmup calls per data point |
| `--loop-count <count>` | 1–1000000 | `1000` | Timed calls per data point |
| `--drain` | Flag | Off | Include channel drain and report bandwidth |

## Measurement

- With `--drain`, each rank starts timing after warmup and peer synchronization. It submits `loop-count` operations in one batch, enqueues the channel drain, and ends the batch to flush pending commands. The AICPU stops timing when the local runtime submission queue (RTSQ) has consumed the drain wait, then synchronizes with its peer.
- Bandwidth in GB/s is payload bytes × loop count divided by timed batch duration in nanoseconds. The bandwidth CSV derives `SingleCoreTime/us` by dividing the batch duration by the loop count. Per-call API issue latency is measured with drain disabled.
- With drain disabled, the AICPU waits for the local RTSQ before each API call and times the call itself. `SingleCoreTime/us` is the average of those durations.
- The `API` column contains the ASCCOMM AICPU function name. `Blocks` is 1. The CSV header uses `UBsize/KiB` for the UB size. The device log uses `UBsize/KB`.

## Sample Output

Each rank writes its results to `testcase/output/udma_lat_pe<rank>.csv` or `testcase/output/udma_bw_pe<rank>.csv`.

```text
[UDMA_PERFTEST] API[asccomm_write_on_thread] Drain[Yes] DataSize/B[256] Npus[2] Blocks[1] UBsize/KB[16] Loop[1000] Bandwidth/GBps[...] SingleCoreTime/us[...]
[UDMA_PERFTEST] API[asccomm_write_on_thread] Drain[No] DataSize/B[256] Npus[2] Blocks[1] UBsize/KB[16] Loop[1000] SingleCoreTime/us[...]
```
