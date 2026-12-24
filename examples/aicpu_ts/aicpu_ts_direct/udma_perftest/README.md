# AICPU UDMA性能测试

## 样例介绍

通过ASCCOMM AICPU C ABI测量远端读写的下发时延和带宽。

| 参数值 | AICPU接口 |
| --- | --- |
| `write` | `asccomm_write_on_thread` |
| `write_reduce` | `asccomm_write_reduce_on_thread` |
| `write_with_notify` | `asccomm_write_with_notify_on_thread` |
| `write_reduce_with_notify` | `asccomm_write_reduce_with_notify_on_thread` |
| `read` | `asccomm_read_on_thread` |
| `read_reduce` | `asccomm_read_reduce_on_thread` |
| `batch_transfer` | `asccomm_batch_transfer_on_thread` |
| `all` | 依次执行以上全部接口 |

## 目录结构

```text
udma_perftest/
├── CMakeLists.txt
├── inc/
│   ├── asccomm_custom_udma_perftest.h
│   └── common.h
├── op_host/udma_perftest.cc
├── op_kernel_aicpu/
│   ├── aicpu_kernel.cc
│   └── libcustom_udma_perftest_kernel.json
├── scripts/asccomm_custom_udma_perftest_aicpu_check_cfg.xml
├── testcase/
│   ├── main.cc
│   └── Makefile
└── run.sh
```

Host入口准备算子参数，AICPU kernel执行测试并计时。两套样例共用的资源申请、kernel加载和计时实现在[utils](../utils)。

## 环境准备

本样例支持Ascend 950PR&950DT系列产品与Ascend 960DT系列产品（CANN 9.3.0或以上版本），需在同一台主机上使用两张互联的NPU。样例使用前两张可见NPU，可通过`ASCEND_RT_VISIBLE_DEVICES`指定测试设备。

## 编译自定义算子包

单独编译时，从仓库根目录执行以下命令，并按实际安装位置调整CANN路径。

```bash
source /usr/local/Ascend/cann/set_env.sh
cd examples/aicpu_ts/aicpu_ts_direct
bash build.sh --vendor=cust --ops=udma_perftest_aicpu \
  --custom_ops_path=./udma_perftest
```

## 安装自定义算子包

自定义算子安装包在`./build_out`目录下，通过`--install`参数进行安装：

```bash
./build_out/cann-custom_udma_perftest_aicpu_linux-<arch>.run --install --install-path=<ascend_cann_path>
```

> 其中：
>
> - `<arch>`是当前编译环境的系统架构
> - `<ascend_cann_path>`是可选参数，表示CANN软件包安装目录。默认为`ASCEND_CUSTOM_OPP_PATH`或`ASCEND_OPP_PATH`环境变量所在的CANN软件包路径

## 执行自定义算子

### 关闭AICPU算子验签功能

源码编译生成的AICPU算子包`aicpu_asccomm_custom_udma_perftest.tar.gz`会在业务启动时加载至Device，加载过程中默认会由驱动进行安全验签，确保包可信。默认构建生成的算子包未签名，测试该包时需要关闭驱动验签。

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
bash examples/aicpu_ts/aicpu_ts_direct/udma_perftest/run.sh --install-path=/usr/local/Ascend \
  -t write_with_notify --exponent-range 8 20 --warmup 100 --loop-count 1000 --drain
```

该命令测量`write_with_notify`的带宽。去掉`--drain`可测接口下发时延，其他选项见[运行参数](#运行参数)。

### 手动配置AICPU白名单

在`${ASCEND_HOME_PATH}/conf/ascend_package_load.ini`中加入以下条目，使运行时能加载UDMA kernel包。同名条目已有时无需重复添加。

```ini
name:aicpu_asccomm_custom_udma_perftest.tar.gz
install_path:2
optional:true
package_path:opp/vendors/cust/aicpu/kernel
load_as_per_soc:false
```

### 手动编译并运行测试用例

```bash
cd udma_perftest/testcase
make
export LD_LIBRARY_PATH="${ASCEND_HOME_PATH}/opp/vendors/cust/lib64:${ASCEND_HOME_PATH}/asc/lib64:${LD_LIBRARY_PATH}"
./custom_udma_perftest \
  -t write_with_notify \
  --exponent-range 8 20 \
  --warmup 100 \
  --loop-count 1000
```

### 运行参数

| 参数 | 取值范围 | 默认值 | 说明 |
| --- | --- | --- | --- |
| `-t, --test-type` | `write`, `write_reduce`, `write_with_notify`, `write_reduce_with_notify`, `read`, `read_reduce`, `batch_transfer`, `all` | `all` | 选择AICPU接口或全部接口 |
| `--exponent-range <min> <max>` | `2 <= min <= max <= 28` | `8 20` | 每笔传输为`2^exp`字节。测256MiB（指数28）时，本地和对端CCL buffer均需至少256MiB |
| `--warmup <count>` | 0～1000000 | `100` | 每个数据点预热次数 |
| `--loop-count <count>` | 1～1000000 | `1000` | 每个数据点计时次数 |
| `--drain` | 开关，无参数 | 关闭 | 开启后计时窗口包含`channel drain`并输出带宽；关闭时仅输出数据量和时延 |

## 统计口径

每个API、每档数据量分别预热和计时。当前输出记录`Npus`、`Blocks`和`Loop`。UB大小在CSV中记为`UBsize/KiB`，在设备日志中记为`UBsize/KB`。AICPU版本的`Blocks`固定为1，`UBsize`为记录字段，不作为SHMEM那样的低阶接口入参。

- 开启`--drain`时，每个rank在预热批完成并与对端同步后开始计时。正式批连续下发`loop-count`笔操作，加入channel drain，结束batch以提交剩余命令。AICPU等到本地运行时提交队列（RTSQ）执行完drain wait时停表，随后与对端同步。
- 带宽取`数据量（B）× loop-count / 正式批耗时（ns）`，单位为GB/s。带宽CSV的`SingleCoreTime/us`由正式批耗时平摊到每笔操作得到。逐笔API下发时延在关闭drain时单独测量。
- `--drain`关闭：使用自动下发，每次调用前通过线程实体定位本地RTSQ，等待硬件队头追上已提交的队尾，仅计该次API调用。`SingleCoreTime/us`为各次调用耗时的平均值。
- 输出中的`API`字段直接为ASCCOMM AICPU接口名。

## 样例结果

每个rank的结果写入`testcase/output/udma_lat_pe<rank>.csv`或`testcase/output/udma_bw_pe<rank>.csv`。

```text
[UDMA_PERFTEST] API[asccomm_write_on_thread] Drain[Yes] DataSize/B[256] Npus[2] Blocks[1] UBsize/KB[16] Loop[1000] Bandwidth/GBps[...] SingleCoreTime/us[...]
[UDMA_PERFTEST] API[asccomm_write_on_thread] Drain[No] DataSize/B[256] Npus[2] Blocks[1] UBsize/KB[16] Loop[1000] SingleCoreTime/us[...]
```
