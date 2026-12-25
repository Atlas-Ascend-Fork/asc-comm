# ccu_kernel_arg

<!-- md-trans-meta sourceCommit=07c5ba5f75513b809a7b91951afc4047bb084e06 translatedAt=2026-12-22T08:11:45.287Z pushedAt=2026-12-23T09:31:20.209Z nl=2 -->

## Function Description

The header file is `#include <ccu/ccu_api/asc_ccu.h>`

`ccu_kernel_arg` is the orchestration context parameter type (`void*`) of a CCU Kernel function. It is used to pass user-defined parameters (such as the Channel handle, rank information, and reservation handle) to the Kernel function body when the Kernel is directly called through `<<<>>>`.

The fixed last formal parameter type of a Kernel function is `ccu_kernel_arg`. When the Kernel function body is executed during the translation phase, this formal parameter is cast to a user-defined parameter structure pointer to read its content. Therefore, the value carried by `kernelArg` is visible during the translation phase and can be fixed into instructions (unlike taskArgs, which is declared through `load_arg` and whose actual value is injected by the hardware only during the execution phase).

## Type Definition

`ccu_kernel_arg` is defined in `ccu/ccu_api/ccu_types.h`:

```c
typedef void* ccu_kernel_arg;
```

## Usage

- On the Host side, define a parameter structure (for example, `struct CcuTransferKernelArg {...}`), fill in its content, and pass its pointer as the last actual argument of the `<<<>>>` direct call.
- In the Kernel function body, `static_cast` the `ccu_kernel_arg` formal parameter to the structure pointer and then access its members.
- The caller must manage the lifetime of the parameter memory: the parameter memory must remain valid from the direct call dispatch until stream synchronization completes.

## Constraints

- `ccu_kernel_arg` is of the `void*` type and performs no type checking. The structure definition must be consistent between the Host side and the Kernel side.
- It is recommended to pass only the orchestration information that needs to be read during the translation phase through `kernelArg`. Data that changes with each dispatch should be passed through taskArgs (with [load_arg](../device/arg_load_store/load_arg.md)) to reuse the same translated Kernel instructions.

## Examples

```cpp
// Host side: Assemble the orchestration context and dispatch it through a direct call.
// To simplify the example, error handling is omitted. myRank, rankSize, inputAddr, schd, insHandle, and stream
// are existing variables in the user context (from communicator query, task parameters, CCU instance query, and stream creation, respectively).
#include <memory>

struct CcuTransferKernelArg {
    ChannelHandle channels[2]{};
    uint32_t rankId{0};
    uint32_t rankSize{0};
};
auto kernelArg = std::make_shared<CcuTransferKernelArg>();
kernelArg->rankId = myRank;
kernelArg->rankSize = rankSize;
CcuTransferKernel<<<schd, insHandle, stream>>>(inputAddr, kernelArg.get());
aclrtSynchronizeStream(stream);
```

```cpp
// Kernel side: The last formal parameter is fixed as ccu_kernel_arg. Cast it and read the content (to simplify the example, error handling is omitted).
__ccu_host__ void CcuTransferKernel(uint64_t inputAddr, ccu_kernel_arg arg)
{
    auto* kernelArg = static_cast<CcuTransferKernelArg*>(arg);
    if (kernelArg == nullptr || kernelArg->rankSize != 2U) {
        return;
    }
    // Use members such as kernelArg->channels...
}
```
