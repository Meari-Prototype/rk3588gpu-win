---
id: D12-CACH
title: 缓存与管线库
paths: []
---
# 缓存与管线库

三个小模块都把编译与管线的结果留存下来，省去重复编译。着色器缓存以 DXIL 哈希、根签名与编译器版本为键缓存 Mali 二进制。管线库把管线集合序列化与反序列化。缓存的管线状态把单个 PSO 的编译结果序列化与载入。共用数据是同一套键的构成与序列化格式，键里的根签名布局来自[描述符与根签名](../binding/README.md)。边界：编译本身归[DXIL 着色器与计算管线](../shaders/README.md)与[图形着色器](../gfx-shaders/README.md)。缓存放哪里、什么时候淘汰由 D3D12 运行时给的回调决定；三个小模块都不建缓存文件，缓存的管线状态没有专门的 DDI，经管线库实现。

## 运行时的缓存接口与 DDI 的对应

| API 一侧的机制 | 落到的 DDI | 详见 |
|---|---|---|
| 运行时管理的着色器缓存（`AUTOMATIC_INPROC_CACHE`、`AUTOMATIC_DISK_CACHE`）；驱动自管的缓存（`DRIVER_MANAGED_CACHE`）与 `ShaderCacheControl` | 扩展特性表报告并启用 `D3D12DDI_FEATURE_0021_SHADERCACHING`（扩展特性登记表里恒报的一行），运行时经 `pfnSetExtendedFeatureCallbacks` 交来表类型 10 的取值、存值回调，驱动在 `pfnCreatePipelineState` 里调用；驱动自管的缓存经选项数据的 `DriverManagedShaderCachePresent` 与设备核心表的 `pfnImplicitShaderCacheControl`。应用自建的缓存会话（`CreateShaderCacheSession`）由运行时实现，不经驱动 | [运行时着色器缓存的规则](shader-cache/platform.md) |
| `ID3D12PipelineLibrary`（建库、存入、载入、序列化） | 设备核心表的管线库六个函数（下标 85～90）；载入时运行时在建着色器、子状态与管线状态的结构里填 `LibraryReference`（推断）。驱动按库句柄与 `PipelineIndex` 取条目；库只存管线状态，建着色器与子状态里的引用只写原因后按对象自己的副本建。名字与下标的对应由运行时维护 | [管线库的规则](pipeline-library/platform.md) |
| `GetCachedBlob` 与描述里的 `CachedPSO` | 没有专门的 DDI。由运行时经管线库实现（推断）；库的生存期与下标由谁定、版本不符由谁判，资料没有写。库头不符时驱动返回 `D3D12_ERROR_DRIVER_VERSION_MISMATCH`（0x887e0002）或 `D3D12_ERROR_ADAPTER_NOT_FOUND`（0x887e0001） | [缓存的管线状态的规则](cached-pso/platform.md) |
| Advanced Shader Delivery：微软的编译运行时与命令行工具预编译管线状态 | 不是 D3D12 运行时的 DDI。驱动另出一个插件 DLL，导出 `D3D12OpenCompilerDDI`，按插件 DDI 协商版本、回答能力与适配器族，编译管线状态并把每阶段的键与值交进编译运行时的缓存会话；键与值的格式与驱动的着色器缓存相同 | [离线编译插件](compiler-plugin/README.md) |

## 下级模块

<!-- docs-tree:begin -->
- [着色器缓存回调](shader-cache/README.md)（`D12-CACH-SHC`）：按 DXIL 哈希、根签名与编译器版本缓存 Mali 二进制。
- [管线库](pipeline-library/README.md)（`D12-CACH-PLIB`）：管线库的创建、加入与序列化。
- [缓存的管线状态](cached-pso/README.md)（`D12-CACH-CPSO`）：缓存管线状态的序列化与载入。
- [离线编译插件](compiler-plugin/README.md)（`D12-CACH-PLUG`）：不依赖适配器的编译插件 DLL，供安装时或云端预编译管线状态。
<!-- docs-tree:end -->
