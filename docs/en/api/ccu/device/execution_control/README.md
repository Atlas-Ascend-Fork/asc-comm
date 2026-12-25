# Overview

<!-- md-trans-meta sourceCommit=6c62b4aff2ca91cc98477684ca9ec57942c57d0c translatedAt=2026-12-22T08:31:07.495Z pushedAt=2026-12-23T09:31:20.229Z nl=2 -->

Provides flow control APIs inside the CCU kernel for orchestrating tasks such as conditional branches, concurrent loops, and function blocks. The three subclasses are selected based on applicable scenarios:

| Subclass | Application Scenario | API |
| --- | --- | --- |
| Software branch/loop | Complex control flow logic with nesting; any CCU API can be used inside the loop body | [CCU_IF](CCU_IF.md), [CCU_ELSE](CCU_ELSE.md), [CCU_WHILE](CCU_WHILE.md), [CCU_DO](CCU_DO.md) |
| Hardware Loop | A large number of iterations with the same structure; only local data movement operations are used inside the loop body, pursuing minimal instruction overhead | [loop](loop.md), [loop_group](loop_group.md) |
| Function block | The same piece of logic is called twice or more within the kernel, generating only one copy of instructions to save instruction space | [func](func.md), [call_func](call_func.md) |

## Working Mechanism in the Two Phases

The flow control APIs complete definition and composition at translation time, and are driven by CCU hardware at execution time. The three subclasses address different orchestration requirements: software branches organize execution paths through flexible conditional jumps, hardware Loops implement loops through hardware iteration while pursuing minimal instruction overhead, and function blocks allow the same piece of logic to generate only one copy of instruction and be reused across multiple call sites. The three are also often used in combination—orchestrating Loops within a branch, and handing the loop body of a Loop or the logic of a function block over to `func` to carry.

The behavior of the APIs within each subclass in the two phases is as follows.

**Software branch**: `CCU_IF` is a macro that is expanded along with the Kernel function body at translation time, and the API calls inside the then code block are recorded as instructions. At execution time, the hardware computes the condition; if it is satisfied, the then code block is executed; otherwise, a jump is made to the block exit.

**Hardware loop**: The API is divided into two steps: definition and composition.

1. Construct [loop](loop.md): execute the loop body lambda carried by `func`, and record the logic as a copy of loop body instructions.
2. Construct [loop_group](loop_group.md): write the iteration parameters (loop count, address offset) and copy parameters of each `loop`, and compose the hardware loop instruction. A `loop` must be added to a `loop_group`; otherwise, no loop effect is produced.

At execution time, when the LoopEngine (the concurrent execution engine of the CCU) executes to the loop instruction, it iteratively executes the loop body according to the configured parameters, updating the data address by the offset in each round. The multiple copies of the loop body replicated by `loop_group` execute in parallel.

**Function block**: The API is divided into two steps: definition and call.

1. Construct [func](func.md): only the lambda is recorded, and no instruction is generated. `func` has two purposes—serving as a loop body handed over to `loop`, or serving as a function block called by [call_func](call_func.md).
2. Call [call_func](call_func.md): on the first call, the lambda is executed, composed into a copy of function block instructions, and a jump instruction is appended. Subsequent calls only append a jump instruction.

At execution time, when the hardware executes to the jump instruction, it enters the function block, and one copy of instructions is reused in multiple places.

> [!NOTE] Note
>
> - Nesting a hardware Loop within a software branch is allowed.
> - A software branch cannot be used inside the loop body of a hardware Loop. The code does not report an error, but the hardware exhibits undefined behavior.

## API List

- [CCU_IF](CCU_IF.md)
- [CCU_ELSE](CCU_ELSE.md)
- [CCU_WHILE](CCU_WHILE.md)
- [CCU_DO](CCU_DO.md)
- [loop](loop.md)
- [loop_group](loop_group.md)
- [func](func.md)
- [call_func](call_func.md)
