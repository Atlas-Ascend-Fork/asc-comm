# Build & Test

## Environment Preparation

Before executing `build.sh`, source the CANN environment script to set environment variables (`build.sh` checks `ASCEND_HOME_PATH`, which must be configured whether building UTs or not).

```bash
# Default installation path (root user example; replace /usr/local with ${HOME} for non-root users)
source /usr/local/Ascend/cann/set_env.sh
# Custom installation path
# source ${install_path}/cann/set_env.sh
```

Refer to [Third-party Dependencies & Compatibility](./dependencies.md) for the list of basic environment and third-party dependencies.

## Build Instructions

When running the build script directly, it will perform basic environment checks. UT building must be triggered separately via dedicated build arguments.

```bash
bash build.sh
```

The default build reuses the existing `build/` directory and does not remove build artifacts. Run `bash build.sh --make_clean` explicitly when a clean build directory is required.

## Build Unit Tests

Use `-t` or `--test` to build UTs.

```bash
bash build.sh -t
```

Default build directory:

```text
build/ut-asccomm
```

## Delivery and Build Method

The asc-comm data plane artifacts fall into two delivery paths: AIV direct-drive interfaces and implementation, the CCU and CPU+Ts libraries with their public headers, and the AI CPU+TS public headers ship in the `asc-devkit` run package, while the AI CPU+TS device library and AICPU package ship in the `runtime` run package.

## Build a Development Run Package

To test local changes in an existing CANN environment, use the following command to package the asc-comm headers and build artifacts without rebuilding the full toolkit.

```bash
bash build.sh --pkg
```

