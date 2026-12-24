# AICPU SDMA性能测试

## 样例介绍

通过ASCCOMM AICPU C ABI测量本地copy和reduce的下发时延和带宽。

`--memory-type`选择测试内存：`device`使用通信域CCL buffer，`host`优先使用1 GiB大页内存。Host用`mmap(MAP_HUGETLB | MAP_HUGE_1GB)`显式申请1 GiB大页（失败时回退普通页，仅保证系统页对齐；日志记录实际分配方式），并调用`HcommMemHostMap2Dev`映射为device VA。该接口在950 PCIe场景下走`rtHostRegisterByPciAtu`（PCIe ATU方式），普通`aclrtHostRegister`不经过ATU，SDMA无法寻址其返回的地址。AICPU kernel用该device VA做本端拷贝，验证PCIe SDMA访问host内存的通路。

样例通过`dlopen`动态加载`HcommMemHostMap2Dev`/`HcommMemHostUnmapFromDev`。**测试host内存时，必须使用CANN 9.3.0或以上的配套版本**；更早的CANN未导出这两个符号，运行时会报符号缺失并退出。仅测试device内存时不依赖该接口。

`--target`选择host内存的访问方式：`local`为本端SDMA访问本端host（用`asccomm_local_copy_on_thread`，本地数据通路，不申请peer通道），`peer`为本端SDMA访问对端host（用`asccomm_read_on_thread`，需要至少2张卡），`mte`为本端device按指针直接访问本端host（本地数据通路，不申请peer通道）。`mte`是保留的命令行名称，实际执行AICPU普通指针读写，并非AIV MTE指令；日志/CSV统一标为`aicpu_direct_read`。所有模式仍复用多rank通信控制面，要求至少2张可见NPU。该样例校验计时记录，不校验拷贝数据，不能仅凭运行通过判定数据正确性。

`--memory-type host`不支持`-t reduce`：该组合在命令行和算子入口都会被拒绝；`all`在host下表示按`--target`执行对应的host访问。`mte`计时的是同步整批读写耗时，只能配合`--drain`测带宽，不能与SDMA API下发时延直接比较。

| 测试类型 | AICPU接口 |
| --- | --- |
| `copy` | `asccomm_local_copy_on_thread` |
| `reduce` | `asccomm_local_reduce_on_thread` |
| `all` | 依次执行`copy`和`reduce` |

`reduce`使用SDMA支持的`INT32 + SUM`。源和目的缓冲区分离，输入初始化为`rankId + 1`，目的区同样初始化为`rankId + 1`，因此单次reduce后期望结果为`2 × (rankId + 1)`。

## 目录结构

```text
sdma_perftest/
├── CMakeLists.txt
├── inc/
│   ├── asccomm_custom_sdma_perftest.h
│   └── common.h
├── op_host/sdma_perftest.cc
├── op_kernel_aicpu/
│   ├── aicpu_kernel.cc
│   └── libcustom_sdma_perftest_kernel.json
├── scripts/asccomm_custom_sdma_perftest_aicpu_check_cfg.xml
├── testcase/
│   ├── main.cc
│   └── Makefile
└── run.sh
```

Host入口准备算子参数，AICPU kernel执行测试并计时。两套样例共用的资源申请、kernel加载和计时实现在[utils](../utils)。

## 环境准备

本样例支持Ascend 950PR&950DT系列产品与Ascend 960DT系列产品，要求单机至少两张可见NPU。各可见NPU分别执行本地copy和reduce测试。测试host内存时要求CANN 9.3.0或以上配套版本。

## 编译自定义算子包

单独编译时，从仓库根目录执行以下命令，并按实际安装位置调整CANN路径。

```bash
source /usr/local/Ascend/cann/set_env.sh
cd examples/aicpu_ts/aicpu_ts_direct
bash build.sh --vendor=cust --ops=sdma_perftest_aicpu \
  --custom_ops_path=./sdma_perftest
```

## 安装自定义算子包

自定义算子安装包在`./build_out`目录下，通过`--install`参数进行安装：

