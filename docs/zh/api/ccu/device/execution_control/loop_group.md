# loop_group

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

CCU kernel内的硬件LoopGroup类，将多个`ccu::loop`对象组织为一组，共享同一份LoopEngine资源池，避免多个独立`loop`各自独占LoopEngine导致资源耗尽。

构造`ccu::loop_group`时，自动将传入的`loops`列表中的每个`loop`加入该Group。

## 类声明

```cpp
namespace asc {
namespace ccu {

class loop_group {
public:
    // config-based：Group参数在翻译期固化
    loop_group(const ccu_loop_group_config &loop_group_cfg, uint32_t max_loop_num,
              const std::vector<loop> &loops);

    // var-based：Group参数在执行期由variable值决定
    loop_group(variable &parallel_cfg, variable &offset_cfg, uint32_t max_loop_num,
              const std::vector<loop> &loops);

    // var-based（V2）：三变量构造，var_offset_cfg为克隆实例间variable偏移的运行期来源
    //（仅Ascend 960DT系列产品支持）
    loop_group(variable &parallel_cfg_v2, variable &offset_cfg_v2, variable &var_offset_cfg,
              uint32_t max_loop_num, const std::vector<loop> &loops);
};

} // namespace ccu
} // namespace asc
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| loop_group_cfg | 输入 | config-based的Group配置，类型为[`ccu_loop_group_config`](#loop-group-cfg-config-based)。 |
| parallel_cfg | 输入 | var-based的并行配置`variable`，执行期决定并行参数，位段定义见[var-based：`parallel_cfg`与`offset_cfg`](#var-based-parallel-offset)。 |
| offset_cfg | 输入 | var-based的偏移配置`variable`，执行期决定各实例使用的资源偏移，位段定义见[var-based：`parallel_cfg`与`offset_cfg`](#var-based-parallel-offset)。 |
| parallel_cfg_v2 | 输入 | var-based（V2）的并行配置`variable`，仅Ascend 960DT系列产品支持，位段定义见[var-based（V2）：`parallel_cfg_v2`、`offset_cfg_v2`与`var_offset_cfg`](#var-based-v2-parallel-offset)。 |
| offset_cfg_v2 | 输入 | var-based（V2）的偏移配置`variable`，仅Ascend 960DT系列产品支持，位段定义见[var-based（V2）：`parallel_cfg_v2`、`offset_cfg_v2`与`var_offset_cfg`](#var-based-v2-parallel-offset)。 |
| var_offset_cfg | 输入 | 克隆实例间`variable`（XN标量寄存器）的偏移数量，仅Ascend 960DT系列产品支持；非位段打包，执行期直接取`variable`值。 |
| max_loop_num | 输入 | 本Group最多容纳的Loop数量，框架据此预留LoopEngine资源池容量。 |
| loops | 输入 | 要加入本Group的`ccu::loop`对象列表。列表中每个Loop会在`loop_group`构造函数内自动被加入Group。 |

### config-based：`ccu_loop_group_config`<a id="loop-group-cfg-config-based"></a>

config-based构造的`ccu_loop_group_config`类型，字段如下：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `header` | `ccu_cfg_header` | ccu_cfg_header为带版本信息的POD结构体。由框架统一填写与校验，无需用户填写。 |
| `clone_num` | `uint32_t` | 复制份数，指定Group内并发执行的实例数。 |
| `clone_loop_offset` | `uint32_t` | 克隆实例间Loop的偏移量。 |
| `addr_offset` | `uint32_t` | 克隆实例间`address`的偏移字节数。 |
| `ccu_buffer_offset` | `uint32_t` | 克隆实例间`ccu_buffer`切片的偏移片数。 |
| `event_offset` | `uint32_t` | 克隆实例间`event`槽位的偏移数量。 |
| `var_offset` | `uint32_t` | 克隆实例间`variable`（XN标量寄存器）的偏移数量。仅Ascend 960DT系列产品消费该字段；不使用`variable`偏移时（含Ascend 950PR&950DT系列产品的所有场景）应显式置`0`，建议以`ccu_loop_group_config cfg{};`值初始化保证。 |
| `reserved` | `uint32_t[8]` | 预留字段。无需用户填写。 |

### var-based：`parallel_cfg`与`offset_cfg`<a id="var-based-parallel-offset"></a>

`parallel_cfg`有64个比特位，按位段定义：

| 位段 | 说明 |
| --- | --- |
| [47:41] | Group内Loop指令个数。 |
| [54:48] | 开始复制的Loop编号。 |
| [61:55] | 每个被复制Loop的复制次数。 |

举例：[47:41]=4、[54:48]=1、[61:55]=3表示共4个Loop指令，从编号1的Loop开始，loop1至loop3各复制3份、loop0不复制，展开后总Loop个数为4 + (4-1) × 3 = 13。

`offset_cfg`有64个比特位，按位段定义：

| 位段 | 说明 |
| --- | --- |
| [9:0] | event资源偏移量。 |
| [20:10] | ccu_buffer资源偏移量。 |
| [52:21] | 数据传输类指令的address递增步长。 |

<!-- npu="960" id8 -->
### var-based（V2）：`parallel_cfg_v2`、`offset_cfg_v2`与`var_offset_cfg`<a id="var-based-v2-parallel-offset"></a>

- Ascend 960DT系列产品的三变量构造形态，`parallel_cfg_v2`与`offset_cfg_v2`须按以下位段预打包，`var_offset_cfg`为非打包的独立数值：

`parallel_cfg_v2`有64个比特位，按位段定义（与`parallel_cfg`旧分布不同，字段更紧凑）：

| 位段 | 说明 |
| --- | --- |
| [9:0] | Group内Loop指令个数。 |
| [18:10] | 开始复制的Loop编号。 |
| [27:19] | 每个被复制Loop的复制次数。 |

`offset_cfg_v2`有64个比特位，位段定义与`offset_cfg`一致：

| 位段 | 说明 |
| --- | --- |
| [9:0] | event资源偏移量。 |
| [20:10] | ccu_buffer资源偏移量。 |
| [52:21] | 数据传输类指令的address递增步长。 |

`var_offset_cfg`非位段打包，直接为克隆实例间`variable`（XN标量寄存器）的偏移数量。
<!-- end id8 -->

## 返回值说明

无返回值。构造失败时抛出异常（携带`ccu_result`错误码），被`<<<>>>`统一捕获后以错误码返回。常见原因：

| 原因 | 错误码 |
| --- | --- |
| `max_loop_num`为0，或var-based构造传入的`variable`无效 | `ccu_result::CCU_E_PARA` |
| 实际加入的loop数超过`max_loop_num`（LoopEngine池容量不足） | `ccu_result::CCU_E_PARA` |
| 物理资源不足 | `ccu_result::CCU_E_UNAVAIL`等 |
| 在Ascend 950PR&950DT系列产品上使用三变量var-based（V2）构造（仅Ascend 960DT系列产品支持） | `ccu_result::CCU_E_NOT_SUPPORT` |

## 约束说明

- `ccu::loop_group`构造时会立即遍历`loops`列表，将每个Loop加入Group，加入后不可再修改Group成员。
- `loops`列表中的`ccu::loop`对象必须在`ccu::loop_group`构造前完成构造，即循环体已记录。
- 同一个`ccu::loop`对象不应被加入多个`ccu::loop_group`。
- Group内各Loop的循环体约束与独立`ccu::loop`相同（参见[loop](loop.md)的约束说明）。
- `max_loop_num`必须大于0，为0时构造直接失败（`ccu_result::CCU_E_PARA`）。
- `max_loop_num`应 ≥ `loops`列表实际大小（即真正会加入Group的Loop数，含展开复用）；偏小会导致后续加入Loop时因LoopEngine池容量不足而失败（`ccu_result::CCU_E_PARA`）。
- var-based构造时，须保证`parallel_cfg`与`offset_cfg`的`variable`在执行期的取值符合预期，其中：`parallel_cfg`的[47:41]须等于实际加入Group的Loop个数；[54:48]指定的开始复制Loop编号须小于Group内Loop个数；按[61:55]展开后的总Loop个数（Loop个数 + 复制份数）须不超过`max_loop_num`。取值不符合预期会导致硬件Loop展开错乱，行为未定义。
- LoopGroup将一组Loop复制多份并发执行时，各副本使用的资源（`variable`、`event`、`ccu_buffer`、`address`）不可冲突。`offset_cfg`指定的偏移量即为各副本资源的增量步长：以Loop S使用CcuBuffer x为例，LoopGroup指定CcuBuffer偏移为offset时，复制出的第N个副本使用CcuBuffer x+N*offset。开发者只能显式感知基础资源CcuBuffer x，须提前规划并预留好复制后全部副本所需资源，避免资源越界。
- 创建Loop和LoopGroup前，须提前计算好需要使用的资源总量并预留（含复制展开后各副本的资源占用），避免越界。
<!-- npu="960" id9 -->
- 对于Ascend 960DT系列产品：兼容双变量var-based构造函数，但因为没有`var_offset`来源，接口需要在执行期额外运行多条位重排指令并占用相应指令空间。需要`variable`偏移或对性能敏感的场景，优先使用三变量var-based（V2）构造或config-based构造。
<!-- end id9 -->
<!-- npu="950" id10 -->
- 对于Ascend 950PR&950DT系列产品：三变量var-based（V2）构造不支持，构造时抛出携带`ccu_result::CCU_E_NOT_SUPPORT`的异常。
<!-- end id10 -->

## 调用示例

- config-based：

    ```cpp
    using namespace asc::ccu;

    // 场景：两个loop共享LoopEngine资源池
    __ccu_host__ void my_kernel(ccu_kernel_arg arg) {
        variable r1, r2, numA, numB;
        numA = 10; numB = 20;

        func body1([&] { r1 = numA + numB; });
        func body2([&] { r2 = numA + numA; });

        ccu_loop_config cfg1;
        cfg1.addr_offset = 0;
        cfg1.iter_num = 2;
        loop l1(cfg1, body1);

        ccu_loop_config cfg2;
        cfg2.addr_offset = 0;
        cfg2.iter_num = 3;
        loop l2(cfg2, body2);

        // 将l1, l2组织成loop_group，共享LoopEngine资源池
        // {} 值初始化保证 var_offset 等未显式赋值的字段为 0
        ccu_loop_group_config grp_cfg{};
        grp_cfg.clone_num = 0;
        grp_cfg.clone_loop_offset = 0;
        grp_cfg.addr_offset = 0;
        grp_cfg.ccu_buffer_offset = 0;
        grp_cfg.event_offset = 0;
        loop_group g(grp_cfg, /*max_loop_num=*/2, {l1, l2});

        return;
    }
    ```

- var-based：

    ```cpp
    // 用户自定义的kernel入参结构体，Host侧填充后通过<<<>>>的kernelArg传入
    struct my_kernel_arg {
        uint64_t numA;
        uint64_t numB;
    };

    __ccu_host__ void my_kernel(ccu_kernel_arg arg)
    {
        using namespace ccu;
        auto* args = static_cast<my_kernel_arg*>(arg);  // ccu_kernel_arg为void*，先转型为用户入参结构体

        variable numA{}, numB{}, r1{}, r2{};
        numA = args->numA;
        numB = args->numB;

        // ========== loop_group variable-based ==========
        variable var_loop_param1{}, var_loop_param2{}, var_parallel{}, var_res_offset{};

        // loopParam: ctxId[52:45] | addrOffset[44:13] | iter_num[12:0]
        var_loop_param1 = 0x0000000002000003ULL; // addrOffset=4096, iter_num=3
        var_loop_param2 = 0x0000000002000004ULL; // addrOffset=4096, iter_num=4

        // repeatNum=2, repeatLoopIndex=1, totalLoopNum=2
        var_parallel = 0x0101040000000000ULL;

        // addrOffset=4096, ccuBufferOffset=1, eventOffset=1
        var_res_offset = 0x0000000200000401ULL;

        func body1([&]() {
            r1 = numA + numB;
        });
        func body2([&]() {
            r2 = numA + numB;
        });

        loop loop1(var_loop_param1, body1);
        loop loop2(var_loop_param2, body2);

        loop_group group(var_parallel, var_res_offset, /*max_loop_num=*/4, {loop1, loop2});

        return;
    }
    ```

- var-based（V2，仅Ascend 960DT系列产品）：

    ```cpp
    __ccu_host__ void my_kernel(ccu_kernel_arg arg)
    {
        using namespace ccu;
        auto* args = static_cast<my_kernel_arg*>(arg);

        variable numA{}, numB{}, r1{}, r2{};
        numA = args->numA;
        numB = args->numB;

        variable var_loop_param1{}, var_loop_param2{};

        // loopParam: ctxId[52:45] | addrOffset[44:13] | iter_num[12:0]
        var_loop_param1 = 0x0000000002000003ULL; // addrOffset=4096, iter_num=3
        var_loop_param2 = 0x0000000002000004ULL; // addrOffset=4096, iter_num=4

        // ========== loop_group var-based（V2）三变量构造 ==========
        variable var_parallel_v2{}, var_res_offset_v2{}, var_xn_offset{};

        // 新分布：LoopNum[9:0] | RepeatLoopIndex[18:10] | ExtendNum[27:19]
        // LoopNum=2, RepeatLoopIndex=1, ExtendNum=2
        var_parallel_v2 = 0x0000000000100402ULL;

        // 位段与offset_cfg一致：eventOffset[9:0]=1, ccuBufferOffset[20:10]=1, addrOffset[52:21]=4096
        var_res_offset_v2 = 0x0000000200000401ULL;

        // 克隆实例间variable偏移：非位段打包，直接为偏移数量
        var_xn_offset = 4;

        func body1([&]() {
            r1 = numA + numB;
        });
        func body2([&]() {
            r2 = numA + numB;
        });

        loop loop1(var_loop_param1, body1);
        loop loop2(var_loop_param2, body2);

        loop_group group_v2(
            var_parallel_v2, var_res_offset_v2, var_xn_offset, /*max_loop_num=*/4, {loop1, loop2});

        return;
    }
    ```
