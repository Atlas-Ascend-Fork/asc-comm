# AscComm 性能测试报错初诊

用于分析失败、无数据或部分指标异常的现有运行目录。先按[结果判定与目录层级](results-and-ab.md#先确认本次运行与目录层级)识别查询、API、HCCL、对照或多场景结构，不把另一模式缺少的文件或字段当作错误。

## 读取顺序

1. 读取本轮 `console.log`或终端关键错误，以及实际存在的摘要，确认命令、失败阶段、退出码和运行身份。
2. 批跑先看 `scenarios`定位失败子场景；对照先区分 HCCL与 API。进入对应运行目录再读取诊断和 Rank 日志。
3. API 查看 `report/diagnostics.json`、`cluster_summary.json`及实际 `collected/ranks/rank_*/`中的 `status.json`、`stderr.log`、`stdout.log`和记录。查询失败查看 `query_summary.json`。
4. HCCL 查看 `hccl/summary.json`、相应 `attempts/attempt_*/hccl_analysis/audit.json`和 Rank 日志；对照报告关联失败查看 `report/comparison_error.json`。
5. 根据首个硬错误继续深入。某文件未生成时说明失败发生在其生成前，不依次把所有缺失文件都报为故障。

## 按现象定位

| 现象 | 优先查证 | 处理边界 |
| --- | --- | --- |
| 不认识参数、参数组合冲突 | 本版本 help、原始命令、查询模式、算子和类型组合 | 先判断工具版本和输入，不先归咎于 SDK或设备 |
| 环境预检、构建、链接失败 | 所选 SDK／MPI／Host HCCL路径、对应 `build.log`、`hccl.log`或 `query_probe.log`首条错误 | 环境权限规则见[参数参考](cli-and-troubleshooting.md#环境与执行规则) |
| 无候选、指定算法未命中、NO MEASUREMENTS | API 查询结果、请求与候选、测试计划和跳过原因 | 仅针对 API 按用户原始长度意图查询；HCCL-only 无需 API查询 |
| 采集或解析失败 | 对应 profiling 审计、原始采集文件、msprof和各 Rank归属 | 先区分执行成功但解析失败，不修改边界或伪造 0 来消除报错 |
| CCU阶段列为空 | 探针覆盖、所属窗口、正常通信列与阶段列的独立有效性 | 不立即推断整个性能测试失败或必然掉卡 |
| 启动偏差大、重试无改善 | 实际同步方式、Rank／节点时序、重试审计 | 设备同步仅是 API可选诊断方案；HCCL重试无改善时不反复扩大次数或阈值掩盖问题 |
| 执行、校验、超时失败 | 最早报错 Rank、实际加载库、包信息、原始 plog和参数 | 先区分框架／包／ABI／资源／通信库等来源，不能仅凭 execution_failed或 validation_failed断言责任归属 |

## 算法列为空

### API

查看 `report/diagnostics.json`中的 `algorithm_observation`、本轮 `algorithm_audit.json`和对应 Rank原始日志。依次区分：没有实际执行器证据、执行器冲突、对外名称无法映射、Rank间不一致，以及 `--sync device`对齐日志区间异常导致证据被排除。

候选查询成功不等于确认实际执行；执行器存在也不等于已确认对外名称或请求命中。仅受影响条目留空还是整 Rank证据失效，以审计原因和实际版本逻辑为准，不将空列直接认定为回退。

### HCCL

先确认本轮是否启用了额外算法采集，再看 `hccl/algorithm_collection/audit.json`中采集状态、各 Rank观察与错误，以及对应 `attempt_*/collected/ranks/`下日志。区分采集未执行、日志缺失／延迟、格式不兼容、数据量关联不足和 Rank间冲突。

额外采集的配置包含 DEBUG和 `HCCL_DEBUG_CONFIG=ALG`；核对实际采集子运行的环境，不要求把正式性能测量也改成 DEBUG。没有额外采集时仍可能有正式测量的算法证据；额外采集失败也不自动否定有效性能。名称来源说明见[算法与采集状态](results-and-ab.md#分开报告性能算法与采集状态)。

## 初诊交付与深度定位

报告问题分类、首个硬错误、证据路径、已知与待确认事实，以及可执行的下一步。已有初诊授权就完成这些工作；不要因“是否深入分析”的固定收尾再中断一次。

确认需要底层源码定位时，整理运行命令与配置、失败阶段与返回码、最早错误、产物位置及请求／实际算法。AICPU可按可用技能转入 hccl-api-aicpu-troubleshot，CCU可转入 asc-ccu-migration的框架排查部分；技能不可用时交付证据和明确的后续检查，不扩大为算法迁移或源码修改。
