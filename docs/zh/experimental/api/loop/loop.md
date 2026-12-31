# loop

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

`__ccu_loop_t` 描述一段需要重复执行的搬运逻辑。执行时，硬件按照 `iter_num` 重复执行循环体，并按照 `addr_offset` 更新工作地址。

声明 `__ccu_loop_t` 只会登记循环配置，不会执行硬件循环。必须调用 `__ccu_loop_group_t` 的 `emit_loops` 提交循环，硬件才会按照配置执行。

## 类型定义

```cpp
typedef struct __ccu_loop_t {
  void (*body_lambda)(void); /* 循环体，[&]捕获的无参数lambda */
  __ccu_var_t iter_num;      /* 循环迭代总轮数（1..8191） */
  __ccu_var_t addr_offset;   /* 每轮工作地址推进量 */
} __ccu_loop_t;
```

## 参数说明

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `body_lambda` | `void (*)(void)` | 循环体。必须是 `[&]` 捕获的无参数 lambda，可以捕获 内核形参与内核作用域内的 CCU 资源。 |
| `iter_num` | `__ccu_var_t` | 循环迭代总轮数，取值范围为 `1..8191`。 |
| `addr_offset` | `__ccu_var_t` | 每轮迭代的工作地址推进量，必须适合 32 位字段。 |

## 配置规则

- 配置字段只接受编译期常量或 `__jit_args__` 形参，不支持设备侧变量。
- 调用 `emit_loops` 时，每个字段都必须已经赋值。
- 字段支持 `=` 赋值，以及字段当前值和右值都是编译期常量时的 `+=`；字段当前值为 `__jit_args__` 形参引用或尚未赋值时不能用 `+=`，需用 `=` 写出完整值。字段不支持 `-=`、`*=` 等其他复合赋值。
- 不支持整个 `__ccu_loop_t` 之间的赋值（如 `l1 = l0`）。

## 使用约束

- `__ccu_loop_t` 的声明、字段赋值和 `emit_loops` 不能写在 `if` 或 `while` 内。

循环体只能包含数据搬运、归约搬运、等待类操作，以及事件（`__ccu_event_t`）和 CCU Buffer（`__ccu_buf_block_t`）的声明。以下操作不能放在循环体内：

- `__ccu_event_set`、`__ccu_notify_set`、`__ccu_write_variable_with_notify` 等记录或写入通知的操作。
- 变量读写和算术操作。
- `__ccu_var_t` 和地址（`__ccu_addr_t`）的声明。
- `if`、`while`、`for` 等控制语句。
- 嵌套构造或提交 `__ccu_loop_t`、`__ccu_loop_group_t`。

`__ccu_var_t` 和地址（`__ccu_addr_t`）应在循环体外声明。事件（`__ccu_event_t`）和 CCU Buffer（`__ccu_buf_block_t`）可以在循环体内声明为标量或定长数组。

## 资源准备

- 创建循环前应计算并声明循环需要的事件（`__ccu_event_t`）、CCU Buffer（`__ccu_buf_block_t`）、地址（`__ccu_addr_t`）等资源。
- 循环体内声明的资源和循环体外声明的资源都要满足循环组复制后的资源窗口要求，具体规则见 [loop_group](loop_group.md)。
- 需要在不同循环或不同复制实例中使用不同资源时，应在循环体外按下标选取资源，再由循环体 lambda 捕获选取结果。

## 调用示例

```cpp
// 指定初始化。
__ccu_loop_t l0 = {
    .body_lambda = body,
    .iter_num = 1024,
    .addr_offset = 0,
};

// 先声明，再逐字段赋值。
__ccu_loop_t l1;
l1.body_lambda = body;
l1.iter_num = 8;
l1.addr_offset = 4096;

// emit_loops 按调用时的字段值生效。
l0.iter_num = 2048;
group.emit_loops(&l0);

// 修改字段后再次提交，会生成使用新配置的独立循环组。
l0.iter_num = 4096;
group.emit_loops(&l0);
```
