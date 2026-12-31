# ccuc编译器支持的kernel标记与JIT参数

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

## kernel声明标记

| 标记 | 放置位置 | 作用 |
| --- | --- | --- |
| `__global__ __ccu__` | 函数声明前 | 声明可由Host launch的CCU kernel。 |
| `__ccu_rank_sizes__(2, 4, 8)` | kernel定义前 | 指定ccuc生成的rank-size版本；Host的`schd.rankSize`必须匹配其中一个值。当前支持2、4、8、16。 |

rank-size声明示例：

```cpp
__ccu_rank_sizes__(2, 4, 8, 16)
__global__ __ccu__ void allgather_kernel(/* kernel参数 */) {
  // kernel实现
}
```

ccuc会为声明的rank size生成对应版本，launch时根据`HcomCcuSchd.rankSize`选择版本。

## JIT参数

`__jit_args__`标记一个运行期传入的只读参数。ccuc为该参数生成即时值装载；kernel后续指令按普通CCU var规则使用该值。该参数不占用SQE参数槽。

```cpp
__ccu_rank_sizes__(2, 4, 8)
__global__ __ccu__ void reduce(
    __ccu_var_t input_address,
    __ccu_token_t input_token,
    __jit_args__ __ccu_var_t slice_size_minus_one_float) {
  const __ccu_var_t slice_size =
      slice_size_minus_one_float + sizeof(float);
  // 后续CCU操作使用slice_size。
}
```

Host按原参数顺序launch，每次可以传入不同值：

```cpp
const uint64_t slice_size_minus_one_float =
    count * sizeof(float) - sizeof(float);
status = reduce<<<schd, instance, stream>>>(
    input_address, input_token, slice_size_minus_one_float);
```

## 参数要求

- `__jit_args__`只能标记`__global__ __ccu__` kernel的标量`__ccu_var_t`形参；不能标记token、整数、结构体、数组形参、局部变量或普通函数形参。
- Host声明和kernel定义必须在相同形参位置使用相同标记。
- 标记参数在kernel函数体内为顶层`const`，不能赋值、自增或自减；Host侧变量可以在不同launch中取不同值。

JIT在runtime中的缓存规则见[Kernel启动](host/launch.md)。
