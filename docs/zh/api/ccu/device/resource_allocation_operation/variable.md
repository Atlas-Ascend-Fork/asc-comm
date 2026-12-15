# variable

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

`ccu::variable`是CCU kernel内通用寄存器的C++包装类，用于保存标量值，支持赋值、算术运算，以及供`CCU_IF`/`CCU_WHILE`/`CCU_DO`等控制流宏使用的比较运算。各产品支持的算术与比较运算范围见[运算符说明](#运算符说明)。

- 构造即分配：默认构造只申请虚拟句柄。
- 析构不释放：析构不释放硬件资源，物理资源随CCU实例生命周期统一管理，翻译完成后虚拟句柄失效。
- 运算符即device操作：赋值与算术运算符描述的是device端执行的操作，执行期操作对应的寄存器，而非host端立即计算。

> [!NOTE]说明
> 资源分配采用“先虚后实”两阶段模型：`variable()`构造仅产生虚拟句柄，真正的物理标量寄存器在翻译期统一分配。

## 类声明

<!-- npu="950" id8 -->
- Ascend 950PR&950DT系列产品：

    ```cpp
    namespace asc {
    namespace ccu {
    class variable final {
    public:
        // 默认构造：申请1个标量寄存器虚拟句柄
        variable();
        // 预约构造：绑定Host侧已预约的第index个标量寄存器，不申请新的标量寄存器
        explicit variable(ccu_variable_handle var_handle, uint32_t index = 0);

        // 赋值运算符
        void operator=(uint64_t immediate) const;                    // 赋立即数
        void operator=(const variable& other) const;                 // variable间赋值

        // 算术运算符
        void operator+=(const variable& other) const;                // 就地加法
        /*内部表达式对象*/ operator+(const variable& that) const;     // 加法（表达式模板）

        // 比较运算符
        cond_expr operator==(uint64_t immediate) const;               // 产出cond_expr
        cond_expr operator!=(uint64_t immediate) const;               // 产出cond_expr

        ccu_variable_handle handle{0};                                // 虚拟句柄
    };
    } // namespace ccu
    } // namespace asc
    ```
<!-- end id8 -->
<!-- npu="960" id9 -->
- Ascend 960DT系列产品：

    ```cpp
    namespace asc {
    namespace ccu {
    class variable final {
    public:
        // 默认构造：申请1个标量寄存器虚拟句柄
        variable();
        // 预约构造：绑定Host侧已预约的第index个标量寄存器，不申请新的标量寄存器
        explicit variable(ccu_variable_handle var_handle, uint32_t index = 0);

        // 赋值运算符
        void operator=(uint64_t immediate) const;                    // 赋立即数
        void operator=(const variable& other) const;                 // variable间赋值

        // 算术运算符
        void operator+=(const variable& other) const;                // 就地加法
        void operator-=(const variable& other) const;                // 就地减法
        void operator*=(const variable& other) const;                // 就地乘法
        void operator+=(uint16_t immediate) const;                   // 就地加立即数
        void operator-=(uint16_t immediate) const;                   // 就地减立即数
        void operator*=(uint16_t immediate) const;                   // 就地乘立即数
        /*内部表达式对象*/ operator+(const variable& that) const;     // 加法（表达式模板）
        /*内部表达式对象*/ operator-(const variable& that) const;     // 减法（表达式模板）
        /*内部表达式对象*/ operator*(const variable& that) const;     // 乘法（表达式模板）
        /*内部表达式对象*/ operator+(uint16_t immediate) const;       // 加立即数（表达式模板）
        /*内部表达式对象*/ operator-(uint16_t immediate) const;       // 减立即数（表达式模板）
        /*内部表达式对象*/ operator*(uint16_t immediate) const;       // 乘立即数（表达式模板）

        // 按位逻辑与移位运算符
        void operator&=(const variable& other) const;                // 就地按位与
        void operator|=(const variable& other) const;                // 就地按位或
        void operator^=(const variable& other) const;                // 就地按位异或
        void operator<<=(const variable& other) const;               // 就地左移
        void operator>>=(const variable& other) const;               // 就地右移
        /*内部表达式对象*/ operator&(const variable& that) const;     // 按位与（表达式模板）
        /*内部表达式对象*/ operator|(const variable& that) const;     // 按位或（表达式模板）
        /*内部表达式对象*/ operator^(const variable& that) const;     // 按位异或（表达式模板）
        /*内部表达式对象*/ operator~() const;                         // 按位取反（表达式模板）
        /*内部表达式对象*/ operator<<(const variable& that) const;    // 左移（表达式模板）
        /*内部表达式对象*/ operator>>(const variable& that) const;    // 右移（表达式模板）

        // 比较运算符
        cond_expr operator==(uint64_t immediate) const;               // 产出cond_expr
        cond_expr operator!=(uint64_t immediate) const;               // 产出cond_expr
        cond_expr operator<(uint64_t immediate) const;                // 产出cond_expr
        cond_expr operator<=(uint64_t immediate) const;               // 产出cond_expr
        cond_expr operator>(uint64_t immediate) const;                // 产出cond_expr
        cond_expr operator>=(uint64_t immediate) const;               // 产出cond_expr
        cond_expr operator==(const variable& other) const;            // 产出cond_expr
        cond_expr operator!=(const variable& other) const;            // 产出cond_expr
        cond_expr operator<(const variable& other) const;             // 产出cond_expr
        cond_expr operator<=(const variable& other) const;            // 产出cond_expr
        cond_expr operator>(const variable& other) const;             // 产出cond_expr
        cond_expr operator>=(const variable& other) const;            // 产出cond_expr

        ccu_variable_handle handle{0};                                // 虚拟句柄
    };
    } // namespace ccu
    } // namespace asc
    ```
<!-- end id9 -->

## 构造函数说明

- 默认构造

    用`variable v;`申请1个标量寄存器虚拟句柄。

- 预约构造

    预约构造`variable v(var_handle, index);`的参数如下：

    | 参数名 | 输入/输出 | 描述 |
    | --- | --- | --- |
    | var_handle | 输入 | 预约句柄，即Host侧调用`asccomm_ccu_variable_reserved`预先从实例资源池划出一段物理标量寄存器后返回的句柄，通过`kernelArg`传入kernel。 |
    | index | 输入 | 要绑定的标量寄存器在预约段内的序号，默认值为`0`，取值范围为`[0, num-1]`（`num`为Host侧`asccomm_ccu_variable_reserved`预约的标量寄存器数量），超出该范围抛出`ccu_result::CCU_E_PARA`异常。 |

    多次用同一预约句柄和同一`index`构造，得到的多个`variable`对象共享同一个物理标量寄存器。

## 运算符说明

### 赋值运算符

| 表达式写法 | 硬件语义 |
| --- | --- |
| `v = imm;`（`imm`为`uint64_t`） | `v ← imm`。立即数在翻译期固化，执行期不可变。 |
| `d = s;`（`s`为`variable`） | `d ← s`。device端寄存器赋值，而非host端handle拷贝。 |

### 算术运算符

> [!CAUTION]注意
> 以a、b、r都是variable的加法为例：
> - `a + b`返回内部表达式模板对象。存入普通C++变量（如`auto c = a + b`）不会生成任何device操作。
> - `r = a + b`是正确的写法。`a + b`返回的表达式模板对象被`operator=`消费时生成一条device加法。
> - `r += b`也是正确的写法。语义与`r = r + b`相同。

<!-- npu="950" id10 -->
- Ascend 950PR&950DT系列产品，支持的运算符如下：

    | 表达式写法 | 硬件语义 |
    | --- | --- |
    | `r = a + b;` | 二元加法指令。 |
    | `r += b;` | 就地二元加法指令。与`r = r + b`语义相同。 |
<!-- end id10 -->
<!-- npu="960" id11 -->
- Ascend 960DT系列产品，支持的运算符如下：

    | 表达式写法 | 硬件语义 |
    | --- | --- |
    | `r = a + b;`、`r = a - b;`、`r = a * b;` | 二元加/减/乘法指令。 |
    | `r += b;`、`r -= b;`、`r *= b;` | 就地二元加/减/乘法指令。与`r = r OP b`语义相同。 |
    | `r = a & b;`、`r = a \| b;`、`r = a ^ b;` | 按位与/按位或/按位异或指令，操作数逐位运算。 |
    | `r &= b;`、`r \|= b;`、`r ^= b;` | 就地按位逻辑形式，与`r = r OP b`语义相同。 |
    | `r = ~a;` | 按位取反指令，一元运算。 |
    | `r = a << b;`、`r = a >> b;` | 逻辑左移/右移指令。 |
    | `r <<= b;`、`r >>= b;` | 就地移位形式，与`r = r OP b`语义相同。 |
    | `r = a + imm;`、`r = a - imm;`、`r = a * imm;`（`imm`为`uint16_t`） | 立即数直接参与算术，编码进指令（单条立即数运算指令），无须先赋给一个`variable`。 |
    | `r += imm;`、`r -= imm;`、`r *= imm;`（`imm`为`uint16_t`） | 就地立即数形式，与`r = r OP imm`语义相同。 |
<!-- end id11 -->

### 比较运算符

> [!CAUTION]注意
> - 比较运算符返回值类型为`cond_expr`，只能被控制流宏（`CCU_IF`/`CCU_WHILE`/`CCU_DO`等）使用。
> - 比较运算不产生任何device操作，当返回值被控制流宏消费时才会有实际的device操作。
> - `cond_expr`不能用作普通C++布尔表达式（如`if (n == 0)`）。塞入普通`if`不会产生任何CCU控制流，表达式被直接丢弃。

<!-- npu="950" id12 -->
- Ascend 950PR&950DT系列产品，支持的运算符如下：

    | 表达式写法 | 返回类型 | 说明 |
    | --- | --- | --- |
    | `n == imm`、`n != imm` | `cond_expr` | 产出条件表达式对象。 |
<!-- end id12 -->
<!-- npu="960" id13 -->
- Ascend 960DT系列产品，支持的运算符如下：

    | 表达式写法 | 返回类型 | 说明 |
    | --- | --- | --- |
    | `n == imm`、`n != imm`、`n < imm`、`n <= imm`、`n > imm`、`n >= imm` | `cond_expr` | 产出条件表达式对象。 |
    | `n == m`、`n != m`、`n < m`、`n <= m`、`n > m`、`n >= m`（`m`为`variable`） | `cond_expr` | 产出条件表达式对象。支持两个`variable`直接比较，无须先把比较值固化为立即数。 |
<!-- end id13 -->

## 约束说明

- 只能在Kernel函数体内构造；在Kernel函数体之外构造时，抛出携带`ccu_result::CCU_E_PTR`的异常。
- 默认构造只申请虚拟句柄，在Kernel函数体内恒成功不抛异常；标量寄存器物理资源不足时，由<<<>>>统一校验并返回`ccu_result::CCU_E_UNAVAIL`，不是在构造时抛出。
- 预约构造会校验预约句柄与`index`，`index`超出预约段范围（`[0, num-1]`，`num`为Host侧预约的标量寄存器数量）时抛出`ccu_result::CCU_E_PARA`异常。
- copy/move构造函数只拷贝`handle`字段、不申请新的标量寄存器，`variable v2 = v1;`后两个对象是同一个kernel内句柄；如需独立的`variable`，使用默认构造或[`array<variable>`](array.md)。
- 不应在kernel之外保存或比较`handle`值，翻译完成后句柄即失效。
- 不支持除法运算。
<!-- npu="950" id14 -->
- 对于Ascend 950PR&950DT系列产品：仅支持加法运算，不支持减法、乘法、按位逻辑与移位运算。
- 对于Ascend 950PR&950DT系列产品：立即数不可直接参与算术，须先赋给一个`variable`后再参与运算：`one = 1; v = v + one`。
<!-- end id14 -->
<!-- npu="960" id15 -->
- 对于Ascend 960DT系列产品：立即数可直接参与加、减、乘运算（`uint16_t`取值范围内）；按位逻辑与移位运算的操作数须为`variable`，立即数须先赋给一个`variable`后再参与运算。
<!-- end id15 -->

## 调用示例

```cpp
using namespace asc::ccu;

__ccu_host__ void my_kernel(ccu_kernel_arg arg) {
    variable n, i, one, step;

    // 赋立即数（翻译期固化）
    n = 100;
    i = 0;
    one = 1;
    step = 8;

    // variable间赋值
    variable cursor;
    cursor = i;           // cursor ← i

    // 算术：表达式模板写法（r = a + b），仅生成一条device加法
    variable sum;
    sum = i + step;       // sum ← i + step

    // 就地加法
    i += one;             // i ← i + one

    // 条件运算（供CCU_IF/CCU_WHILE等控制流宏使用）
    CCU_IF(n == 0) {
        // ...
    }

    return;
}
```
