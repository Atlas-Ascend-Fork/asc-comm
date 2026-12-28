# AICPU_TS backend

`aicpu_ts` measures local SDMA copies on each device and UDMA reads and writes between two devices. For bidirectional transfers, each initiator moves one payload. `engine_comparison` uses the same one-way UDMA path in immediate mode, with the same data direction, byte count and timing scope as the other engines.

The backend uses a separate device library, fixed-size arguments, depth-limited batches, kernel and stream event timing, and per-sample verification. Local SDMA allocates at least 2 MiB per buffer with huge pages preferred. Only the requested payload contributes to transfers, verification and rates.

Both loaders use the `AscbandwidthTs` entry point. The host and device kernel must agree on the argument and report layouts. For upgrades and rollbacks, deploy the executable and device package from the same build and start a new process.

## Build and deployment

`ABW_ENABLE_AICPU_TS` defaults to `ON`. Offline builds can list tests and generate plans. Building the device backend requires `ABW_ENABLE_CANN`. If a build directory has cached the previous value of `OFF`, pass `-DABW_ENABLE_AICPU_TS=ON` or use a new build directory.

On Linux, source the CANN Toolkit environment and run the following commands to build only Runtime and AICPU_TS. The full `engine_comparison` test also requires NBI and CCU.

```sh
cmake -S . -B build-ts -DABW_ENABLE_CANN=ON \
  -DABW_ENABLE_DIRECT=OFF -DABW_ENABLE_NBI=OFF -DABW_ENABLE_CCU=OFF
cmake --build build-ts -j
./build-ts/ascbandwidth --plan -t aicpu_ts --devices 0 --op copy --size 64KiB
./build-ts/ascbandwidth --plan -t aicpu_ts --devices 0,1 --op read --mode batch --depth 1000 --size 1MiB
```

`--plan` expands the test plan without using the selected logical devices. Remove it to run the plan. Keep `aicpu_ts/libascbandwidth_ts.{so,json}` relative to the executable, whether running from the build directory or installing with `cmake --install build-ts --prefix <directory>`. Source the matching CANN environment before running and keep `ASCEND_HOME_PATH` set.

On x86_64 Linux, `abw_ts_kernel` uses the Toolkit cross-compiler `toolkit/toolchain/hcc/bin/aarch64-target-linux-gnu-g++` for the AArch64 device library. The host library uses the project's C++ compiler. Run `cmake --build build-ts --target abw_ts_kernel` to rebuild only the device library. AArch64 hosts use the native C++ compiler. Retain `bin/aicpu_ts/standard/libascbandwidth_ts.json` for standard mode.

## AICPU loading and deployment

The default is `ABW_TS_LOADER=standard`. HCOMM initializes its communication thread in the standard AICPU scheduler. ABW registers the `AICPUKernel` in `aicpu_ts/standard/libascbandwidth_ts.json` with mode 0, so `AscbandwidthTs` can query and use the RTSQ in that process. Mode 0 does not upload the local shared library. The matching kernel and its asc-comm dependencies must be available at device initialization.

Build the device package from the project root with GNU tar. Replace `build-ts` with your build directory.

```sh
cmake --build build-ts --target abw_ts_package
```

This target produces only the unsigned `aicpu_ts/aicpu_ascbandwidth_ts.tar.gz`. If your platform requires signing, use its approved signing and deployment procedure instead. The tool never changes driver verification policy.

Use the following commands only with a private Toolkit that permits unsigned packages. Stop jobs using that Toolkit and avoid concurrent installations. The script requires Python 3.9 or later.

```sh
python3 scripts/deploy_aicpu_ts.py --build build-ts --cann-home "$ASCEND_HOME_PATH" --install-unsigned
python3 scripts/deploy_aicpu_ts.py --build build-ts --cann-home "$ASCEND_HOME_PATH"
```

