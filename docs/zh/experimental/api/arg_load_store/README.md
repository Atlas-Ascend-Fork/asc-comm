# 变量加载/存储

CCU kernel形参通过kernel启动参数传入。kernel运行期间，可以通过带token的地址，在该地址指向的内存位置与CCU变量之间读写标量值。

## 接口列表

[变量加载与存储](load_store_variable.md)介绍CCU变量与带token地址指向的内存位置之间的标量读写：

- `__ccu_load_variable`：读取带 token 的源地址所指向的内存，并写入 CCU 变量。
- `__ccu_store_variable`：将 CCU 变量的值写入带 token 的目标地址所指向的内存。
