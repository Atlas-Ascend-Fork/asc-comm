# 简介

AI Core（AIV）引擎提供数据面编程接口，API自顶向下分为两个编程层次：面向Rank编程以AIN单边通信为核心；面向Channel编程分为统一语义的CommRW接口与底层开放的urma_jetty接口。

## 接口分类

- [AIN](./ain/README.md)：面向Rank编程。基于对称窗口（Symmetric Window）与通信组（Team）的单边通信API，根据对端Rank ID自动解析通信通道与通信内存地址，提供远端读写、本端同步、点对点同步与屏障同步能力。
- [CommRW](./asccomm/README.md)：面向Channel编程的统一语义编程接口。提供C++接口，覆盖远端读写、多SGE离散读写、远端归约写、原子操作、通知同步与批量提交；配套Host侧多通道资源管理接口[Host CommRW](./asccomm/README.md)。
- [urma_jetty](./asccomm_work_queue/README.md)：面向Channel编程的底层开放接口。直接向工作队列构造并提交WQE通信任务，将队列、提交与完成时机的控制权开放给用户，提供SIMD与SIMT两套接口。
