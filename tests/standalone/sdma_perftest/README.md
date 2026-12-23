# SDMA perftest 主机回归测试

这些测试使用实际样例代码和 mock ACL/HCCL 接口，不需要 NPU，也不链接 CANN 运行库。
需要 Linux、C++17 编译器、CMake 3.16+、CANN 头文件和与样例配套的 HCOMM 头文件。

```bash
export ASCEND_HOME_PATH=/path/to/cann
export HCOMM_SOURCE_DIR=/path/to/hcomm
cmake -S tests/standalone/sdma_perftest -B build/sdma-perftest-tests
cmake --build build/sdma-perftest-tests -j4
ctest --test-dir build/sdma-perftest-tests --output-on-failure
```

`HCOMM_SOURCE_DIR` 指向包含 `include/hccl` 的 HCOMM 源码根目录，其头文件优先于 CANN 中的版本。
该目录仅供测试编译使用，不引入运行时依赖。验证时使用 HCOMM 提交
`b48c53a54862575d13a7156b712db3ac7a4c2843` 和 CANN 9.2.0 头文件。

- `sdma_resource_context`：三 rank 场景下每条通道与远端地址的绑定、序列化往返，以及缺失 tag、空地址、长度不足和查询失败。
- `sdma_cleanup`：显式请求 1 GiB 大页及普通页回退、错误返回清理、跨 rank 完成等待、释放顺序、重复清理，以及同步/销毁/解映射失败时禁止提前释放内存。

这些测试不覆盖真实 PCIe ATU 映射、SDMA 传输、硬件性能或拷贝数据正确性；上述场景需在配套 CANN 和至少两张 NPU 上验证。
