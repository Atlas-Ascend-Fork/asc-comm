# CCU Direct Flow Control Sample

## Overview

This sample demonstrates the flow-control APIs on the CCU dataplane across four application scenarios: software control-flow macros, the config-based hardware loop, call_func function blocks, and variable-to-variable comparison. The sample uses a fixed 2 ranks, with 4 FP32 input elements per rank, and selects the sample scenario through the compile-time parameter `SCENARIO_NUM`.

- Scenario 1 verifies the software control-flow macros with a path-bit accumulator: `CCU_DO` + `CCU_WHILE` loops once and sets 0b0001; the standalone `CCU_WHILE` loops once and sets 0b0010; the standalone `CCU_IF` takes the true branch and sets 0b0100; `CCU_IF` + `CCU_ELSE` takes the else branch and sets 0b1000. When all four paths execute as expected, `result == 0b1111` is written to the first 8 bytes of the output and checked bit-exactly on the host; any mismatch fails the check. It also demonstrates the local_notify overloads of `event_record("tag", mask)`/`event_wait("tag", mask)` (same-die cross-kernel synchronization).
- Scenario 2 calls the config-based forms of `ccu::loop`/`ccu::loop_group` (iteration parameters fixed at compile time through `ccu_loop_config`/`ccu_loop_group_config`), with a zero-argument lambda body that only performs local copy and wait.
- Scenario 3 calls the parameterized function block of `ccu::call_func`: five variables (source/destination addresses and tokens, and the length) are passed in as arguments, while the address, `ccu_buffer`, and event resources are created inside the function block, which encapsulates the two-leg staged copy via the CCU Buffer. The block is synthesized on the first call, so its instructions are generated only once.
- Scenario 4 demonstrates the variable-to-variable comparison exclusive to the Ascend 960DT series products: both operands of `CCU_IF(var >= var)` are variables, whose values are taken from registers at run time. It also covers the shift (`<<`) and bitwise-OR-assign (`|=`) operators exclusive to 960DT: the true branch sets 0b11 and shifts left by two bits, then the false branch goes to `CCU_ELSE` and ORs the low bits back; when all paths execute as expected, `result == 0b1111` is written to the first 8 bytes of the output and checked bit-exactly on the host. Only the `dav-9201` architecture is supported; when built for other architectures, running this scenario prints `test skip!` at the entry and exits without executing the case.

Ranks exchange output addresses and tokens through channels and synchronize remote writes before the kernel ends; scenarios 2 and 3 use events to track transfer completion.

## Supported Products and CANN Versions

| Product | CANN Version |
| --- | --- |
| Ascend 950PR&950DT series products | >= CANN 9.1.0 |
| Ascend 960DT series products | >= CANN 9.3.0 |

## Directory Structure

```text
13_ccu_flow_control
├── CMakeLists.txt        // CMake build file
├── README.md             // Chinese sample description
├── README_en.md          // English sample description
├── run.sh                // One-step build-and-run script
├── main.asc              // Host flow
└── ccu_flow_control_kernel.h // Kernel-side implementation
```

## Sample Description

### Sample Specification

| Item | Description |
| --- | --- |
| Communication mode | CCU flow control in an HCCL communication domain |
| Invocation | Direct CCU kernel launch with `<<<>>>` |
| application scenario | Selected through the compile-time parameter `SCENARIO_NUM`, with values 1 through 4 |
| Data type | FP32 |
| Per-rank input size | 4 FP32 elements |
| Supported ranks | Fixed at 2 |

### Implementation Flow

1. Initialize ACL and the HCCL communication domain, and create a fixed 2 ranks.
2. Initialize the input of rank0 to `[1, 2, 3, 4]` and the input of rank1 to `[5, 6, 7, 8]`.
3. Acquire CCU channel and CCU instance resources based on the HCCL communication domain.
4. Obtain the input and output memory tokens through `HcommCcuGetMemToken` and prepare CCU task arguments.
5. Directly launch the CCU kernel through `CcuFlowControlKernel<<<schd, insHandle, stream>>>`.
6. Inside the kernel, first exchange the output addresses and tokens; then execute the software control-flow macros, the config-based hardware loop, the call_func function block, or the variable-to-variable comparison according to the scenario compiled from `SCENARIO_NUM`, and use events to track transfer completion and synchronize remote writes.
7. Synchronize the stream, copy the result back to the host, check it against the scenario expectation, and print `PASS` or `FAIL`.
8. Destroy the HCCL communication domain, stream, and device memory.

## Build and Run

Perform the following steps in the sample root directory to build and run the sample. This sample supports only the NPU run mode.

- Configure environment variables

  Configure the development environment according to how the CANN development kit package is installed, and enable CCU scheduling mode.

  ```bash
  source ${install_path}/cann/set_env.sh
  export HCCL_OP_EXPANSION_MODE=CCU_SCHED
  ```

  > **Note:** `${install_path}` is the CANN package installation directory. If no installation directory is specified, the package is installed in `/usr/local/Ascend` by default.

- Run the sample

  Run the following command in the sample directory.   Set `SCENARIO_NUM` to any value from `1` to `4` to build and run each of the four application scenarios; scenario 4 additionally
  requires `CMAKE_ASC_ARCHITECTURES=dav-9201`, for example `CMAKE_ASC_ARCHITECTURES=dav-9201 SCENARIO_NUM=4 bash run.sh`.

  ```bash
  SCENARIO_NUM=1 bash run.sh
  ```

- Build options

  | Option | Possible values | Description |
  | --- | --- | --- |
  | `CMAKE_ASC_ARCHITECTURES` | `dav-3510`/`dav-9201` | NPU architecture, corresponding to the Ascend 950PR&950DT series products/Ascend 960DT series products. The default value is `dav-3510` |
  | `SCENARIO_NUM` | `1`~`4` | application scenario: 1 control-flow macros + local notify, 2 config-based hardware loop, 3 call_func function block, 4 variable comparison (`dav-9201` only). The default value is `1` |

- Expected result

  The input of rank0 is `[1, 2, 3, 4]`, and the input of rank1 is `[5, 6, 7, 8]`. The expected outputs of the four scenarios are as follows:

  | Scenario | API | rank0 output | rank1 output |
  | --- | --- | --- | --- |
  | 1 | Control-flow macros + `local_notify` | first 8 bytes of output are `0b1111` | first 8 bytes of output are `0b1111` |
  | 2 | Config-based `loop`/`loop_group` | `[1, 2, 3, 4]` | `[5, 6, 7, 8]` |
  | 3 | `call_func` parameterized function block | `[1, 2, 3, 4]` | `[5, 6, 7, 8]` |
  | 4 | Variable comparison `CCU_IF(var >= var)` (with `<<` and `|=`) | first 8 bytes of output are `0b1111` | first 8 bytes of output are `0b1111` |

  Every rank prints `PASS`. If any rank prints `FAIL`, the check result does not match the expectation.

## Notes

- At least two NPUs are required to run the sample. A single-NPU environment supports compilation verification only.
- Set `HCCL_OP_EXPANSION_MODE=CCU_SCHED` before running the sample.
