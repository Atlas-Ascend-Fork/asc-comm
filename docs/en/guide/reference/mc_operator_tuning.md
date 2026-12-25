# MC² Operator Performance Tuning Case

<!-- md-trans-meta sourceCommit=2b91cda73cb3a8737cf60aa8727f573d622e0bf9 translatedAt=2026-12-22T07:37:46.445Z pushedAt=2026-12-23T09:31:28.300Z nl=2 -->

## Case Introduction

The performance benefit of the MC² operator mainly comes from the parallel execution of communication and computation. Specifically, the input data is tiled into multiple sub-blocks, and the computation and communication tasks of the sub-blocks form two pipelines. Through the parallel execution of tasks on the two pipelines, pipeline masking is achieved, thereby improving operator performance. As shown in the figure below, in the scenario where the MC² operator performs Matmul computation first and then communication, the input cube is tiled into two blocks along the M axis. The Matmul computation of the second data block and the communication of the first data block can be executed in parallel, thereby masking the computation and communication time with each other. In all figures in this section, MM represents Matmul computation, and Comm represents the communication task.

![](figures/mc2_pipeline_overview.svg)

This case describes how to analyze the performance benefit of the MC² operator and how to formulate a proper data tiling strategy. For complete examples of the MC² operator, see the [MatmulAllReduce example](https://gitcode.com/cann/ops-transformer/tree/9.3.0/mc2/matmul_all_reduce), [MatmulReduceScatter example](https://gitcode.com/cann/ops-transformer/tree/9.3.0/mc2/matmul_reduce_scatter_v2), and [AllGatherMatmul example](https://gitcode.com/cann/ops-transformer/tree/9.3.0/mc2/all_gather_matmul_v2).

> [!NOTE] Note
> The preceding MC² operator examples all deliver computation and communication tasks through a single Kernel Launch and do not support directly launching the operator using the `<<<>>>` kernel function call operator. This corresponds to the [development mode of sharing a single Kernel Launch for computation and communication](../communication_op_dev/mc2_operator_impl/single_kernel_launch.md). The Ascend 950PR & 950DT products also supports the method of delivering computation and communication through separate Kernel Launches, which can use the `<<<>>>` kernel function call operator. For details, see [development mode of dispatching separate Kernel Launches for computation and communication](../communication_op_dev/mc2_operator_impl/separate_kernel_launch.md).

## Obtaining Performance Data

Obtain the operator performance data by using the msOpProf operator tuning tool:

- Obtain the performance data of actual environment execution, including the proportion of each pipeline. For the method, see "[Operator Practice Reference > Performance Analysis > Obtaining Performance Data](https://gitcode.com/cann/asc-devkit/blob/9.3.0/docs/en/guide/operator_practice/performance_analysis/collect_performance_data.md)" in the *Ascend C Operator Development Guide (Computation)*.
- Obtain the simulated performance data (instruction pipeline diagram), including the occupied intervals of each pipeline stage, so that the dependencies between pipeline stages can be observed and the parallel efficiency can be optimized.

## Analyzing Key Bottlenecks

The performance benefit formula of the MC² operator is as follows:

Serial time consumption of operators before fusion = computation operator time consumption before fusion + communication operator time consumption before fusion

MC² operator benefit = (serial execution time of operators before fusion - execution time of the MC² operator after fusion) / serial execution time of operators before fusion

The execution time of the MC² operator after fusion is constrained by the following factors, which affect the operator performance benefit.

- Factor 1: Difference in execution time between computation and communication

  If the execution time of the computation and communication tasks differs little, after fusion, the computation and communication of the MC² operator are executed in parallel, achieving pipeline masking and yielding a large performance benefit.

  If the execution time of the computation and communication tasks differs greatly, after fusion, the computation and communication within the MC² operator are executed in parallel, but only a small amount of time can be masked. The overall execution time of the operator is close to that of the unsplit serial execution, in which case a large performance benefit cannot be obtained.

  ![](figures/time_diff_compute_comm.svg)

- Factor 2: Expansion of computation or communication execution time caused by data tiling

  After the input data is tiled, the original whole data block is split into several small data blocks, and Matmul computation or communication tasks are performed on these small data blocks respectively. Compared with the case before tiling, the execution time of the computation or communication task may expand (that is, the execution time becomes longer). The causes of this expansion include: the tiled data blocks are too small, which reduces the efficiency of computation or communication; too many tiled data blocks increase additional scheduling overhead; and after parallel execution, computation and communication conflict in accessing the L2 cache or device memory. Taking Matmul computation as an example, the following briefly describes the possible expansion of execution time after data tiling.

  - No expansion:

    Before data tiling, the Matmul execution time is 200 us. The Matmul input is evenly split into two blocks. Assume that after splitting, the Matmul execution time of each data block is 100 us. Through parallel execution of computation, the actual performance gain is 100 us, as shown in the figure below.

    ![](figures/split_no_expansion.svg)

  - Moderate expansion:

    Before data tiling, the Matmul execution time is 200 us. The Matmul input is evenly split into two blocks. Assume that after splitting, the Matmul execution time of each data block is 150 us. Through parallel execution of computation, the actual performance gain is 50 us, as shown in the figure below.

    ![](figures/split_moderate_expansion.svg)

  - Severe expansion:

    Before data tiling, the Matmul execution time is 200 us. The Matmul input is evenly split into two blocks. Assume that after splitting, the Matmul execution time of each data block is 200 us. Through parallel execution of computation, the actual performance gain is a degradation of 50us, as shown in the figure below.

    ![](figures/split_severe_expansion.svg)

Based on the preceding analysis, scenarios where computation and communication execution times are relatively balanced achieve better pipeline masking and performance gains. Meanwhile, the performance gain is also affected by the execution time expansion caused by data tiling. The following sections describe how to formulate a data tiling strategy to achieve the optimal pipeline masking effect.

## Designing an Optimization Solution

Take the MatmulAllReduce operator on the Atlas A2 products as an example, where the input data format is ND and the data type is half. In this operator, computation execution comes first and the communication task comes second. Assume that in the Matmul computation, the shape of the left cube is \[M, K\], the shape of the right cube is \[K, N\], and the communication object in the operator is the output cube of Matmul. Then the input shape of the communication task is \[M, N\]. Because the K axis exists only in the Matmul computation, when the K axis is large, the computation workload is large and the computation execution time is greater than the communication execution time, in which case computation is the bottleneck (bound) of the operator. Conversely, when the K axis is small, the computation workload is small and the computation execution time is less than the communication execution time, in which case communication is the bottleneck of the operator. Before formulating the data tiling strategy, perform the computation and communication tasks on the original cube separately, and determine the bound scenario based on the execution time of the two tasks.

The data tiling strategy of this operator must meet the following requirements:

- Only split the M axis. Because the HCCL API called by the communication task requires the tiled data memory to be contiguous, if the N axis is split, each row of data is cut off, causing the memory of the communication data to be non-contiguous and failing to meet the communication requirement. If the M axis is split, each row of data is memory-contiguous and meets the communication requirement.
- If A represents a long block and B represents a short block, only the form of A or B arranged continuously can be produced, for example, AAAB, BAAA, and so on.

As described above, the goal of data tiling is to achieve as much pipeline masking as possible. Based on the difference in execution time between the computation and communication tasks, the actual scenario can be decomposed into the following two specific scenarios, each of which has its own subdivided tiling goal.

- Computation bound:

  For the same data block after tiling, the computation execution time is greater than the communication execution time. In this case, **computation is continuous**, and **the tail block of communication must be short**.

  The computation bound schematic diagram is as follows: <a id="fig_calc_bound"></a>  
  ![](figures/calc_bound.svg "computation bound schematic diagram")

- Communication bound:

  For the same data block after tiling, the communication execution time is greater than the computation execution time. In this case, **communication is continuous**, and **the head block of computation must be short**.

  The communication bound schematic diagram is as follows: <a id="fig_comm_bound"></a>  
  ![](figures/comm_bound.svg "communication bound schematic diagram")

**Prerequisites:**

Before the final data tiling, the following prerequisites must be completed: determine the bound scenario, and fit the formulas for the relationship between the data volume and the execution time of Matmul computation and AllReduce communication respectively. The specific steps are as follows.

1. Execute the Matmul computation and AllReduce communication tasks on the input data separately, collect the execution time using the msOpProf tool, and determine the task with the longer time as the corresponding bound scenario. For example, if the communication execution time is longer than the computation execution time, it is a [communication bound scenario](#fig_comm_bound).
2. Split the input data along the M axis into several data blocks with M-axis lengths of 256, 512, 768, 1024, and 2048 respectively. The block size can be adjusted based on the actual situation.
3. Perform AllReduce communication on the data blocks obtained in step 2 separately, collect the execution time using the msOpProf tool, and obtain the execution time t<sub>1</sub>, t<sub>2</sub>, ..., t<sub>n</sub> of each data block. Then, plot and analyze the relationship between the data volume and the corresponding execution time, and fit the formula t = CostComm\(m\), where m indicates the M-axis length of the data block, t indicates the communication execution time of the data block, and CostComm indicates the mapping relationship between m and t obtained by fitting. This mapping relationship is generally linear. If it does not satisfy the linear relationship, segment fitting can be used. An example is as follows:

   ![](figures/mc2excel1.png)

   ![](figures/mc2excel2.png)

    The data volume x = m \* N \* sizeof\(dataType\), in bytes. The fitted formula is expressed as:

    - <a id="li_fit_comm_formula"></a>When x is less than 8 MB: `t = -0.9698202 * x * x + 27.0622573 * x + 14.769`, in us.
    - When x is greater than or equal to 8 MB: `t = 13.58491263 * x + 61.508333`, in us.

4. Perform Matmul computation on each data block obtained by splitting in step 2, collect the computation execution time t of each data block in the same way as in step 3, and fit the formula t = CostMM\(m\) for the relationship between the M-axis length and the computation execution time. CostMM is the mapping relationship between m and t obtained by fitting.

**Splitting algorithm steps:**

1. Based on the shape of the input cube (M, K, N), set an appropriate short block length for tiling along the M axis according to empirical values. In the following expressions, a, b, and c represent candidate short block lengths given based on empirical values. After substituting K and N into the following three expressions, take the maximum value of a, b, and c as m0, which is the selected short block length.
    - `a * K * N >= 4 * 1024 * 1024 * 1024`, where a takes the minimum value of the inequality
    - `b * K * N / 1024 + b * N >= 6 * 1024 * 1024`, where b takes the minimum value of the inequality
    - `c >= 3 * 128`, where c takes the minimum value of the inequality
    - `m0 = max(a, b, c)`

2. Based on the short block length m0 and the fitting formula, obtain the computation execution time t0 = CostMM\(m0\) \* 1.15 and the communication execution time t1 = CostComm\(m0\) \* 1.15.

    Note: When communication and computation are executed in parallel, memory bandwidth contention may occur, increasing the execution time. Based on experience, a coefficient of 1.15 is generally multiplied in the fitting formula. You can adjust this coefficient based on actual measurements.

3. Based on the short block length, balance the communication and computation according to the [computation bound schematic diagram](#fig_calc_bound) or the [communication bound schematic diagram](#fig_comm_bound) to obtain the long block length. The long block length should be aligned to 128 elements as much as possible to ensure computation affinity. This case is a [communication bound scenario](#fig_comm_bound). Here, balancing means matching the communication time of the short block with the computation time of the long block: take t1 as the computation execution time of the long block and substitute it into the formula t1 = CostMM(m1) to calculate m1, which is the long block length.
4. Based on the short block length m0, the long block length m1, and the original M-axis length M, obtain the long block count `count = (M - m0) / m1`. This tiling strategy requires that the remaining M-axis length is not less than one long block, that is, `M - m0 >= m1`, to ensure `count >= 1`. If `M - m0 < m1` (including the case of `M < m0`), the remaining length cannot accommodate a valid long block. In this case, fall back to no tiling: process the entire M axis as a single data block of length M, and terminate the subsequent long block count calculation, long block length adjustment, and 128-alignment steps. If the short block length m0 needs to be reselected, explicitly check that the new `M - m0` is still not less than one valid long block, that is, `M - m0 >= m1`; otherwise, the tiling condition is not met. This expression generally cannot be divided evenly, in which case the following processing is required:
    - Discard the fractional part of the result and keep the integer part as the number of blocks.
    - Because the fractional part is discarded, the M-axis length has a remainder. Therefore, adjust the long block length `m1 = (M - m0) / count`.
    - To maintain computation affinity, adjust the long block length m1 to 128-byte alignment, that is, round down to an integer multiple of 128, and update the long block length m1.
    - Because after adjusting m1, the M-axis length still has a remainder, adjust the short block length `m0 = M - (m1 * count)`.
    - Finally, obtain the short block length m0, the long block length m1, and the number of long blocks count.

## Verifying the Performance Gain of the Optimization Solution

- Develop a splitting strategy and verify the performance gain

    In this MatmulAllReduce example, the input cube shape is M=4096, K=3072, N=8192, the data type is half, and the number of cores is 8. According to data collected by the msOpProf tool before fusion, the Matmul computation execution time of this input is 803 us, the AllReduce communication execution time is 1071 us, and the total time consumption is 1874 us, which is a communication bound scenario. According to the splitting algorithm described above, the specific splitting of this example is as follows:

    1. Based on empirical values, select the short block (in a bound scenario, the short block is the head block, that is, the first data block after tiling) M-axis length m0 as 384. Then the communication data size x is: `384 * 8192 * 2 / 1024 / 1024 = 6MB`. According to the [communication fitting formula](#li_fit_comm_formula), the estimated communication execution time is 143us. Considering possible memory bandwidth conflicts, multiply by a factor of 1.15 to obtain a communication execution time of 164us.
    2. Compute the M-direction length of the long block. Based on the short block communication time, the computation execution time of the long block is balanced to be the same 164 us, and the length m1 is estimated to be 768 according to the computation fitting formula.
    3. Based on M=4096, m0=384, and m1=768, calculate the long block count: `(4096 - 384) / 768 = 4.83`, rounded down to 4.
    4. Based on the short block length m0=384 and the long block count 4, adjust the long block length m1: `(4096 - 384) / 4 = 928`, rounded down and aligned to 128, adjusting m1 to 896.
    5. Based on the long block length m1=896 and the long block count 4, adjust the short block length m0: `4096 - 896 * 4 = 512`.
    6. Finally, the original input cube is tiled into 5 data blocks with lengths: {512, 896, 896, 896, 896}.

    As shown in the following code, set the formulated tiling strategy in the tiling code of the operator. Tested with this tiling strategy, the execution time of the operator after fusion is 1262us, so the performance benefit of the fused operator is `(1874 - 1262) / 1874 = 32.7%`.

    ```cpp
    MatmulAllReduceCustomTilingData *tiling = context->GetTilingData<MatmulAllReduceCustomTilingData>();
    tiling->param.rankDim = 8;
    tiling->param.tileM = 512; // short block size
    tiling->param.tileNum = 1; // short block count
    tiling->param.tailM = 896; // long block size
    tiling->param.tailNum = 4; // long block count
    tiling->param.rankM = 4096;
    tiling->param.rankN = 8192;
    tiling->param.rankK = 3072;
    tiling->param.isTransposeA = 0;
    tiling->param.isTransposeB = 0;
    tiling->param.cToFloatLen = 0;
    tiling->param.nd2NzWorkLen = true;
    tiling->param.dataType = static_cast<uint8_t>(HCCL_DATA_TYPE_MAP.at(aType));
    ```

- Adjust for splitting expansion

    As mentioned above, data tiling causes expansion of the computation or communication execution time, making the measured results deviate from the theoretical values. For example, when the number of blocks is large, the expansion of the execution time has a greater impact on performance, which may reduce the performance gain or cause performance degradation. Therefore, the tiling strategy ultimately needs to be adjusted based on the theoretical tiling strategy described above, combined with actual measurements.

## Summary

The MC² operator obtains a performance benefit through the parallel execution of computation and communication after data tiling, but it is affected by the execution time expansion after data tiling. The main method of performance tuning for the MC² operator is to formulate a data tiling strategy. Developers need to derive an ideal tiling strategy through theoretical analysis, then adjust it based on actual measurement results, and finally find the optimal tiling strategy.
