# AscComm API Benchmark

English | [简体中文](./README.md)

`asccomm_api_bench` queries MC2 communication algorithms for the current topology and benchmarks selected algorithms on NPUs (Neural Processing Units). MC2 coordinates communication and computation. The launcher builds and installs the operator package, compiles the benchmark, starts MPI processes, collects device profiling data, and generates reports.

## Supported Operations

Built-in benchmarks support multiple data types and default to `fp16` (16-bit floating-point), with a matching SDK for Ascend 950PR/Ascend 950DT and Ascend 960DT (`--soc a6`) devices. See the [usage guide](./docs/en/usage.md) for the types supported by each engine.

| Operation | `aicpu_ts` engine | `ccu_sched` engine |
| --- | --- | --- |
| `allgather`, `allreduce`, `reducescatter`, `alltoall`, `alltoallv` | Available for testing | Available for testing |
| `alltoallvwrite` | Unavailable | Available for testing |

Actual algorithm, reduction, and topology support depends on the installed SDK query results and execution.

API tests are the default. Use `--mode hccl` for standard HCCL benchmarks or `--mode all` for HCCL/API comparison results. See [Compare with Standard HCCL](./docs/en/usage.md#compare-with-standard-hccl) for commands.

## Quick Start

If you have not downloaded the source, retrieve it and enter the tool directory:

```bash
git clone https://gitcode.com/cann/asc-comm.git
cd asc-comm/tools/asccomm_api_bench
```

If you already have the source, enter `tools/asccomm_api_bench` directly. Then prepare and load CANN and MPI as described in the [Usage Guide](./docs/en/usage.md#configure-the-environment). The tool does not install these dependencies.

Once the environment is ready, run AICPU AllReduce on two devices with 32KiB of data for the first test. MPI starts two participating communication processes, called ranks.

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 \
  --op allreduce --engine aicpu_ts --size 32K
```

This command queries candidates for 32KiB and benchmarks each one automatically. No separate query or algorithm name is required. The tool handles building, installation, execution, and reporting.

## Results

The terminal prints `Run directory:` and the performance table. Each invocation creates a timestamped directory under `build_out/runs/` by default and updates the `build_out/runs/latest` symlink to the latest run.

- Benchmark: `report/report.csv`, `report/summary.txt`, and `report/summary.json`
- Full terminal log: `console.log`
- Failure: Keep the complete run directory and inspect the indicated build or rank logs

Confirm that a performance table is shown, `measured > 0`, applicable metrics are populated, and analysis succeeds. `Cluster PASS` confirms process completion only. For `NO MEASUREMENTS`, check the query results and SDK support as described in the usage guide. The terminal performance table and CSV use Chinese column names.

## Select an Algorithm or Change Engines

To list candidates for the same conditions without benchmarking:

```bash
bash run_alg_bench.sh --ranks 2 --devices 2 --query-only \
  --op allreduce --engine aicpu_ts --size 32K
```

This mode saves candidates to `query_summary.json` and does not generate a performance CSV.

To select an algorithm, append `--alg 'complete-candidate-name'` to the benchmark command. Copy the name from query results for the same operation and engine. Unmatched names are skipped. See the [Usage Guide](./docs/en/usage.md#query-and-select-algorithms) for a complete example.

For CCU, replace `--engine aicpu_ts` with `--engine ccu_sched`. The launcher prepares the package for that engine and runs the benchmark.

## AI Agent Quick Start (Skill)

This repository includes the companion skill [`.agent/skills/asccomm-api-bench/SKILL.md`](../../.agent/skills/asccomm-api-bench/SKILL.md). Coding agents that support workspace skills discover it automatically from the repository root, enabling natural-language workflows for:

- **Command generation**: e.g., generating single-host or multi-node query/benchmark commands
- **Guided execution**: running preflight checks, benchmarks, and log tracking after confirming environment paths
- **Result analysis, A/B comparison, and failure triage**: e.g., analyzing `build_out/runs/latest` against HCCL

## Documentation

- [Usage Guide](./docs/en/usage.md): Environment, parameters, queries, metrics, and troubleshooting
- [Multi-node Guide](./docs/en/multinode.md): Preparation and execution on two eight-device hosts

## Contributions and License

Follow the [contribution guide](../../CONTRIBUTING_en.md) and [documentation contribution guide](../../docs/en/contributing/doc_contributing.md). The tool uses the root [CANN license](../../LICENSE). External tools retain their own licenses.
