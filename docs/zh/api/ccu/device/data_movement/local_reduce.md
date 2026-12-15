# local_reduce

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

将源数据与目标内存或多个ccu_buffer按指定算子合并（异步），硬件完成时自动将`evt`中`mask`对应的标志位设置为1。

具体支持的数据通路为：

- 本端片上内存 -> 本端片上内存（原地归约：`dst = reduce(dst, src, op_type)`，输入输出类型相同）
- N个本端CCU Buffer -> `buffers[0]`（2 ≤ N ≤ 8，硬件一次性归约N路；输出类型支持与输入同精度，或在`HCCL_REDUCE_SUM`下升精度输出，详见`output_data_type`参数说明）

## 函数原型

- 本端片上内存 -> 本端片上内存

    ```cpp
    ccu_result local_reduce(local_addr dst, local_addr src, variable len,
                           HcclDataType data_type, HcclReduceOp op_type,
                           event evt, uint16_t mask = 1);
    ```

- N个本端CCU Buffer -> `buffers[0]`（2 ≤ count ≤ 8）

    ```cpp
    ccu_result local_reduce(ccu_buffer* buffers, uint32_t count,
                           HcclDataType data_type, HcclDataType output_data_type,
                           HcclReduceOp op_type,
                           variable len, event evt, uint16_t mask = 1);
    ```

## 参数说明

