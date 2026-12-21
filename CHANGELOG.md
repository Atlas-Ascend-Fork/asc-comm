# 更新日志

本文档记录asc-comm仓库的主要变更。

## 9.3.0 (2026-12)

### 新增

- 开放urma_jetty通信接口，支持远端写、值内联写与带通知写任务。
- 开放CCU通信接口，覆盖资源管理、参数加载/存储、数据搬运、归约、同步和流程控制。
- 开放统一的CommRW通算数据面编程接口，覆盖AI Core与AI CPU+TS两类通信引擎：AI Core侧提供远端读写、多SGE离散读写、远端归约写、原子操作、通知同步与批量提交；AI CPU+TS侧提供本地/远端读写与归约、通知同步、屏障和批量传输。
- 更新AIN单边通信接口，覆盖远端读写、信号同步、屏障同步。
- 提供urma_jetty、CCU、CommRW、AIN与MC²通信样例，覆盖单边通信、集合通信与通算融合场景。
- 新增通信编程指导与API参考文档。

### 兼容性说明

- Hcomm接口变更为CommRW：旧接口名（`Init`、`WriteNbi`、`ReadNbi`等）保留为兼容别名并自9.3.0起标记废弃（计划2027/12/31后移除），也可通过`hcomm/hcomm.h`调用，调用时输出废弃日志并转发到对应`asccomm*`接口；两套接口共享同一底层实现，推荐新代码迁移到CommRW（`asccomm*`）新拼写。
- AIN接口命名调整：接口类由`AscendC::Ain`调整为`asc::ain`，方法名同步调整为小写拼写（如`put`、`get`、`flush`）；旧拼写保留为兼容别名——`AscendC::Ain`/`AscendC::AinBarrierSession`包装类与PascalCase方法别名仍可使用（计划2027/12/31后移除），推荐新代码迁移到`asc::ain`新拼写。