The script refuses writes under `/usr` and `/opt/Ascend`. If a different package or descriptor already exists, check its version and signing requirements. Add `--replace-existing` to the install command only when replacement is appropriate.

The script checks `ASCEND_HOME_PATH`, the cached Toolkit path, the AArch64 library, the SHA-256 manifest and the standard JSON. Without `--install-unsigned` it only checks for an exact deployment of this unsigned build. An explicit installation backs up files being replaced under `abw-ts-backup-*` in the build directory. It rejects conflicting registrations and attempts rollback on write errors. It updates these Toolkit paths.

- `opp/vendors/cust/aicpu/kernel/aicpu_ascbandwidth_ts.tar.gz`
- `opp/vendors/cust/aicpu/config/libascbandwidth_ts.json`
- `conf/ascend_package_load.ini`

Recheck deployment after rebuilding the kernel or upgrading the Toolkit. Run a short test in a new process. `--doctor` checks the host environment only. With `ABW_TS_TRACE=1`, compare scheduler PIDs for `RunAicpuIndOpThreadInit` and `AscbandwidthTs` in the same device log and inspect the `RTSQ mapping` and `transfer` return codes.

```sh
./build-ts/ascbandwidth --doctor
./build-ts/ascbandwidth -t aicpu_ts --devices 0 --op copy --mode immediate --size 1MiB -i 1 --warmup 1 --loopCount 2
```

Set `ABW_TS_LOADER=custom` explicitly for diagnostics only. This experimental mode preloads the Toolkit's `libasccomm_aicpu.so` with mode 2 and loads the local kernel with mode 1. The custom scheduler may lack access to the standard process's RTSQ. Neither mode retries in the other process.

## Runtime requirements

- **SDMA** obtains a TS thread from a single-rank HCCL communicator, which must support single-rank AICPU_TS thread allocation. Separate `aclrtMalloc` calls allocate the source and destination. No remote channel is required.
- **UDMA** selects UB_CTP paths in the same order at both endpoints. Both endpoints allocate channels. Only the initiator runs the kernel for a one-way operation. Each endpoint needs at least `S` bytes of CCL buffer for one-way traffic and `2S` bytes for bidirectional traffic to keep send and receive regions separate. With in-kernel warmup reserve 2S per endpoint for one-way and 3S for bidirectional transfers. Reduce the payload or use `--warmup 0` if space is insufficient.
- **AICPU_TS_PRIVATE_ABI** indicates that `compat.h` depends on CANN's `pkg_inc/hcomm/hcomm_res_entity_defs.h` and the HAL. The device checks the entity version, magic number, length, engine, queue type and the type and size of the reserved UDMA slot. Rebuild and run a short test after upgrading HCOMM, Runtime, asc-comm or the driver. A future public asc-comm interface for explicit completion or failure reporting could replace direct entity access and HAL polling.

## Synchronization, timing and verification

Standalone batch tests warm up inside each measured kernel launch for 100 rounds by default. At 1 MiB the timed phase uses one batch of 1000 rounds at depth 1000. Warmup and measurement share a read-only source but have separate destination and completion checks. Bidirectional UDMA uses channel notifications 2 and 3 followed by local RTSQ waits after warmup and after timing. One-way transfers do not wait for passive peers. Immediate and cross-engine tests retain separate warmup.

When `warmup_in_kernel=true`, only `kernel_ns` covers the measured payload. Raw `elapsed_ns` and `coordinated_ns` include warmup and synchronization, so the event and common-window rates below are omitted. The backend checks RTSQ and UDMA JFS capacity using the maximum group size, chunk splitting and drain overhead. A missing JFS context or insufficient capacity returns -12. Reduce `--depth` or `--chunk` if needed.