| 参数名 | 输入/输出 | 描述 |
| --- | --- | --- |
| dst | 输入/输出 | 目标片上内存地址（`local_addr`，本端片上内存 -> 本端片上内存）。调用前须写入有效初值；硬件完成后更新为归约结果。 |
| src | 输入 | 源片上内存地址（`local_addr`，本端片上内存 -> 本端片上内存）。 |
| buffers | 输入/输出 | ccu_buffer数组首地址（`ccu_buffer*`，N个本端CCU Buffer -> `buffers[0]`），不可为`nullptr`。推荐通过`ccu::array<ccu_buffer>`申请以保证物理连续。`buffers[0]`为归约结果的输出位置，调用前须写入有效初值。精度膨胀场景（低精度输入 + SUM，升精度输出，如INT8→FP32）下，传入的ccu_buffer数组长度须不小于`max(count, 膨胀比例)`；膨胀比例为输出与输入单个元素字节数之比（INT8→FP32为4，INT8→FP16/BFP16为2，同精度为1），例如2路INT8输入升FP32输出时须预留4个ccu_buffer，而非2个。预留不足会导致硬件读写越界、行为未定义。 |
| count | 输入 | 实际参与归约的ccu_buffer数量（N个本端CCU Buffer -> `buffers[0]`）。取值范围为`[2, 8]`（超过上限会抛出异常并携带错误码）。`count == 0`会被直接拒绝并返回`ccu_result::CCU_E_PARA`；`count == 1`不会被拒绝但硬件行为未定义，单个ccu_buffer场景请用“本端片上内存 -> 本端片上内存”通路。 |
| data_type | 输入 | 输入数据类型，取值见`HcclDataType`枚举。支持的类型集与通路及归约算子相关，详见[data_type 支持的数据类型](#data-type-table)；不在支持集合内的取值会被拒绝并抛出异常（携带错误码）。 |
| output_data_type | 输入 | 输出数据类型（仅“N个本端CCU Buffer -> `buffers[0]`”通路），取值见`HcclDataType`枚举。支持两种组合：①同精度——取值与`data_type`相同；②升精度——仅在`op_type == HCCL_REDUCE_SUM`时支持，将低精度输入归约后升至高精度输出（如`HCCL_DATA_TYPE_INT8`→`HCCL_DATA_TYPE_FP32`，见“调用示例 - 场景2”）。其他`data_type`/`output_data_type`组合抛出携带`ccu_result::CCU_E_NOT_SUPPORT`的异常（见返回值说明）。升精度场景下`buffers`须按精度膨胀比例预留ccu_buffer，详见`buffers`参数说明。 |
| op_type | 输入 | 归约算子，取值见`HcclReduceOp`枚举。仅支持`HCCL_REDUCE_SUM`、`HCCL_REDUCE_MAX`、`HCCL_REDUCE_MIN`；`HCCL_REDUCE_PROD`不支持，传入会被拒绝并抛出异常（携带错误码）。当采用SUM操作时，低精度输入数据的求和结果会先升精度、再调整为与输入数据相同的精度（“N个本端CCU Buffer -> `buffers[0]`”通路下若指定了升精度的`output_data_type`，则按输出精度保留，不再调回输入精度）。 |
| len | 输入 | 操作字节数，类型为`variable`，实际值在执行期取自对应的通用寄存器。<br>&bull;本端片上内存 -> 本端片上内存：操作的总字节数。<br>&bull;N个本端CCU Buffer -> `buffers[0]`：每个ccu_buffer参与归约的字节数，不可超过单片大小（4096字节）。 |
| evt | 输入 | 完成事件对象，硬件归约完成时自动将`evt`中`mask`对应的标志位设置为1，下游调用`event_wait(evt, mask)`等待。 |
| mask | 输入 | 16位事件掩码，指定硬件完成时设置`evt`的哪些标志位。默认值为`1`，即只置位bit0。 |

### data_type 支持的数据类型<a id="data-type-table"></a>

各通路与归约算子下`data_type`的支持情况如下：

| 数据类型 | 本端片上内存 -> 本端片上内存 | N个本端CCU Buffer -> `buffers[0]`（`HCCL_REDUCE_SUM`） | N个本端CCU Buffer -> `buffers[0]`（`HCCL_REDUCE_MAX`/`HCCL_REDUCE_MIN`） |
| --- | --- | --- | --- |
| `HCCL_DATA_TYPE_INT8` | 支持 | 仅作低精度输入，须搭配升精度输出 | 支持（仅同精度） |
| `HCCL_DATA_TYPE_UINT8` | 不支持 | 支持（同精度） | 支持（同精度） |
| `HCCL_DATA_TYPE_INT16` | 支持 | 支持（同精度） | 支持（同精度） |
| `HCCL_DATA_TYPE_INT32` | 支持 | 支持（同精度） | 支持（同精度） |
| `HCCL_DATA_TYPE_UINT32` | 支持 | 不支持 | 不支持 |
| `HCCL_DATA_TYPE_FP16` | 支持 | 支持（同精度） | 支持（同精度） |
| `HCCL_DATA_TYPE_BFP16` | 支持 | 支持（同精度） | 支持（同精度） |
| `HCCL_DATA_TYPE_FP32` | 支持 | 支持（同精度） | 支持（同精度） |
| `HCCL_DATA_TYPE_HIF8` | 不支持 | 仅作低精度输入，须搭配升精度输出 | 不支持 |
| `HCCL_DATA_TYPE_FP8E4M3` | 不支持 | 仅作低精度输入，须搭配升精度输出 | 不支持 |
| `HCCL_DATA_TYPE_FP8E5M2` | 不支持 | 仅作低精度输入，须搭配升精度输出 | 不支持 |

- 升精度输出的合法取值为`HCCL_DATA_TYPE_FP16`、`HCCL_DATA_TYPE_BFP16`、`HCCL_DATA_TYPE_FP32`，组合约束与膨胀预留要求见`output_data_type`与`buffers`参数说明。
- 不在支持集合内的取值会被拒绝并抛出异常（携带错误码）。

## 返回值说明

`ccu_result`：接口成功返回`ccu_result::CCU_SUCCESS`，其他值表示失败。

| 返回值 | 说明 |
| --- | --- |
| `ccu_result::CCU_SUCCESS` | 操作成功。 |
| `ccu_result::CCU_E_PARA` | 参数错误，包括`buffers`为`nullptr`或`count`为0。 |

非法`data_type`/`output_data_type`/`op_type`取值或不满足升精度/同精度约束的组合，接口抛出携带`ccu_result::CCU_E_NOT_SUPPORT`的异常，由`<<<>>>`统一接住，不通过返回值表达；`count`超过上限`8`时抛出携带`ccu_result::CCU_E_PARA`的异常。

## 约束说明

- “本端片上内存 -> 本端片上内存”通路，`len`必须大于0，否则硬件会发生未定义行为；该约束须由调用方自行保证。
- 归约为原地操作，调用前`dst`（“本端片上内存 -> 本端片上内存”通路）或`buffers[0]`（“N个本端CCU Buffer -> `buffers[0]`”通路）须已写入有效初值（如0或负无穷），否则归约结果未定义。
- “N个本端CCU Buffer -> `buffers[0]`”通路的`buffers`须指向物理连续的`ccu_buffer`数组，推荐使用`ccu::array<ccu_buffer>`申请。
- “N个本端CCU Buffer -> `buffers[0]`”通路的`count`取值范围为`[2, 8]`；`count > 8`时抛出携带`ccu_result::CCU_E_PARA`的异常，`count == 0`直接返回`ccu_result::CCU_E_PARA`，`count == 1`不被拒但硬件行为未定义（请改用“本端片上内存 -> 本端片上内存”通路）。
- “N个本端CCU Buffer -> `buffers[0]`”通路在精度膨胀场景（低精度输入 + SUM 升精度输出）下，`buffers`须按膨胀比例额外预留ccu_buffer以容纳膨胀后的输出，否则硬件读写越界、行为未定义。
- “N个本端CCU Buffer -> `buffers[0]`”通路，`len`不可超过`ccu_buffer`单片大小（4096字节）；该上限须由调用方自行保证，超出会导致执行期硬件行为未定义。
- 本接口为异步操作，须通过`event_wait(evt, mask)`等待归约完成后再读取结果。
- `mask`不可为`0x0`，且标志位仅限bit0~bit15：`0x0`不含任何标志位，不置位也不等待任何信号，属无效输入；需要占用的标志位超过16个时，须拆分到多个`event`上分别置位与等待。该约束须由调用方自行保证。

## 调用示例

```cpp
// 为简化示例，省略返回值接收与错误处理
using namespace asc::ccu;

// 场景1：本端片上内存 -> 本端片上内存归约（FP16 SUM）
__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    local_addr dst, src;
    variable len;
    event evt;

    // dst须预先写入初值（如0.0）
    local_reduce(dst, src, len, HCCL_DATA_TYPE_FP16, HCCL_REDUCE_SUM, evt);
    event_wait(evt);
    return;
}

// 场景2：2个ccu_buffer归约到buffers[0]，输入INT8升精度输出FP32（合法的“输入≠输出”组合；
//        INT8→FP32 = 4× 膨胀，2路输入须预留4个ccu_buffer以容纳膨胀后的输出，见参数表`buffers`说明）
__ccu_host__ void my_kernel2(ccu_kernel_arg arg) {
    array<ccu_buffer> bufs(4);    // 2路输入，按膨胀比例预留4个物理连续ccu_buffer
    variable len;
    event evt;

    // bufs[0]和bufs[1]为2路INT8输入（须预先写入初值）；
    // 归约结果为FP32，从buffers[0]起写入，膨胀后占用4个ccu_buffer
    local_reduce(bufs.data(), 2,
                 HCCL_DATA_TYPE_INT8, HCCL_DATA_TYPE_FP32,
                 HCCL_REDUCE_SUM, len, evt);
    event_wait(evt);
    return;
}

// 场景3：输入输出同类型的常规归约（FP16 SUM）
__ccu_host__ void my_kernel3(ccu_kernel_arg arg) {
    array<ccu_buffer> bufs(4);
    variable len;
    event evt;

    local_reduce(bufs.data(), 4,
                 HCCL_DATA_TYPE_FP16, HCCL_DATA_TYPE_FP16,
                 HCCL_REDUCE_SUM, len, evt);
    event_wait(evt);
    return;
}
```
