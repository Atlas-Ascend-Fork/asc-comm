# 变量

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

`__ccu_var_t`是CCU kernel内的标量类型，用于保存task参数、地址、长度、索引和控制值。

## 使用约束

- 变量必须在读取前完成初始化。
- `__ccu_var_t`支持赋值、加法，以及与编译期常量比较。`if`和`while`条件只支持变量与编译期常量做`==`或`!=`比较。
- 普通C风格`for`循环的初值、边界和步长必须是编译期常量，编译器会在编译期展开。例如`for (int i = 0; i < 4; ++i)`会展开为4次；若循环次数由kernel参数决定，不属于这种`for`循环形式。
- `while`条件可以在执行期判断，但仅支持CCU变量与编译期常量做`==`或`!=`比较。
- 不支持变长数组（VLA）、运行时下标、取地址、reinterpret cast和动态分配。
- 需要从通信内存读取多个64位字时，使用[变量加载与存储](../arg_load_store/load_store_variable.md)。

## 调用示例

```cpp
__ccu_var_t offset = 0;
if (offset != 0)
  __ccu_local_copy_nb(output, input, offset, done, 1);
```
