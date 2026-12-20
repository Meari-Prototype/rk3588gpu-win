# 测试

编译期核对、单测、构建与探针；最后写已知限制。

## 编译期核对

- `Device.cpp` 的 `static_assert` 核对 2.2 / 2.6 核心层回调结构里四个着色器缓存回调的次序（取值、存值、`AddRef`、`Release` 依次追加在 2.0 的前部之后），以及 `D3DWDDM2_2DDI_SHADERCACHE_HASH` 是 16 字节。
- `Adapter.cpp` 的 `static_assert` 核对类型 155 与 `D3DWDDM2_2DDICAPS_SHADERCACHE` 同值。
- `UmdPolicy.h` 的会话切换是纯函数，引用计数与空指针判据由 `UmdPolicy_test` 覆盖。

## 单测

- mesa 单测（`mesa\build.ps1 -Arch x64 -Test`）：121 条，`Ok: 120  Fail: 0  Skipped: 1`。新增的 `pan_shader_cache` 一条覆盖：
  - 版本串：按开发板实测的 GPU 号 0xa8670005 计算，含 `gpu=a8670005`、`flags=0000000000000000` 与 `build=<构建标识>`；换 GPU 号、换构建标识后串都不同；最长的构建标识（32 位十六进制）与全 1 的 GPU 号、调试位不截断。
  - 键：同样三项输入回同一个键；与独立计算的 `SHA1(版本串 || NIR 哈希 || 变体键)` 相同；三项各变一次键都变。
  - 值：程序二进制、着色器信息、系统值三段往返逐字节相同；空二进制同样往返；每一个截断长度都回 false；长度字段越界（`0xffffffff`）回 false。
  - 钩子：钩子为空时不调用回调；不命中；存值后命中且往返相同；键不同不命中；取值回调回错按不命中；存值回调回错回 false 且旧值不变；命中的值被截短时读不回来。
  - 按屏登记（`test_slots`）：两个屏各一项、各找到自己的设备指针；经一个屏的钩子存值不进另一个屏的缓存；清除一个屏只摘下它，另一个屏照旧；同一地址再登记是新的一项；摘表尾与表头后表空。加锁与等待正在进行的回调不在单测里执行（要两个线程与驱动的编译路径）。
- `UmdPolicy_test`：类型 155 的 `DataSize` 0/3/4/8/12、询问判据逐档、会话切换的空指针与重复设置（见 [WDDM 2.x 接口表 › 测试](../ddi-2-x/testing.md)）。

## 构建

ARM64 从 `mesa\src\mesa-26.0.8` 增量构建，新建文件 0 警告；改动文件的警告都是改动前就有的：

| 架构 | 命令 | 结果 | 产物 |
|---|---|---|---|
| ARM64 | `mesa\x4-panfrost.ps1 -D3d10umd -Arch arm64 -BuildDir mesa\build\a-arm64` | 退出码 0，`FAILED 行：共 0` | `mesa\out\20261108-064527-x4umd\arm64\` |

- `pan_disk_cache.c`、`ShaderCache.cpp`、`Device.cpp` 没有警告。`pan_screen.c`、`pan_shader.c` 的警告来自包含的 `nir_builder.h` 与 `NIR_PASS` 宏，改动前就有。
- x64、x86 的 DLL 不构建：本模块没有按架构分支的代码，改动只经过 ARM64 的构建验证。

## 探针

本模块没有自己的探针组。`fl11probe -opt` 的 `opt_caps` 打印 `D3D11_SHADER_CACHE` 结构，WARP 上只打印不判；本项目设备的字段要在开发板上看，判据见 [WDDM 2.x 接口表 › 设计](../ddi-2-x/design.md)的"运行时判据"。

## 已知限制

- 电脑上用 `-swdll` 无法创建 2.2 设备（软件 KMT thunk 路径，见 [WDDM 2.x 接口表 › 测试](../ddi-2-x/testing.md)的"已知限制"），缓存会话与命中在电脑上走不到。实际命中要看开发板上 dwm 或探针进程的日志。
- 缓存是尽力而为：运行时缓存写失败只影响下一次启动的编译时间，不影响画面与正确性。
