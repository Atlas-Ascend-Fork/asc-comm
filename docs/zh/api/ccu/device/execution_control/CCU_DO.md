# CCU_DO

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

在CCU kernel内开始一个do-while循环块：body至少执行一次，然后由配套的`CCU_WHILE`判断是否继续。

`CCU_DO`是一个预处理器宏，必须配合[CCU_WHILE](CCU_WHILE.md)收尾，构成完整的do-while循环：

```cpp
CCU_DO { body } CCU_WHILE(expr);
```

> [!CAUTION]注意
> `CCU_DO`必须配`CCU_WHILE(expr);`收尾。漏写收尾不会产生编译错误，但执行期行为错误：body仅执行一次后顺序向下，且会影响后续的`CCU_WHILE`，导致循环跳转错乱，极难调试。

## 函数原型

```cpp
CCU_DO {
    // body（至少执行一次）
} CCU_WHILE(expr);
```

## 参数说明

`CCU_DO`无参数。`CCU_WHILE(expr)`的`expr`通过[`ccu::variable`](../resource_allocation_operation/variable.md)的比较运算符产生。

## 返回值说明

`CCU_DO`为预处理器宏，本身不返回`ccu_result`；在正常用法下不会失败。

## 约束说明

- `CCU_DO`必须紧跟`CCU_WHILE(expr);`收尾，缺少收尾时执行期行为错误，且不会产生任何编译期错误，kernel生成也不会失败。
- `CCU_DO { body }`与配套的`CCU_WHILE(expr);`之间不允许插入其他CCU API调用，否则do-while无法正确配对。
- `CCU_DO ... CCU_WHILE`不可在`ccu::loop`的body lambda内部使用，硬件loop body内不支持软件循环。
<!-- npu="950" id8 -->
- 对于Ascend 950PR&950DT系列产品：`expr`仅支持`==`与`!=`两种比较运算，且比较的一方须为`uint64_t`立即数，不支持`variable`与`variable`之间的比较；使用`<`、`>`、`<=`、`>=`或`variable`间比较时，`<<<>>>`翻译期执行到该语句即抛出携带`ccu_result::CCU_E_NOT_SUPPORT`的异常，kernel生成失败。
<!-- end id8 -->
<!-- npu="960" id9 -->
- 对于Ascend 960DT系列产品：`expr`支持`==`、`!=`、`<`、`<=`、`>`、`>=`全部六种比较运算，比较的另一方可以是`uint64_t`立即数或`variable`。
<!-- end id9 -->

## 调用示例

```cpp
using namespace asc::ccu;

// 场景：do-while循环，body至少执行一次，然后根据条件决定是否继续
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable inner, one;
    inner = 0;
    one = 1;

    // do-while：body先执行一次，再判断条件（条件仅支持变量与uint64立即数比较）
    CCU_DO {
        inner = inner + one;
    } CCU_WHILE(inner != 5ULL);

    return;
}
```
