---
id: D11-OPT-CACHE
title: 运行时着色器缓存
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderCache.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/drivers/panfrost/pan_disk_cache.c
  - mesa:src/gallium/drivers/panfrost/pan_shader_cache.h
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_shader.c
  - mesa:src/gallium/drivers/panfrost/pan_shader_cache_test.c
---
# 运行时着色器缓存

报告运行时着色器缓存能力，接上缓存会话入口，并把编译结果的读与写接到 panfrost 的私有钩子。

## 职责

- 负责：能力类型 155（`D3DWDDM2_2DDICAPS_SHADERCACHE`）的 `RequestRuntimeShaderCache` 回答真。运行时只在接口 2.2 起询问（判据见 [WDDM 2.x 接口表](../ddi-2-x/design.md)的"运行时判据"）。
- 负责：WDDM 2.2 的四个缓存会话入口（`pfnCalcPrivateShaderCacheSessionSize`、`pfnCreateShaderCacheSession`、`pfnDestroyShaderCacheSession`、`pfnSetShaderCacheSession`）与增减引用。
- 负责：把运行时的取值、存值回调包成 panfrost 的私有钩子，在把会话设为当前会话时填进 panfrost 的屏，会话清空或设备销毁时清掉。
- 负责：panfrost 侧的缓存键（编译器版本串、着色器的 NIR 哈希与变体键）、值的序列化与反序列化、钩子分发。
- 不负责：mesa 的磁盘缓存（`util/disk_cache`）。本构建已打开它（`-Dshader-cache=enabled`），但 D3D10/11 的建设备不打开：`pan_screen.c` 在 Windows 上不在建屏时打开，D3D10/11 只用本模块的运行时缓存会话。D3D9 在前端建屏之后打开，见[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/README.md)（`UMC-CC-DISK`）。
- 不负责：能力类型 155 的询问判据与 2.2 表的填法，归 [WDDM 2.x 接口表](../ddi-2-x/README.md)（`D11-OPT-DDI2X`）。
- 依赖：`D3D-LOAD-D111`（D3D11.1 接口与 2.2 表）、`D11-OPT-DDI2X`（2.2 档的设备函数表与核心层回调）。

## 怎么接

- 上报：类型 155 回 `RequestRuntimeShaderCache = TRUE`；运行时按接口档与构建号决定是否查询，查询后创建缓存会话并把它设为当前会话。
- 会话：`ShaderCache.cpp` 的四个入口。私有区只存运行时的会话句柄；设为当前会话时旧的 Release、新的 AddRef，同一个会话重复设置不再加引用；销毁的会话正是当前会话时 Release 并清空；设备销毁时 `ShaderCacheReleaseForDevice` 收尾。
- 钩子：设为当前会话时调 `panfrost_screen_set_shader_cache_hooks`，把设备指针（不透明指针）、取值、存值三个参数填进本设备的 panfrost 屏。钩子每屏一项，同进程的多个设备互不覆盖。取值回调按运行时的两段式协议读值（先取长度，再取值），存值回调直接写。
- 键：编译器版本串、着色器的 NIR 哈希与变体键的 SHA1。后两项与盘上缓存相同；第一段不同：运行时缓存是版本串，盘上缓存是含模块文件最后写入时间的驱动标识串，见[设计](design.md)的"键"。版本串含格式版本、mesa 版本、构建标识、GPU 号与影响编译的调试位。
- 值：程序二进制的长度、程序二进制、着色器信息、系统值四段，与盘上缓存原来的写法相同。
- 不缓存：钩子为空时 panfrost 走盘上缓存那一支。D3D10/11 的屏在 Windows 上不在建屏时打开盘上缓存，`screen->disk_cache` 为空，等于不缓存：编译结果只在本次进程内使用，与接上运行时缓存之前的行为相同。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d11/ShaderCache.cpp` | 四个会话入口、增减引用、panfrost 钩子的取值与存值实现 |
| `src/gallium/frontends/d3d10umd/Device.cpp` | 2.2 / 2.6 核心层回调里四个着色器缓存回调的取用 |
| `src/gallium/frontends/d3d10umd/State.h` | 设备上的当前会话与四个回调 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 类型 155 的应答、询问判据、会话切换的纯函数 |
| `src/gallium/drivers/panfrost/pan_disk_cache.c` | 版本串、键的组装、编译结果的序列化、钩子存储与分发 |
| `src/gallium/drivers/panfrost/pan_shader_cache.h` | 键、值的序列化与钩子分发的纯逻辑 |
| `src/gallium/drivers/panfrost/pan_screen.c` | 屏销毁时清空钩子 |
| `src/gallium/drivers/panfrost/pan_shader.c` | 编译前取值、编译后存值 |
| `src/gallium/drivers/panfrost/pan_shader_cache_test.c` | 键、值与钩子的单测 |

## 测试

单测与 ARM64 构建见[测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
