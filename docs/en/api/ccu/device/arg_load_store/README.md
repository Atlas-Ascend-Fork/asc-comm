# Overview

<!-- md-trans-meta sourceCommit=6c62b4aff2ca91cc98477684ca9ec57942c57d0c translatedAt=2026-12-22T08:14:51.838Z pushedAt=2026-12-23T09:31:20.213Z nl=2 -->

`variable` is only a scalar placeholder at translation time and carries no valid value by itself. It must be associated with external data through the APIs in this section. To this end, this section provides a set of APIs for reading and writing between the internal `variable` of the CCU Kernel and external scalar values: it supports loading external data into `variable` and storing the value of `variable` to the outside.

## API List

- [load_arg](load_arg.md): Declares at translation time and loads parameters from the `taskArgs` injected by Host Launch at execution time.
- [load](load.md): Reads one or more `uint64_t` values from an on-chip memory address and writes them into `variable`. It supports immediate address and `variable` indirect addressing.
- [store](store.md): Writes the `uint64_t` values of one or more `variable` to an on-chip memory address. It supports immediate address and `variable` indirect addressing.
