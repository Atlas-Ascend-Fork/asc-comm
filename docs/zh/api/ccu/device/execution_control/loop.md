# loop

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

`ccu::loop`是CCU kernel内的硬件循环类，用于描述一段需要重复执行的搬运逻辑。

循环体的指令只记录一份。执行期由硬件LoopEngine自动迭代执行，每轮按配置的偏移更新地址、buffer和event，无须在循环体内手写地址自增或计数器更新。因此适合大量同结构迭代、循环体内只有本地搬运类操作的场景，指令开销小。

> [!NOTE]说明
> 创建`ccu::loop`对象只是把循环体记录为指令，执行期不会迭代；必须将`loop`加入[`ccu::loop_group`](loop_group.md)，执行期硬件才会按配置迭代。

## 类声明

```cpp
namespace asc {
namespace ccu {

class loop {
public:
    // config-based：迭代参数在翻译期固化
    loop(const ccu_loop_config &loop_cfg, const func &func);

    // var-based：迭代参数在执行期由variable值决定
    loop(variable &loop_cfg, const func &func);

    // var-based（V2）：三变量构造，iter_num与addr_offset为独立数值
    //（仅Ascend 960DT系列产品支持）
    loop(variable &iter_num, variable &addr_offset, const func &func);
};

} // namespace ccu
} // namespace asc
```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| loop_cfg | 输入 | Loop配置。<br>&bull;config-based：类型为[`ccu_loop_config`](#loop-cfg-config-based)。<br>&bull;var-based：类型为[ccu::variable](#loop-cfg-var-based)。 |
| iter_num | 输入 | var-based（V2）三变量构造的循环轮数，类型为[ccu::variable](#loop-cfg-var-based-v2)，非位段打包的独立数值。仅Ascend 960DT系列产品支持。 |
| addr_offset | 输入 | var-based（V2）三变量构造的每轮地址偏移，类型为[ccu::variable](#loop-cfg-var-based-v2)，非位段打包的独立数值，取值为每轮迭代`address`自动偏移的字节数。仅Ascend 960DT系列产品支持。 |
| func | 输入 | Loop的循环体，类型为[func](func.md)，由一段无入参的C++ lambda代码构成。构造时lambda立即执行一次，其中的接口调用被记录为循环体指令。 |

### config-based：`ccu_loop_config`<a id="loop-cfg-config-based"></a>

config-based构造的`loop_cfg`类型，字段如下：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `header` | `ccu_cfg_header` | ccu_cfg_header为带版本信息的POD结构体。由框架统一填写与校验，无需用户填写。 |
| `addr_offset` | `uint64_t` | 每轮迭代，`address`自动偏移的字节数。 |
| `iter_num` | `uint64_t` | 迭代总次数。 |
| `reserved` | `uint64_t[4]` | 预留字段。无需用户填写。 |

### var-based：`ccu::variable`<a id="loop-cfg-var-based"></a>

var-based构造的`loop_cfg`有64个比特位，按位段定义：

| 位段 | 说明 |
| --- | --- |
| [12:0] | Loop的循环次数。 |
| [44:13] | 数据传输类指令的地址偏移量，每轮迭代按该值递进：操作地址 = address寄存器值 + [44:13] × 当前轮次。 |
| [52:45] | LoopEngine编号，用户固定填`0`，由系统在执行期自动分配填入。 |

<!-- npu="960" id8 -->
### var-based（V2）：`iter_num`与`addr_offset`<a id="loop-cfg-var-based-v2"></a>

- Ascend 960DT系列产品的三变量构造形态，`iter_num`与`addr_offset`均为非位段打包的独立数值：

| 参数 | 说明 |
| --- | --- |
| `iter_num` | Loop的循环次数。 |
| `addr_offset` | 每轮迭代`address`自动偏移的字节数：操作地址 = address寄存器值 + `addr_offset` × 当前轮次。 |

LoopEngine编号对应的`variable`由`loop`构造时内部创建并在执行期自动分配，无须用户提供。
<!-- end id8 -->

## 返回值说明

无返回值。构造失败时抛出异常，被`<<<>>>`统一捕获。

## 约束说明

- 循环体的lambda必须无入参，有入参时`<<<>>>`抛出异常`ccu_result::CCU_E_PARA`。
- 循环次数必须大于0，否则硬件会发生未定义行为；该约束须由调用方自行保证。
- 构造完成后不可再向该Loop追加内容。
- 循环体内**只能放置数据搬运类指令（`local_copy`、`read`、`write`、`read_reduce`、`write_reduce`、`local_reduce`等）和等待类指令（`event_wait`、`notify_wait`）**，其他接口均不支持。具体禁止清单：
  - [event_record](../synchronization/event_record.md)、[local_notify_record](../synchronization/local_notify_record.md)、[notify_record](../synchronization/notify_record.md)和[write_variable_with_notify](../synchronization/write_variable_with_notify.md)不可调用，调用时返回`ccu_result::CCU_E_NOT_SUPPORT`。
  - [call_func](call_func.md)不可调用，调用时抛出异常（错误码`ccu_result::CCU_E_INTERNAL`）。
  - [CCU_IF](CCU_IF.md)等软件分支宏不可使用，代码不会报错，但硬件会发生未定义行为。
- `ccu::loop`必须加入`ccu::loop_group`才能下发硬件循环指令，不要单独使用，详见[功能说明](#功能说明)。
- `ccu::loop`对象不可在`ccu::loop_group`中被重复添加。
- var-based构造时，须保证`loop_cfg`的`variable`在执行期的取值符合预期：[12:0]为期望的循环次数、[44:13]为期望的每轮地址偏移、[52:45]预留为`0`（由系统自动分配）。取值不符合预期会导致迭代轮数与地址递进错乱，行为未定义。
- config-based与var-based构造均会在翻译期生成配置相关的内部指令，使用立即数参数（config-based）时，配置参数在翻译期固化进指令，不额外消耗`variable`资源；var-based构造时，配置参数经`variable`传递，会在翻译期占用通用寄存器。
- 创建Loop和LoopGroup前，须提前计算好需要使用的资源（`variable`、`event`、`ccu_buffer`、`address`）并预留，避免资源越界；LoopGroup按偏移复制Loop后，各副本使用的资源不可冲突（详见[loop_group](loop_group.md)的偏移配置）。
<!-- npu="950" id9 -->
- var-based（V2）三变量构造（`iter_num`与`addr_offset`）仅Ascend 960DT系列产品支持；在Ascend 950PR&950DT系列产品上，`loop`对象本身可构造，但将其加入`ccu::loop_group`时会抛出携带`ccu_result::CCU_E_NOT_SUPPORT`的异常。
<!-- end id9 -->
<!-- npu="960" id10 -->
- var-based（V2）三变量构造的`iter_num`与`addr_offset`经`variable`传递、占用通用寄存器，且构造内部会额外创建1个`variable`用于LoopEngine编号，资源预算时须一并计入。
<!-- end id10 -->

## 调用示例

```cpp
using namespace asc::ccu;

// 场景：将4个连续4KB数据块依次从片上内存搬到CCU Buffer
// 硬件Loop每轮按addr_offset更新地址，无需手写地址自增
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable r1, numA, numB;
    numA = 10;
    numB = 20;

    // 定义循环体：无入参lambda
    func body([&] {
        r1 = numA + numB;   // 每轮执行加法
    });

    // config-based：固定迭代4次，地址每轮偏移4096字节
    ccu_loop_config cfg;
    cfg.addr_offset = 4096;
    cfg.iter_num = 4;
    loop l(cfg, body);   // 构造时循环体立即记录，但未下发硬件循环指令

    // 关键：必须加入LoopGroup才会真正下发循环指令
    ccu_loop_group_config grp_cfg{};   // 单Loop场景全字段置0即可
    loop_group g(grp_cfg, /*max_loop_num=*/1, {l});

    return;
}
```

var-based（V2）构造（仅Ascend 960DT系列产品）：

```cpp
using namespace asc::ccu;

// 场景：循环轮数与地址偏移由运行期值决定，且无须像var-based那样位段打包
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable iter_cnt{}, addr_off{};
    iter_cnt = 4;        // 循环4轮：独立数值，直接赋值
    addr_off = 4096;     // 每轮地址偏移4096字节：独立数值，直接赋值

    func body([&] {
        // 循环体：本地搬运类指令
    });

    // 三变量构造：iter_num与addr_offset以独立数值参与，LoopEngine编号由系统内部分配
    loop l(iter_cnt, addr_off, body);

    ccu_loop_group_config grp_cfg{};   // 单Loop场景全字段置0即可
    loop_group g(grp_cfg, /*max_loop_num=*/1, {l});

    return;
}
```