```bash
./build_out/cann-custom_sdma_perftest_aicpu_linux-<arch>.run --install --install-path=<ascend_cann_path>
```

> 其中：
>
> - `<arch>`是当前编译环境的系统架构
> - `<ascend_cann_path>`是可选参数，表示CANN软件包安装目录。默认为`ASCEND_CUSTOM_OPP_PATH`或`ASCEND_OPP_PATH`环境变量所在的CANN软件包路径

## 执行自定义算子

### 关闭AICPU算子验签功能

源码编译生成的AICPU算子包`aicpu_asccomm_custom_sdma_perftest.tar.gz`会在业务启动时加载至Device，加载过程中默认会由驱动进行安全验签，确保包可信。默认构建生成的算子包未签名，测试该包时需要关闭驱动验签。

**关闭验签方式：**

配套使用Ascend HDK 25.5.T2.B001及以上版本，并通过该Ascend HDK自带的npu-smi工具关闭验签。以下为参考命令，需要以root用户在物理机上执行（以device 0为例）。

```shell
npu-smi set -t custom-op-secverify-enable -i 0 -d 1    # 开启验签配置
npu-smi set -t custom-op-secverify-mode -i 0 -d 0      # 关闭用户自定义验签
```

其中：

- `-i`用于指定设备ID，即通过“npu-smi info -l”命令查出的NPU ID
- `-d`用于指定对应配置项的属性值

> [!CAUTION]
> 关闭驱动安全验签机制存在一定的安全风险，需要用户自行确保自定义通信算子的安全可靠，防止恶意攻击行为。

### 使用脚本一键运行

完成验签配置后，可以使用一键脚本，也可以按下文步骤手动运行。脚本会编译并安装算子包、登记白名单并运行测试。

从仓库根目录运行，例如：

```bash
bash examples/aicpu_ts/aicpu_ts_direct/sdma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t copy --exponent-range 3 17 --warmup 100 --loop-count 1000 --drain
```

