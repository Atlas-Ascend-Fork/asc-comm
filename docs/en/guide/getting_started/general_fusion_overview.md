# Introduction to MC² Operators

<!-- md-trans-meta sourceCommit=9c21ba612fe0a349a6578aed7d4b0626e8e36cdf translatedAt=2026-12-22T07:28:49.562Z pushedAt=2026-12-23T09:31:28.284Z nl=2 -->

## Intended Audience

This manual is intended for developers who have mastered the basics of Ascend C computing operator programming and HCCL collective communication. Before learning this manual, it is recommended that you read the relevant knowledge in [Ascend C Operator Development (Computing Type)](https://gitcode.com/cann/asc-devkit/blob/9.3.0/docs/en/guide/index.md) and [HCCL Collective Communication Library](https://gitcode.com/cann/hccl/blob/9.3.0/docs/en/user_guide/README.md).

## MC² Operator

Compared with general computing or data movement operators, an MC² operator fuses the originally serially executed communication and computing operations into one. By partitioning data inside the operator, it enables communication and computing tasks to execute in parallel within the operator, thereby improving operator performance.

As shown in the following figure, during serial execution, the ideal total time of the communication operator and the computing operator is the sum of their execution times. In an MC² operator, after the data that requires communication and computing is partitioned, the amount of data for a single communication and computing operation is reduced, and the communication and computing tasks are executed in an interleaved manner over multiple rounds, enabling computing and communication to run in a pipelined parallel fashion. As a result, the theoretical execution time is greatly shortened, bringing performance benefits.

**Figure 1**  Comparison of theoretical execution time before and after communication-computing fusion<a id="fig_comm_fusion_time"></a>
![](figures/comm_fusion_time.png "Comparison of theoretical execution time before and after communication-computing fusion")

## Scenarios and Benefits

As model scales continue to grow, training and inference on a single device gradually face bottlenecks in computing power, memory capacity, and energy efficiency. Distributed parallel computing therefore becomes the mandatory technical path for large model training and inference. Based on the dependency relationship between communication and computing tasks, the communication and computing tasks in distributed training and inference can be divided into two types:

- Weakly dependent computing-communication task

  The result of communication or computing is not immediately used by the other party. Although a dependency relationship exists between the two, other independent computing or communication tasks can be scheduled in between. As shown in [Figure 2](#fig_weak_task), communication 1 has a dependency relationship with computing 1-2 and computing 4, and has no dependency relationship with computing 1-1, computing 2-1, computing 2-2, and computing 3; communication 2 has a dependency relationship with computing 2-2 and computing 4, and has no dependency relationship with computing 2-1 and computing 3. Therefore, both communication 1 and communication 2 have a large pipeline space and can be hidden by independent computing tasks. As shown in [Figure 3](#fig_weak_sched), both communication 1 and communication 2 can be hidden by independent computing tasks. In the model, such independent communication and computing can achieve task-level parallelism without operator fusion. Therefore, weakly dependent computing-communication tasks are not suitable for computing-communication fusion scenarios.

  **Figure 2**  Schematic diagram of a weakly dependent computing-communication task<a id="fig_weak_task"></a>  
  ![](figures/weak_task.png "Schematic diagram of a weakly dependent computing-communication task")

  **Figure 3**  Scheduling simulation schematic diagram of a weakly dependent computing-communication task<a id="fig_weak_sched"></a>  
  ![](figures/weak_sched.png "Scheduling simulation schematic diagram of a weakly dependent computing-communication task")

- Strongly dependent computing-communication task

  The result of communication or computation is immediately used by the other party, and a tight dependency relationship exists between the two. As shown in the following figure, such computing-communication tasks can only be executed serially. During the execution of communication 1 and communication 2, the hardware computing resources remain idle. If this communication-computing pattern appears frequently in the model, it will lead to low computing power utilization, and communication will become the main performance bottleneck. Strongly dependent computing-communication tasks are suitable for being fused into MC² operators, using computing-communication fusion technology to improve performance.

  **Figure 4**  Schematic diagram of a strongly dependent computing-communication task<a id="fig_strong_task"></a>  
  ![](figures/strong_task.png "Schematic diagram of a strongly dependent computing-communication task")

  **Figure 5**  Scheduling simulation schematic diagram of a strongly dependent computing-communication task<a id="fig_strong_sched"></a>  
  ![](figures/strong_sched.png "Scheduling simulation schematic diagram of a strongly dependent computing-communication task")

MC² technology is closely related to the network model structure. Generally, computing-communication tasks that meet the strong dependency characteristics described above may achieve performance improvement through MC² operators.

This manual describes how to develop MC² operators, with the development of the communication operator as the main line and the implementation of the computing operator briefly introduced. For the detailed development process of the computing operator, see [Ascend C Operator Development (Computing Type)](https://gitcode.com/cann/asc-devkit/blob/9.3.0/docs/en/guide/index.md).