1. Before timing, the host fills the source with a pattern specific to the rank and sample, initializes the destination with a different pattern and clears the result record. All ranks must be ready before the test starts.
2. The host enqueues the start event, AICPU kernel and end event on the same stream. Before submission, the kernel performs read-only queries of the current thread's RTSQ head, tail, depth and base in HCOMM order. It checks the process mapping against the queue information published by HCOMM. Any failed query or mapping mismatch prevents submission. Immediate mode submits one request at a time. Batch mode submits up to `depth` requests per group (1 to 1000) and waits for the final partial group too.
3. UDMA appends `asccomm_channel_drain_on_thread` to the local RTSQ. Batch mode publishes at `asccomm_batch_mode_end`. SDMA requires no remote drain. Both paths wait for the local RTSQ head to reach the group's tail and fail on timeout.
4. After stream synchronization and a cross-rank barrier, the host verifies the result version, sample ID, primitive count, completed group count and timing validity. Both endpoints compare their entire source and destination regions, including the passive receiver in a one-way transfer. Verification checks final contents per sample and cannot distinguish repeated writes of the same value within that sample.

For a payload of `S` bytes per direction, chunk limit `C` and `R` rounds, each initiator submits `N = R × ceil(S / C)` requests and waits for `ceil(N / depth)` groups.

| Metric | Calculation and scope |
| --- | --- |
| `submit_ns_per_op` | Sum the differences in `CNTVCT_EL0` before and after each primitive on the device and multiply by `10⁹ / CNTFRQ_EL0 / N`. Excludes batch start, batch end and drain waits. |
| `kernel_interval_us` | Device interval from the start of the first group through completion of the last wait, converted using the counter frequency and aggregated as the median across samples. Excludes kernel dispatch, queue initialization and host verification. |
| `payload_GBps` | Standalone `aicpu_ts` measures `S × R / T_kernel_ns`. The additional `event_payload_GBps` includes dispatch and completion waits. All routes in `engine_comparison` use stream events. |
| `read_write_estimate_GBps` | Estimated local SDMA copy traffic, twice the payload bandwidth. |
| `sum_of_rates_GBps` | Sum of the two aggregated kernel rates. Stream event results are available as `event_device_N_GBps` and `event_sum_of_rates_GBps`. |
| `coordinated_GBps` | Median of `2 × S × R / T_host_ns` across bidirectional samples using the shared host barrier window. |

`test_schedule.cpp` tests chunking, partial batches, failure paths and timing boundaries on a host without CANN. It does not exercise device library loading, actual DMA or link performance.

| Device error | Meaning |
|---|---|
| `-1` | Incompatible thread entity |
| `-2` | UDMA drain resource unavailable |
| `-3` | Device ID conversion failed |
| `-4` | Tail query failed |
| `-5` | Head query failed |
| `-6` | Completion timeout |
| `-7` | Invalid arguments |
| `-8` | HAL could not query the RTSQ base |
| `-9` | Null base or mapping mismatch |
| `-10` | Depth query failed |
| `-11` | Inconsistent depth or queue position |

Other primitive error codes pass through unchanged. Before the first submission, the custom process reports `UNSUPPORTED` for a confirmed mapping mismatch or an explicit HAL indication of an unsupported operation, insufficient permission or a disallowed processor type. Other HAL errors remain `FAILED`. For example, `HAL=3` means `DRV_ERROR_INVALID_VALUE`. The `head/tail/depth/base_rc` fields contain the individual HAL return codes. Each reading is valid only when its own code is zero. Logs omit the queue base address.

Enable phase logging with `ABW_TS_TRACE=1` for troubleshooting. If the Toolkit provides `DlogRecord`, search device runtime logs for `[ascbandwidth] TS`. Disable tracing during performance measurements to avoid its overhead.

## Known limitations

A custom process may lack access to the queue assigned to the standard scheduler. If the first read-only query returns `DRV_ERROR_INVALID_VALUE` with zero submissions, check the loading mode and kernel deployment. Without a confirmed mapping, the tool submits no DMA, tries no other queue and reports no bandwidth. Verify standard scheduler availability separately on the target version and device.
