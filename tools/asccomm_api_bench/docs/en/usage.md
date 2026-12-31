# AscComm API Benchmark Usage Guide

English | [简体中文](../zh/usage.md)

This guide covers routine use of the built-in backend. See [Supported Operations](../../README_en.md#supported-operations) for operations and engines, and the [Multi-node Guide](./multinode.md) for execution on two hosts.

## Configure the Environment

Prepare a matching CANN SDK, Host HCCL (the host-side collective communication library), an MPICH-compatible MPI environment, and Python 3.9+. CMake 3.19+, a C++11 compiler, and read and write access to the operator package installation directory are also required. Devices must be available.

API tests require the CANN SDK to provide `Mc2GetSupportAlgList`, `Mc2SetCcDataLenRange`, and a matching `libmc2_client.so`. Default profiling (device performance data collection) requires SDK ACL collection APIs and `libmsprofiler.so`. CCU raw data export also requires a matching SDK `msprof`. AICPU analyzes raw captures directly without exporting a timeline.

Set the installation paths in Bash and enter the tool directory. Replace the CANN, MPI, and source paths below with actual locations. Existing dependencies do not need to be reinstalled:

```bash
export ASCEND_HOME_PATH=/usr/local/Ascend/cann
export MPI_HOME=/usr/local/mpi/mpich
cd /path/to/asc-comm/tools/asccomm_api_bench
```

The tool loads the selected CANN environment during builds and device process startup, and adds the MPI executable and shared-library search paths. Variable names are case-sensitive. Existing correct environment settings can be reused.

Host HCCL is the host-side collective communication library. By default, the tool uses headers and libraries under the selected CANN directory. Only for a separate Host HCCL installation, set its installation root:

```bash
export HCCL_DIR=/actual/HostHCCL/installation
```

The build first looks for the makeself packaging tool in CANN, then on the system PATH. A separate setting is usually unnecessary. With a standard installation layout, the CCU dependency `libhcomm.so` is linked automatically.

For the first run, you can run `bash run_alg_bench.sh --check-env` to verify the environment, then go directly to [Run a Single-host Benchmark](#run-a-single-host-benchmark), use the AICPU example, and [Read Performance Results](#read-performance-results). Consult the parameter and query sections as needed.

## Place Command Arguments

Write all long options in one command using standard `--full` names (short flags `-n/-p/-a/-d/-o/-b/-e/-f/-i` are also supported, and legacy single-dash `-full` aliases remain backward-compatible) without a separator. Options may be reordered, but each value must follow its option.

```bash
bash run_alg_bench.sh --ranks 8 --devices 8 --op allreduce --engine ccu_sched --size 1M
```

### Common Parameters (`run_alg_bench.sh`)

| Parameter (Short) | Description | Options | Default |
| --- | --- | --- | --- |
| `--mode` | Execution mode: API only, standard HCCL only, or both | `api` / `hccl` / `all` | `api` |
| `--ranks` (`-n`) | Total ranks; inferred when `--devices` (single host) or `--hostfile` is set | Positive int | `8` |
| `--devices` (`-p`) | Devices per node; inferred when `--ranks` (single host) or `--hostfile` is set | Positive int | `8` |
| `--hostfile` | Multi-node host list file (`host:devices` per line) | File path | (none, single-host) |
| `--op` / `--ops` | Target operation(s) (**required**); `--ops` accepts comma list or `all` | `allgather` / `allreduce` / `reducescatter` / `alltoall` / `alltoallv` / `alltoallvwrite` / `all` | (none) |
| `--engine` (`-a`) | Communication execution engine | `aicpu_ts` / `ccu_sched` | `aicpu_ts` |
| `--dtype` (`-d`) | Data type; accepts comma list or `all` for batch runs (see table below) | `int8` / `int64` / `uint64` / `fp16` / `fp32` / `fp64` / `bf16` / `all` | `fp16` |
| `--reduce` (`-o`) | Reduction operation (actual support depends on SDK) | `sum` / `prod` / `max` / `min` | `sum` |
| `--size` | Single size or range; omitted bounds use defaults (e.g. `:32M`, `1M:`) | `SIZE` / `[BEGIN]:[END]` (e.g. `32K`, `16:32M`) | `256K:256M` |
| `--begin` (`-b`) / `--end` (`-e`) | Starting and target ending byte lengths (equivalent to `--size`) | Byte size with unit (`B`/`K`/`M`/`G`) | `256K` / `256M` |
| `--factor` (`-f`) / `--increment` (`-i`) | Multiplicative factor or linear byte step (mutually exclusive) | Finite number > 1 (e.g. `1.5`, `2`) / byte step | `--factor 2` |
| `--alg` | Complete algorithm name returned by query (repeatable) | Algorithm name (e.g. `'sole[mesh]'`) | (none, all candidates) |
| `--sync` | Measured-loop sync mode: `mpi` (host release) or `device` (NPU align) | `mpi` / `device` | `mpi` |
| `--soc` | Target SoC (`a5`=`ascend950`, `a6`=`ascend960dt`) | `a5` / `a6` / `ascend950` / `ascend960dt` | `a5` |
| `--query-only` | Query candidate algorithms only without building or benchmarking | Flag | Off |
| `--check-env` | Check CANN, MPI, HCCL, and multi-node SSH readiness without running | Flag | Off |
| `--skip-build` | Skip operator package build and verify/reuse installed package | Flag | Off |
| `--no-collect-alg` | Skip extra post-measurement HCCL algorithm-name collection pass | Flag | Off |
| `--output-dir` | New result directory; existing jobs cannot be overwritten | Directory path | Auto under `build_out/runs/` |
| `--help` / `--help-all` | Show common arguments / all advanced and debug arguments | Flag | (none) |

Measurement data types depend on the engine:

| Engine | Supported data types |
| --- | --- |
| `aicpu_ts` | `int8`, `int64`, `uint64`, `fp16`, `fp32`, `fp64`, `bf16` |
| `ccu_sched` | `int8`, `fp16`, `fp32`, `bf16` |

`bfp16` is an alias for `bf16`; reports use `bf16`. When `--dtype` or `--reduce` is omitted, both queries and measurements use the SDK defaults of `fp16` or `sum`, respectively. Explicit values override the defaults. For example, add `--dtype fp32 --reduce max` to query and measure with FP32 and MAX. The installed SDK must support the selected operator, algorithm, data type, and reduction combination. Query-only mode accepts a wider set of SDK data types.

### Measured-Loop Sync Mode (`--sync`)

- **`--sync mpi` (default)**: Each rank queues the measured op behind a gate, waits for a host-side `MPI_Allreduce` confirming all ranks have submitted, and then releases the gate from the host. This matches the standard HCCL baseline (`hccl_test`) and is recommended for `--mode all` comparisons and large-message bandwidth sweeps.
- **`--sync device`**: Before releasing the gate, each rank submits a tiny (16B) alignment pass of the same operator on the control stream so all NPUs synchronize on the device fabric before entering the timed window. This option **applies only to the API path** (HCCL baseline always uses `mpi`) and is recommended for API-only (`--mode api`) multi-node small-message latency tests or diagnosing high launch skew. Fall back to `--sync mpi` if a forced algorithm does not support 16B inputs or repeatable executors.

Lengths accept suffixes such as `B`, `K`, `KB`, `KiB`, `M`, `MB`, and `MiB`, using powers of 1024. Use `--size SIZE` (or set both `--begin` and `--end`) for a single point. If only one endpoint is set, the other keeps its default. Multiplicative scans include the first point at or above the target ending length; linear scans stop at or below it. The default range (256KiB to 256MiB) contains 11 points.

Requested bytes may differ from each rank's input and output sizes: AllGather uses the total received size, ReduceScatter uses the total input size, and AllToAll operations use the total sent size per rank. The backend checks divisibility by rank count and data type. AllToAllV uses evenly split data.

## Query and Select Algorithms

This step is optional. To inspect candidates before selecting an algorithm, use the same AICPU engine, two devices, and 32KiB point as the first benchmark:

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 --query-only \
  --op allreduce --engine aicpu_ts --size 32K
```

The command filters by the 32KiB point. Omit `--size` to query all candidates for the current conditions, or use `--size 32K:128K` for a range. The query length is called `dataLen`; the rules are:

| User Input | Query Behavior |
| --- | --- |
| `--alg` specified, with or without data lengths | Query once with `dataLen=0` and check whether the requested names match |
| No algorithms or lengths specified | Query all candidates for the current conditions with `dataLen=0` |
| No algorithms specified, with a single point | Pass that point's byte length to the query |
| No algorithms specified, with a range | Query each expanded point and take the deduplicated union of algorithm names |

Query conditions also include the data type and reduction. `dataLen=0` skips only length filtering; it does not query every data type and reduction combination.

Query-only mode still requires real devices and a communicator. It does not build operator packages, warm up, measure, or generate a performance CSV. Results are printed and saved to `query_summary.json` in the run directory.

The terminal summary lists supported algorithms; when `--alg` is specified, it also shows matched and unsupported items.

A benchmark queries again and measures only matched candidates. Unmatched names are reported as unsupported and skipped, without a separate tool-side fallback. Range mode tests the candidate union across the complete measurement length sequence. A returned candidate does not guarantee successful execution at every length.

To select an algorithm, copy its complete name from query results for the same operation and engine. For example, use the following only if the preceding AICPU query returns `sole[mesh]`:

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --size 32K --alg 'sole[mesh]'
```

## Run a Single-host Benchmark

The following commands use two devices and a 32KiB point. No algorithm is specified: the tool queries and benchmarks candidates for those conditions automatically. A separate query-only command is unnecessary.

AICPU AllReduce:

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --size 32K
```

CCU AllReduce:

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op allreduce --engine ccu_sched --size 32K
```

CCU AllToAllVWrite:

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op alltoallvwrite --engine ccu_sched --size 32K
```

AllToAllVWrite supports the CCU data types listed above. Input, output, and query types follow `--dtype`, which defaults to `fp16`. The element size determines transfer sizes and the communication-window layout. The SDK provides the communication window, whose capacity is checked. Validate on one host first; do not directly apply the two-host, 16-rank example. Actual support depends on the SDK query.

For other standard operations, replace `--op`. The launcher prepares the engine's operator package, compiles the benchmark, queries, warms up, measures, validates, and generates reports automatically. No separate build or analysis command is required. Each test entry validates its last measured output after the measured iterations finish.

Each invocation creates a new result directory; previous results need not be deleted.

Use comma-separated lists to test several operations and data types:

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --ops allreduce,allgather --engine aicpu_ts --dtype fp16,fp32 --size 32K:1M
```

This runs four operation/type combinations sequentially. `--alg` requires a single operation; query-only mode uses one operation and one data type. Individual results are under `scenarios/`, with a combined table at the top-level `report/report.csv`.

## Compare with Standard HCCL

HCCL tests use `tools/hccl_test` under the selected CANN installation. The launcher builds the required programs, or uses existing binaries when source files and a Makefile are absent. Building from source requires Make and a C++ compiler. For a separate installation, set `HCCL_TEST_DIR`:

```bash
export HCCL_TEST_DIR=/actual/hccl_test/directory
```

Run HCCL only:

```bash
bash run_alg_bench.sh --mode hccl --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --dtype fp16 --size 32K:1M
```

Run HCCL and API tests:

```bash
bash run_alg_bench.sh --mode all --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --dtype fp16 --size 32K:1M
```

Omitting `--mode` is equivalent to `--mode api`: only API tests run, and the CSV has no HCCL columns. HCCL-only mode does not call the API query interface or build custom operator packages. Comparison mode reuses one HCCL performance baseline across API candidate algorithms. `--alg` selects API algorithms and can be used with `--mode all`; `--query-only` is limited to API mode.

HCCL mode supports `allgather`, `allreduce`, `reducescatter`, `alltoall`, and `alltoallv`, subject to the standard program and SDK. AllToAllVWrite has no HCCL baseline. The CCU HCCL baseline does not enable `bf16`; HCCL AllReduce and ReduceScatter skip `int8`. Comparison mode retains API results for these combinations.

Results are saved to `report/report.csv`. HCCL-only and comparison modes include HCCL columns. HCCL time and bandwidth come from the standard test program, while API metrics retain their own measurement definitions.

`hccl算法` is extracted from runtime logs. By default, an additional pass after measurement collects algorithm names, which describe that collection run. Algorithm evidence from the measured run takes precedence, and unconfirmed names remain blank. Add `--no-collect-alg` to skip the additional pass while retaining existing measured-run algorithm evidence and performance data.

## Read Performance Results

The terminal prints `Run directory:`, progress, and the performance table. Results default to a timestamped directory under `build_out/runs/` with a `build_out/runs/latest` symlink pointing to the latest run. After the benchmark finishes, open `report/report.csv` in the run directory with Excel or WPS to view performance data.

| File | Purpose |
| --- | --- |
| `report/report.csv` | Performance data table |
| `report/summary.txt` | Terminal summary and per-size algorithm comparison table (consolidated across scenarios for batch runs) |
| `report/summary.json` | Run results and measurement counts |
| `report/diagnostics.json` | Runtime issues and error details |
| `console.log` | Full terminal and lifecycle log (set `MC2_BENCH_VERBOSE=1` to also print verbose lifecycle lines to the terminal) |
| `collected/ranks/rank_*/stdout.log`, `stderr.log` | Standard output and error logs from each rank |
| `collected/ranks/rank_*/logs/{debug,run}/plog/plog-*.log` | CANN plog files from each rank (under `hccl/attempts/attempt_*/` for HCCL runs and `hccl/algorithm_collection/attempt_*/` for HCCL algorithm collection) |

`api算法` shows the public name of the algorithm actually executed, such as `sole[mesh]`. If execution falls back to another algorithm, that algorithm is shown. The cell is blank when the algorithm cannot be confirmed.

With `--sync device`, the tool uses host timestamps in each rank's `native_samples.json` to exclude algorithm selection logs from building and submitting the small alignment operation. Public names come from SDK logs for the current run, with the built-in registration table as a fallback when a mapping is missing.

Missing, overlapping, or out-of-range alignment intervals leave the affected entry's algorithm name blank. The tool retains measured performance values and checks other entries against their own logs. For CCU, automatic context reuse resumes after a new context creation or an explicit cache hit confirms the context. If the outer log intervals of different entries overlap, the tool discards all algorithm evidence for that rank. Check `algorithm_observation.errors` in `report/diagnostics.json` for details by rank.

Time metrics use microseconds (us), and bandwidth uses GB/s. The main metrics are:

| Metric | Meaning |
| --- | --- |
| AICPU head, communication, and tail time | Time spent in preparation before communication, communication, and finalization |
| CCU communication time | Time the caller spends waiting for communication to complete |
| CCU framework time | Whole-operator time outside the communication wait interval |
| CCU LoopGroup time | Accumulated duration of device communication instruction events |
| Algorithm execution (`api算法执行段耗时(us)`) | From the end of `Probe(0)` to the start of `Probe(1)`, including synchronization within this interval. The CSV header remains `api纯算法耗时(us)` |
| KFC post-processing (`api KFC 算法后处理段耗时(us)`) | From the end of `Probe(1)` to the start of `Probe(5)`. The CSV header remains `api KFC 完成信号段耗时(us)` |
| Communication bandwidth | Communication data transfer rate |
| Kernel start skew p95/max | The 95th percentile and maximum spread of rank start times within a node |

When `CcuSchedAllGatherSoleNHR` signals turn-end early, the CCU notifies the client during the algorithm execution interval and then runs `PostSync` and `MissionPostSync`. Both `Probe(1)` and `Probe(5)` may occur after the client exits. Use `api通信耗时(us)` to compare client wait times.

For multiple algorithms, the terminal compares results at the same data size under the same test conditions (best vs. runner-up algorithm, latency, and lead percentage: `api通信耗时(us)` for AICPU, `api纯算法耗时(us)` / terminal `api算法执行段耗时(us)` for CCU when probes are available, falling back to `api通信耗时(us)` when probes are absent) and saves the summary to `report/summary.txt`; multi-scenario batch runs also consolidate all scenario comparisons at the end of the terminal output.

A metric showing `-` is unavailable, `NA` means not applicable, and `PARSE_FAIL` means analysis failed. `NO MEASUREMENTS` means the run has no available performance data. Check the error details and rank logs for troubleshooting.

## Troubleshoot Common Problems

| Symptom | Action |
| --- | --- |
| Query headers or APIs missing | Check that installed SDK headers and the query library match, and inspect `query_probe.log` in the backend build directory; updating source alone does not update the installed SDK |
| makeself unavailable | Check that the selected CANN installation is complete and PATH is correct |
| Operator package or backend build failure | Inspect the first error in the relevant `build.log`, then check the SDK, Host HCCL, and build dependencies |
| No query candidates or unmatched algorithm | Use `--query-only` to check topology, engine, and candidates; skipped entries do not constitute a performance pass |
| Empty metrics or analysis failure | Check `report/diagnostics.json` and the error messages in each rank's logs |
| CCU export failure | Check that the SDK msprof and its dependencies match |

### plog Paths and Log Level Control

The launcher sets `ASCEND_PROCESS_LOG_PATH=<rank_dir>/logs` per rank and collects logs into the run directory (default `build_out/runs/<timestamp>_<scenario>/`, symlinked at `build_out/runs/latest/`):

| Stage | plog Path (`rank_000000` for rank 0, etc.) |
| --- | --- |
| API benchmark (`--mode api` / `--mode all`) | `<run_dir>/collected/ranks/rank_000000/logs/{debug,run}/plog/plog-*.log` |
| HCCL baseline (`--mode hccl` / `--mode all`) | `<run_dir>/hccl/attempts/attempt_0000/collected/ranks/rank_000000/logs/{debug,run}/plog/plog-*.log` |
| HCCL algorithm collection (`--mode hccl` / `--mode all`) | `<run_dir>/hccl/algorithm_collection/attempt_0000/collected/ranks/rank_000000/logs/{debug,run}/plog/plog-*.log` |

The default log settings are `ASCEND_GLOBAL_LOG_LEVEL=3` (`ERROR`) and `ASCEND_SLOG_PRINT_TO_STDOUT=0` (file only). Override them via exported environment variables or `--env`:

- Log levels: `0` (DEBUG), `1` (INFO), `2` (WARNING), `3` (ERROR, default), `4` (NULL, disabled).
- Via exported environment variables (`ASCEND_GLOBAL_LOG_LEVEL` and `ASCEND_SLOG_PRINT_TO_STDOUT` are forwarded automatically to ranks):

```bash
export ASCEND_GLOBAL_LOG_LEVEL=1
export ASCEND_SLOG_PRINT_TO_STDOUT=0
bash run_alg_bench.sh --ranks 8 --devices 8 --op allreduce --engine aicpu_ts --size 256K:16M
```

- Per-run override via `--env` (also supports module-scoped levels, e.g., DEBUG for HCCL only):

```bash
bash run_alg_bench.sh --ranks 8 --devices 8 --op allreduce --engine aicpu_ts --size 256K:16M \
  --env ASCEND_GLOBAL_LOG_LEVEL=3 --env ASCEND_MODULE_LOG_LEVEL=HCCL:0
```

> Note: The HCCL algorithm collection sub-run internally forces `ASCEND_GLOBAL_LOG_LEVEL=0` to capture selector logs. Enabling `DEBUG(0)` during timed runs adds overhead on small sizes; keep the default `3` for performance measurements.

Run `bash run_alg_bench.sh --help` for common arguments, or `bash run_alg_bench.sh --help-all` for advanced and debug options.
