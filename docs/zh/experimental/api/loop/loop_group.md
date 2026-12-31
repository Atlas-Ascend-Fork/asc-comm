# loop_group

## 产品支持情况

<!-- npu="950" id1 -->
- Ascend 950PR&950DT系列产品：支持
<!-- end id1 -->
<!-- npu="A3" id2 -->
- Atlas A3系列产品：不支持
<!-- end id2 -->
<!-- npu="910b" id3 -->
- Atlas A2系列产品：不支持
<!-- end id3 -->
<!-- npu="310b" id4 -->
- Atlas 200I/500 A2推理产品：不支持
<!-- end id4 -->
<!-- npu="310p" id5 -->
- Atlas推理系列产品：不支持
<!-- end id5 -->
<!-- npu="910" id6 -->
- Atlas训练系列产品：不支持
<!-- end id6 -->

## 功能说明

`__ccu_loop_group_t` 将多条 `__ccu_loop_t` 组织为一组提交执行。每个 `__ccu_loop_t*` 参数对应一条循环，参数顺序决定循环编号（即 `start_loop_idx` 使用的编号），编号从 `0` 开始。

循环组可以从 `start_loop_idx` 指定的位置开始，将后续循环额外复制 `expand_count` 份并行执行。原始循环和复制实例使用的地址（`__ccu_addr_t`）、CCU Buffer（`__ccu_buf_block_t`）、事件（`__ccu_event_t`）资源由 `addr_stride`、`buffer_stride` 和 `event_stride` 共同决定。

## 类型定义

```cpp
typedef struct __ccu_loop_group_t {
  __ccu_var_t expand_count;   /* 额外复制份数，不包含原始实例 */
  __ccu_var_t start_loop_idx; /* 开始复制的循环编号 */
  __ccu_var_t addr_stride;    /* 相邻实例的地址（__ccu_addr_t）推进量 */
  __ccu_var_t buffer_stride;  /* 相邻实例的 CCU Buffer（__ccu_buf_block_t）编号推进量 */
  __ccu_var_t event_stride;   /* 相邻实例的事件（__ccu_event_t）编号推进量 */

  void emit_loops(__ccu_loop_t *loops, ...);
} __ccu_loop_group_t;
```

## 参数说明

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `expand_count` | `__ccu_var_t` | 额外复制份数，不包含原始实例。`0` 表示不复制，`N` 表示额外复制 `N` 份。 |
| `start_loop_idx` | `__ccu_var_t` | 开始复制的循环编号，编号从 `0` 开始。 |
| `addr_stride` | `__ccu_var_t` | 相邻复制实例的地址（`__ccu_addr_t`）推进量。 |
| `buffer_stride` | `__ccu_var_t` | 相邻复制实例的 CCU Buffer（`__ccu_buf_block_t`）编号推进量。 |
| `event_stride` | `__ccu_var_t` | 相邻复制实例的事件（`__ccu_event_t`）编号推进量。 |

## 复制规则

- `emit_loops(&l0, &l1, ...)` 中的每个参数对应一条循环，参数个数就是本次提交的循环数量。
- `start_loop_idx` 必须小于本次 `emit_loops` 的循环数量。
- `expand_count = 0` 时不产生复制实例。
- `expand_count = N` 时，从 `start_loop_idx` 开始的每条循环在原始实例之外再复制 `N` 份，因此每条被复制的循环总共有 `1 + N` 个实例。
- `start_loop_idx` 之前的循环只执行原始实例，不参与复制。

## 字段范围

- `expand_count` 最大为 `127`。
- `buffer_stride` 最大为 `2047`。
- `event_stride` 最大为 `1023`。
- `addr_stride` 必须适合 32 位字段。
- 字段只接受编译期常量或 `__jit_args__` 形参。

## 资源窗口

设原始实例的编号为 `0`，第 `k` 个复制实例的资源位置按照以下规则计算：

- 地址（`__ccu_addr_t`）窗口按照基础地址加 `k * addr_stride` 计算。
- CCU Buffer（`__ccu_buf_block_t`）按基础编号加 `k * buffer_stride` 计算。
- 事件（`__ccu_event_t`）按基础编号加 `k * event_stride` 计算。

使用非零步长时，应为循环体资源声明连续数组，并保证数组覆盖所有实例的访问范围。步长小于循环体的资源用量时，各实例的访问窗口会重叠；此时调用方必须确认并发访问安全。

## 组内资源复用

同一个循环组内的不同循环可以复用资源，但需要按照访问范围和同步关系规划：

- 复用 CCU Buffer（`__ccu_buf_block_t`）时，写入区域应通过资源编号或窗口偏移错开，避免并发写入同一片区域。
- 复用地址（`__ccu_addr_t`）时，循环使用的地址范围应通过 `addr_offset` 或其他地址规划错开，避免不同循环推进同一个写入地址。
- 复用事件（`__ccu_event_t`）时，不同同步关系必须使用不同的 `mask`。同一个事件的不同标志位可以分别用于不同的完成通知和等待关系。
- 只读资源可以在满足访问顺序的前提下共享。
- 编译器不判断不同循环之间的资源复用是否安全，调用方需要根据循环的访问范围、写入行为和 `mask` 配对关系自行确认。

## 调用示例

```cpp
// 两条待提交的循环（循环体 lambda 与迭代参数按实际场景定义）。
__ccu_loop_t l0 = {.body_lambda = body, .iter_num = 1, .addr_offset = 0};
__ccu_loop_t l1 = {.body_lambda = body, .iter_num = 1, .addr_offset = 0};

// 单循环，不复制。
__ccu_loop_group_t grp = {
    .expand_count = 0,
    .start_loop_idx = 0,
    .addr_stride = 0,
    .buffer_stride = 0,
    .event_stride = 0,
};
grp.emit_loops(&l0);

// 两条循环，从第二条循环开始额外复制两份。
// l0 的编号为 0，l1 的编号为 1。
// l1 总共执行三个实例，分别使用 evt[0]、evt[1] 和 evt[2]。
// 使用不同事件标志时，应为不同同步关系设置不同的 mask。
__ccu_event_t evt[3];
__ccu_loop_group_t grp2 = {
    .expand_count = 2,
    .start_loop_idx = 1,
    .addr_stride = 0x10000,
    .buffer_stride = 8,
    .event_stride = 1,
};
grp2.emit_loops(&l0, &l1);

// 重新只提交 l0 时，start_loop_idx 必须重新设置为 0。
grp2.start_loop_idx = 0;
grp2.expand_count = 4;
grp2.emit_loops(&l0);
```
