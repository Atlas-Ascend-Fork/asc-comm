# AIN Samples

English | [简体中文](./README.md)

This directory provides ain one-sided communication samples. ain targets the operator Kernel side and issues `put`/`get`/`signal` one-sided operations over symmetric windows through the `asc::ain` template.

## Sample List

| Sample | Description |
| --- | --- |
| [01_basic_ring](./01_basic_ring/README_en.md) | Demonstrates point-to-point one-sided `put`/`get` communication over the AIN interface in a multi-card ring scenario, with synchronization and result verification through `ain_barrier_session`. |
| [02_all_gather_matmul](./02_all_gather_matmul/README_en.md) | Combines AIN Get and Blaze BlockMmad for AllGatherMatmul, with communication-computation overlap, serial baselines, and result verification. |

## Usage Notes

- The samples support Ascend 950PR&950DT products and Ascend 960DT products. See each sample README for the exact CANN version requirement.
- At least two NPUs are required to run the samples. Single-NPU environments only support compilation verification.

See the README in each sample directory for build commands, expected results, and notes.
