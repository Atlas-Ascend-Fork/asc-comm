# ascbandwidth

[简体中文](README.md) | English

ascbandwidth measures bandwidth and latency on the AscendC communication data plane. It supports transfers between the host and NPUs, local memory access, peer transfers and concurrent traffic on one node.

## Requirements

For device tests, use Linux, Ascend 950 series NPUs, matching drivers and CANN Toolkit 9.3.0 or later. The build requires CMake 3.18 or later and a C++17 compiler. Tests and AICPU_TS deployment require Python 3.9 or later.

## Build and install

Run the following commands from the project root. Adjust the environment script path to match your CANN Toolkit installation.

```bash
source /usr/local/Ascend/cann/set_env.sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DABW_ENABLE_CANN=ON
cmake --build build -j4
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/install"
```

Before running AICPU_TS tests, [deploy the matching device kernel](docs/en/aicpu_ts.md) for the standard AICPU scheduler. Normal builds and installation leave the Toolkit unchanged.

For an offline build on Linux or macOS, omit the first line and the CANN option and use a fresh build directory. Copy the entire installation prefix to relocate the tool. Keep the relative layout of `bin/` and `share/`.

## Usage

```bash
./build/ascbandwidth --help
./build/ascbandwidth -l
./build/ascbandwidth -l --engine aicore --prog-mode simt
./build/ascbandwidth --plan --devices 0,1 -t pm_comparison
./build/ascbandwidth --devices 0 -t h2d_runtime d2h_runtime
./build/ascbandwidth --devices 0,1 -t d2d_write_channel_simt -b 4 -i 3
./build/ascbandwidth --devices 0,1 -t wq_cooperation --coop group --json-file run.json --csv run.csv
```

With no arguments the tool runs applicable tests on all visible devices. Use `--plan` to check the scope before running on allocated idle devices. `--devices` takes logical IDs in rank order. Use `-t` for names or groups, or `-p` for prefixes. `-b` sets MiB per flow, `-i` sets the sample count and `--loopCount` sets rounds per sample. The default aggregation is the median. `-j` prints JSON. Use `-v` for sample details, reuse flags and phase timings. Compatible plans within a testcase automatically reuse communication resources. Devices initialize in parallel by default. With `--fail-fast`, devices initialize on first use and plans run in their original order until the first error.

## Test coverage

The [64 tests](docs/en/testcases.md) cover host transfers, local memory, peer transfers, multi-peer traffic, queues, latency and comparisons. Filter by engine, API, programming model and protocol using `--engine`, `--api`, `--prog-mode` and `--protocol`. See the [capability matrix](docs/en/capabilities.md) and [architecture and measurement guide](docs/en/design.md).

## Limitations

Device support depends on the installed CANN interfaces and topology. Run `--doctor` to check the build and host libraries. The final line summarizes host library metadata. `PASS` means all versions match. Any difference yields `MISMATCH`. Incomplete metadata with no known differences yields `UNKNOWN`. Offline builds report `SKIPPED`. Exit code 0 indicates that the command completed. ABI, NPU and link checks are outside its scope.

[AICPU_TS](docs/en/aicpu_ts.md) is enabled by default. Device builds depend on private HCOMM interfaces and internal structure layouts. The scheduler must have access to the RTSQ at runtime. Check the deployment requirements after CANN or driver upgrades. To disable this engine, configure with `-DABW_ENABLE_AICPU_TS=OFF`.

[Changelog](CHANGELOG_en.md) · [License](LICENSE) · [Notices](NOTICE_en.md)
