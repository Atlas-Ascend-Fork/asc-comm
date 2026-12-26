# CCU_IF

## 产品支持情况

<!-- npu="960" id7 -->
- Ascend 960DT系列产品：支持
<!-- end id7 -->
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

头文件为：`#include <ccu/ccu_api/asc_ccu.h>`

在CCU kernel内开始一个软件条件分支块。条件在执行期由CCU硬件计算，条件满足时执行then代码块，不满足时跳转至if块出口。

## 函数原型

```cpp
CCU_IF(expr) {
    // then分支代码块
}
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| expr | 输入 | 条件表达式，宏展开后须为类型`asc::ccu::cond_expr`的表达式。通过[`ccu::variable`](../resource_allocation_operation/variable.md)的比较运算符产生，例如`v == 0`。 |

## 返回值说明

`CCU_IF`为预处理器宏，本身不返回`ccu_result`。宏展开后若发生内部错误（如label重复、句柄无效），可能产生`ccu_result::CCU_E_PARA`/`ccu_result::CCU_E_NOT_FOUND`。此时宏不抛异常、也不阻断kernel生成：失败时代码块被跳过，kernel生成仍然成功。错误不通过返回值反馈，调试时需留意。

## 约束说明

- `CCU_IF(expr)`后须紧跟`{}`包裹的then代码块。
- 支持嵌套：`CCU_IF`代码块内可以再嵌套`CCU_IF`。
- 不可在硬件Loop的循环体内使用。虽然代码不会报错，但硬件会发生未定义行为。
<!-- npu="950" id8 -->
- 对于Ascend 950PR&950DT系列产品：`expr`仅支持`==`与`!=`两种比较运算，且比较的一方须为`uint64_t`立即数，不支持`variable`与`variable`之间的比较；使用`<`、`>`、`<=`、`>=`或`variable`间比较时，`<<<>>>`翻译期执行到该语句即抛出携带`ccu_result::CCU_E_NOT_SUPPORT`的异常，kernel生成失败。
<!-- end id8 -->
<!-- npu="960" id9 -->
- 对于Ascend 960DT系列产品：`expr`支持`==`、`!=`、`<`、`<=`、`>`、`>=`全部六种比较运算，比较的另一方可以是`uint64_t`立即数或`variable`。
<!-- end id9 -->

> [!NOTE]说明
> `CCU_IF`的关闭并不在`CCU_IF { body }`的闭合花括号处立即发生，而是延迟到以下三种时机之一：
>
> 1. 紧跟的`CCU_ELSE`。
> 2. 其后第一个CCU API调用。
> 3. `<<<>>>`直调结束时兜底关闭。
>
> 因此，在`CCU_IF { body }`之后、`CCU_ELSE`之前插入任何CCU API调用，都会使`CCU_IF`被提前关闭，随后到达的`CCU_ELSE`找不到可配对的`CCU_IF`，其body会被跳过（kernel生成仍然成功，不报错）。务必保持`CCU_IF`与`CCU_ELSE`之间没有任何其他CCU API调用，详见[CCU_ELSE](CCU_ELSE.md)的约束说明。

## 调用示例

```cpp
using namespace asc::ccu;

// 场景：根据执行期变量值选择不同的执行路径
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable flag;
    load_arg(flag, 0);   // 每次下发时从taskArgs[0]加载标志值

    CCU_IF(flag == 0) {
        // flag为0时执行此分支
        variable a, b;
        a = 10;
        b = 20;
    }

    return;
}
```
