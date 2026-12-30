# 平台识别

查询前必须先确定目标架构。架构号是事实库的主键之一，用错架构会得到完全错误的容量结论。

## 架构号与产品名

| 架构号 | dav 名 | 代表产品 | 文档里的 npu 标记 |
| --- | --- | --- | --- |
| 3510 | dav-3510 | Ascend 950PR / 950DT / 960DT | 950、960 |
| 2201 | dav-2201 | Ascend 910B / A2（**不支持 Jetty**） | A3、910b |

## 识别顺序

1. 用户明确给出架构号或产品名：直接映射。
2. 用户给出 __NPU_ARCH__ 宏或 dav-* 编译目标：按上表映射。
3. 用户给出 SocVersion：取其数字部分按上表匹配；对不上时不要猜。
4. 都没有：按项目缺省架构查询。缺省值来自环境变量 `ASCCOMM_KNOWLEDGE_ARCH`，或仓库根 `.asc_harness/knowledge.env` 里的同名键；两者都没有时不猜，先确认目标平台。

显式 `--arch` 始终优先于缺省值。查询回执的 `request.arch` 记录实际生效的架构，包括从缺省值回填的情况，所以重放结果与首次查询一致。

## 注意

- 文档页“产品支持情况”里 310b / 310p / 910 等型号当前未登记在事实库中，查这些架构会返回未命中。
- 960DT 在文档里标为支持 Jetty，架构号归入 3510；本库的 npu_arch.notes 记录了这一点。
- 架构号与 CANN 版本无关：version 字段描述的是 API 生命周期，不是芯片架构。
- **Jetty / asccomm_work_queue 只在 3510 上提供**。源码只有 `asccomm_work_queue/impl/platform_v310`，没有 `platform_v220`；Jetty API 文档的产品支持表也声明 Atlas A3 系列不支持。查 2201 的 Jetty 接口会返回未命中，这是预期结果，不要放宽到其他架构。
- 事实库为 2201 只登记“Jetty 不支持”这一条结论（`arch_feature.protocol_ub_ctp = unsupported`、`arch_change.jetty-api-availability`）。asccomm 层在 2201 上的 ROCE 规格属于另一层，不在本库范围。