By default, the development run package includes the AICPU device library `libasccomm_aicpu.so` and the AICPU package `asccomm_aicpu.tar.gz`. When the application starts, TSD loads the AICPU package onto the device as needed. By default, the driver checks the package signature during loading. The `asccomm_aicpu.tar.gz` package built from this repository has no signature header. On devices with signature verification enabled, [temporarily disable AICPU operator signature verification](#disable-aicpu-operator-signature-verification) before loading the package.

If your changes do not affect code that runs on the AICPU, you can run `bash build.sh --pkg --build_host_only` to skip building the AICPU device library. The resulting run package omits the device library `libasccomm_aicpu.so` and the unsigned AICPU package `asccomm_aicpu.tar.gz`. You can leave AICPU operator signature verification enabled.

The generated file is placed in `build_out/` by default:

```text
cann-asc-comm_9.3.0_linux-<arch>.run
```

`<arch>` is `aarch64` or `x86_64`. At packaging time, all `.h` and `.hpp` files under the following directories are collected recursively, and the build outputs are packaged as well:

| Repository scan directory | CANN installation directory |
| --- | --- |
| `src/aicore/legacy/hcomm/` | `asc/include/adv_api/hcomm/` |
| Other directories under `include/` | `asc/include/comm_api/`, preserving relative paths |
| Other directories under `src/` | `asc/impl/comm_api/`, preserving relative paths |
| Build output `libasccomm_ccu.so` | `lib64/libasccomm_ccu.so` |
| Build output `libccu_runtime.a` | `lib64/libccu_runtime.a` |
| Build output `libasccomm_cpu.so` | `lib64/libasccomm_cpu.so` |
| Build output `libasccomm_aicpu.so` | `<arch>-linux/devlib/device/libasccomm_aicpu.so` |
| Build output `asccomm_aicpu.tar.gz` | `opp/built-in/op_impl/aicpu/kernel/asccomm_aicpu.tar.gz` |
| `cmake/asccomm-config.cmake` | `lib64/cmake/asccomm-config.cmake` |

The installation paths follow the asc-devkit subpackage layout. Relative subdirectories within each source directory are preserved. Installation also creates this hcomm symbolic link:

```text
asc/include/comm_api/aicore/hcomm -> ../../adv_api/hcomm
```

For example, `include/aicore/ain/` is installed under `asc/include/comm_api/aicore/ain/`, and `include/ccu/` is installed under `asc/include/comm_api/ccu/`. `.cpp` and `.inc` files are not included as headers. New headers are included automatically the next time the package is built.

> Note: The run package does not remove files from the target CANN installation when they are absent from its manifest. Before validating a header deletion or rename, remove the corresponding old file from the target CANN installation.

Common options are listed below:

| Option | Description |
| --- | --- |
| `--full` | Install or update all packaged asc-comm files and hcomm links in full mode. |
| `--uninstall` | Restore original files from the baseline and remove files that were previously absent. |
| `--check` | Verify the run archive, payload, and dependency compatibility without modifying CANN. |
| `--install-path=<PATH>` | Select the Ascend installation root; defaults to `/usr/local/Ascend` for root or `$HOME/Ascend` for non-root users. |
| `--install-for-all` | Allow all users to read and access packaged files during installation; enabled by default for root. |
| `--force` | Discard user modifications to package-managed files during installation or uninstallation. |
| `--quiet` | Run quietly for scripted use. |
| `--list` | List files in the run package; provided by the makeself wrapper. |
| `-h`, `--help` | Display help information. |

`--full`, `--uninstall`, and `--check` are mutually exclusive operations; specify exactly one at a time.

### Inspect the Package

Before installation, verify the archive and payload checksums and print the package version, source commit, architecture, required asc-devkit, hcomm, and runtime versions, and file count. This does not modify CANN:

```bash
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run --check
```

List the files embedded in the run package:

```bash
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run --list
```

### Install

Install into the default Ascend root:

```bash
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run --full
```

Alternatively, select an installation location with an absolute path:

```bash
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run \
    --full --install-path=/path/to/cann
```

The installer tries the `--install-path` value itself, `<install-path>/cann`, and `<install-path>/ascend-toolkit/latest` as the CANN root. The resolved directory must contain `asc/include/adv_api/`, `asc/impl/adv_api/detail/`, and `share/info/`. The current user must own the resolved CANN root.

For a non-root installation that needs to be available to other users, run:

```bash
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run \
    --full --install-for-all --install-path=/path/to/cann
```

- Permission behavior follows the asc-devkit subpackage. A root installation sets header files to mode `555`, hcomm directories to mode `755`, and managed directories under `comm_api` to mode `555`.
- A non-root installation uses modes `550`, `750`, and `550` by default. With `--install-for-all`, it uses `555`, `755`, and `555`. The target CANN root and its parent directories must allow other users to read and traverse them; otherwise, the installer refuses to proceed.
- The installer saves existing managed files and valid hcomm links. It does not overwrite an incorrect link target or a regular file or directory occupying a link path.
- The package records the major and minor versions of asc-devkit, hcomm, and runtime, as well as the system architecture. The architecture must match. An incompatible dependency version produces a warning and installation continues.

### Disable AICPU operator signature verification

Use Ascend HDK 25.5.T2.B001 or later, and use the `npu-smi` tool provided with the Ascend HDK to disable signature verification. The following reference commands must be executed as the root user on the physical machine (using device 0 as an example).

```shell
npu-smi set -t custom-op-secverify-enable -i 0 -d 1    # Enable signature verification configuration
npu-smi set -t custom-op-secverify-mode -i 0 -d 0      # Disable user custom signature verification
```

Where:

- `-i` specifies the device ID, which is the NPU ID obtained from the `npu-smi info -l` command.
- `-d` specifies the attribute value for the corresponding configuration item.

> [!CAUTION]
> Disabling the driver security signature verification mechanism carries certain security risks. Users must ensure the security and reliability of custom communication operators to prevent malicious attacks.

### Reinstall

Install a new run package into the same CANN directory with `--full` to update it. Files from before the first installation remain available for later uninstallation.

If a package-managed file or link has been modified manually, reinstallation refuses to overwrite it. To discard those modifications, run:

```bash
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run \
    --full --force --install-path=/path/to/cann
```

`--force` cannot bypass the architecture or payload checks. It also cannot overwrite an incorrect link target or a regular file or directory occupying a link path.

### Uninstall

Restore the files to their pre-installation state. If `--install-path` was used for installation, pass the same path when uninstalling:

```bash
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run --uninstall
# Corresponding command for an installation with an explicit path
./build_out/cann-asc-comm_9.3.0_linux-<arch>.run \
    --uninstall --install-path=/path/to/cann
```

Uninstallation restores files and permissions that existed before installation and removes files and links created by the run package. If a package-managed file or link has been modified manually, uninstallation refuses to proceed. Add `--force` to the uninstall command to discard those modifications.

Installation, reinstallation, and uninstallation operations write logs. Root writes under `/var/log/ascend_seclog`, while non-root users write under `$HOME/var/log/ascend_seclog`. Process logs are appended to `ascend_install.log`, and operation audit records are appended to `operation.log`.

After installation, recompile the target Ascend C kernel before verification. Existing `.o` and `.bin` files are not updated automatically.

The run package version is read from `version.cmake` in the repository root. To specify the output directory and CANN environment used for packaging, invoke the packaging script directly:

```bash
bash scripts/package/build_package.sh \
    --cann_path=/path/to/cann \
    --output-dir=/path/to/output
```

## CMake Entry

The CMake entry for unit tests is:

```text
tests/ut/CMakeLists.txt
```

Common CMake variables:

| Variable | Description |
| --- | --- |
| `ASCEND_CANN_PACKAGE_PATH` | Path to the CANN package. If not explicitly specified, it is derived from environment variables by priority. |
| `PRODUCT_TYPE_LIST` | List of product types to build. Defaults to `ascend950pr_9599_AIV` and `ascend910B1_AIC`. |
| `TEST_MOD` | Filter for UT targets to execute. Defaults to `all`. |
| `ASCCOMM_UT_RUN_AFTER_BUILD` | Whether to run UTs after compilation. Defaults to `ON`. Set to `OFF` for compilation only. |

## GTest Dependency

UTs will search for system-installed GTest first. If GTest is unavailable locally, point `CANN_3RD_LIB_PATH` to the CANN third-party directory.

```bash
# 1. Load CANN environment variables first (test binaries load libruntime_common.so at runtime; skipping this causes RC=127 failures); replace ${install_path} with your CANN installation path (default /usr/local/Ascend, ${HOME}/Ascend for non-root users)
source ${install_path}/cann/set_env.sh
# 2. Use a dedicated build directory; do not reuse the build/ut-asccomm cache produced by build.sh -t
cmake -S tests/ut -B build/ut-asccomm-cmake -DCANN_3RD_LIB_PATH=<path-to-third-party>
cmake --build build/ut-asccomm-cmake
# 3. CCU and AICPU tests are registered in subdirectories; run CTest in each of them (same as build.sh -t)
(cd build/ut-asccomm-cmake/ccu_api && ctest --output-on-failure)
(cd build/ut-asccomm-cmake/aicpu_asccomm && ctest --output-on-failure)
```

> Note: CCU and AICPU tests are registered in the `ccu_api` and `aicpu_asccomm` subdirectories of the build directory, so `ctest` must be run inside each of them. Running `ctest` from the build root prints `No tests were found!!!` and exits with 0, which can be mistaken for a UT pass; use `ctest -N` first to confirm test registration.
> 
> Direct `cmake` invocation bypasses the `set_env()` check performed by `build.sh`, so `source set_env.sh` first. Also, `build.sh -t` builds to `build/ut-asccomm` by default; reconfiguring that existing cache fails because the cached third-party (e.g. mockcpp) source directory no longer matches (`The source ".../mockcpp/CMakeLists.txt" does not match the source "... used to generate cache"`). Use a dedicated build directory (e.g. `build/ut-asccomm-cmake`) or clean the stale cache first.

You may also pass the CANN third-party directory via the build script:

```bash
bash build.sh -t --cann_3rd_lib_path=<path-to-third-party>
```

## Build and Run Samples

`examples/aicore/asccomm/01_asccomm_urma_write_read_nbi` provides a point-to-point communication sample using AIV direct-driven URMA `write_nbi` and `read_nbi`. This sample adopts an independent CMake project for building:

```bash
source /usr/local/Ascend/cann/set_env.sh
cd examples/aicore/asccomm/01_asccomm_urma_write_read_nbi
mkdir -p build
cd build
# For Ascend 960DT, replace dav-3510 with dav-9201 in the CMake command.
cmake -DCMAKE_ASC_ARCHITECTURES=dav-3510 ..
make -j
```

The sample executable forks all rank processes internally and can be launched as follows:

```bash
./asccomm_write_read_nbi tcp://127.0.0.1:29623 <nranks>
```

The sample supports Ascend 950PR&950DT products and Ascend 960DT products and requires CANN 9.3.0 or later. At least two NPUs are required to run the sample; single-NPU environments only support compilation verification.