该命令测量`copy`的带宽。去掉`--drain`可测接口下发时延，其他选项见[运行参数](#运行参数)。

测试host内存时增加`--memory-type host`，例如：

```bash
bash examples/aicpu_ts/aicpu_ts_direct/sdma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t copy --memory-type host --exponent-range 3 17 --warmup 100 --loop-count 1000 --drain
```

验证本端host内存访问：

```bash
bash examples/aicpu_ts/aicpu_ts_direct/sdma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t copy --memory-type host --target local --exponent-range 3 17 --warmup 100 --loop-count 1000 --drain
```

用指针直接访问做对比：

```bash
bash examples/aicpu_ts/aicpu_ts_direct/sdma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t copy --memory-type host --target mte --exponent-range 3 17 --warmup 100 --loop-count 1000 --drain
```

### 手动配置AICPU白名单

在`${ASCEND_HOME_PATH}/conf/ascend_package_load.ini`中加入以下条目，使运行时能加载SDMA kernel包。同名条目已有时无需重复添加。

```ini
name:aicpu_asccomm_custom_sdma_perftest.tar.gz
install_path:2
optional:true
package_path:opp/vendors/cust/aicpu/kernel
load_as_per_soc:false
```

### 手动编译并运行测试用例

```bash
cd sdma_perftest/testcase
make
export LD_LIBRARY_PATH="${ASCEND_HOME_PATH}/opp/vendors/cust/lib64:${ASCEND_HOME_PATH}/asc/lib64:${LD_LIBRARY_PATH}"
./custom_sdma_perftest \
  -t copy \
  --exponent-range 3 17 \
  --warmup 100 \
  --loop-count 1000
```

### 运行参数

| 参数 | 缩写 | 取值范围 | 默认值 | 说明 |
| --- | --- | --- | --- | --- |
| `--test-type <type>` | `-t` | `copy` / `reduce` / `all` | `all` | 选择AICPU本地SDMA接口。host模式不支持`reduce` |
| `--memory-type <type>` | - | `device` / `host` | `device` | 选择源内存。`host`使用`HcommMemHostMap2Dev`返回的device VA；目的始终为本端device CCL buffer |
| `--target <type>` | - | `local` / `peer` / `mte` | `peer` | 仅host模式生效。`local`为本端SDMA访问本端host，`peer`为本端SDMA访问对端host，`mte`为本端device按指针直接访问本端host |
| `--exponent-range <min> <max>` | - | `2 <= min <= max <= 28` | `3 17` | 每笔传输`2^exp`字节。指数28时，每个rank的本地CCL buffer至少需要512MiB，源和目的区域各占256MiB。CCL buffer容量为`HCCL_BUFFSIZE`配置值的两倍，运行前执行`export HCCL_BUFFSIZE=256`可获得512MiB。 |
| `--warmup <count>` | - | 0～1000000 | `100` | 每个数据点预热次数，不计入性能窗口 |
| `--loop-count <count>` | - | 1～1000000 | `1000` | 每个数据点计时次数 |
| `--drain` | - | 开关，无参数 | 关闭 | 测量包含本地队列完成等待的整批带宽。`mte`必须开启 |

## 统计口径

每个rank分别对每个接口和数据量计时。

- 默认测下发时延。每次调用前等本地队列完成，在普通模式下从进入copy/reduce API计到返回。`SingleCoreTime/us`为各次调用耗时之和（微秒）除以`loop-count`。CSV的带宽列填0。
- 开启`--drain`测带宽。预热完成后开始计时，开启batch，连续提交`loop-count`笔操作，结束batch。peer模式在预热批和正式批结束前追加`asccomm_channel_drain_on_thread`并等待其完成，再等本地运行时提交队列（RTSQ）队头追上已提交的队尾后停表，确保对端host读取已完成。`Bandwidth/GB/s = 单笔字节数 × loop-count / 整批耗时（纳秒）`。此时`SingleCoreTime/us`表示整批耗时（微秒）除以操作数。

## 样例结果

每个rank的结果写入`testcase/output/sdma_<lat|bw>_device_pe<rank>.csv`，host模式写入`testcase/output/sdma_<lat|bw>_host_<local|peer|mte>_pe<rank>.csv`。文件名包含target，依次运行peer、local、mte不会互相覆盖。

输出使用ERROR级别，便于从device日志中过滤：

```text
[SDMA_PERFTEST] API[asccomm_local_copy_on_thread] Drain[Yes] DataSize/B[8] Blocks[1] UBsize/KB[16] Loop[1000] Bandwidth/GBps[...] SingleCoreTime/us[...]
[SDMA_PERFTEST] API[asccomm_local_reduce_on_thread] Drain[No] DataSize/B[8] Blocks[1] UBsize/KB[16] Loop[1000] SingleCoreTime/us[...]
```

过滤命令：

```bash
grep '\[SDMA_PERFTEST\]' <log>
```

## 正确性

Host在stream同步后逐条核对所选接口、数据量指数和完成标记`rankId + 1`，全部匹配才判定通过。该检查只覆盖结果记录。

## 约束

1. 支持Ascend 950PR&950DT系列产品与Ascend 960DT系列产品，CANN版本要求见[环境准备](#环境准备)。
2. `reduce`仅使用SDMA当前支持的`INT32 + SUM`，不使用`UINT32`。
3. 数据量按4字节对齐，测试范围建议保持`min >= 2`。
4. 本地操作不依赖对端rank，但为复用AICPU通信控制面，仍要求至少2张NPU。

### Host资源生命周期

host内存映射和peer通信域注册均由testcase管理。peer模式以`SDMA_PERFTEST_HOST_MEM_TAG`注册`HcommMemHostMap2Dev`返回的device VA（类型为`COMM_MEM_TYPE_DEVICE`），将句柄传给算子；原始host hVA仅用于后续解除映射。每条通道保存并序列化自己的远端地址及长度。仅host peer模式申请通道；device、host local/mte均跳过peer链路申请。

同一通信域的缓存通道必须复用原注册句柄，切换缓冲区应重建通信域。所有rank完成后先销毁通信域（释放注册和通道），再解除host映射、释放内存；失败返回也执行清理。若同步、通信域销毁或解除映射失败，则保留可能仍被引用的资源至进程退出，避免提前释放。
