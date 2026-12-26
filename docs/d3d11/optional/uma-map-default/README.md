---
id: D11-OPT-UMA
title: 统一内存与默认资源映射
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/Resource.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyResource_test.cpp
---
# 统一内存与默认资源映射

报告统一内存，并允许映射有 CPU 访问标志的默认缓冲与默认纹理。

## 职责

- 负责：报告统一内存。能力类型 145（`D3DWDDM2_0DDICAPS_MEMORY_ARCHITECTURE`）回 `UMA=TRUE`、`CacheCoherent=FALSE`。GPU 与 CPU 共用同一份物理内存，但 GPU 的写要经缓存维护才对 CPU 可见 `[参考: docs/external/mali-g610/paging.md:57-63]`；D3D12 一侧同样回答 `UMA=TRUE`、`CacheCoherent=FALSE` `[参考: docs/d3d12/loading/caps/reference.md:44]`。应答由纯函数 `Wddm20CapsAnswer` 给出（`UmdPolicy.h`）。
- 负责：收下带 CPU 访问标志的默认缓冲。运行时在接口报到 WDDM 1.3 之后自己把 `D3D11_FEATURE_DATA_D3D11_OPTIONS1::MapOnDefaultBuffers` 置 1，并把 CPU 访问放在 `D3D11DDIARG_CREATERESOURCE::MapFlags`（`D3D10_DDI_CPU_ACCESS`）里、`Usage` 仍是 `DEFAULT`。这类资源只能绑 `SHADER_RESOURCE` 与 `UNORDERED_ACCESS`、不能带 `MISC` 位、只能是单采样缓冲 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_feature_data_d3d11_options1]`（"Mappable default buffers"）。判定是纯函数 `MappableDefaultVerdictFor`，`Resource.cpp` 的 `CreateResource11` 按它收下或写原因拒绝。
- 负责：收下带 CPU 访问标志的默认纹理，并按 `TextureLayout` 选布局。运行时在接口报到 WDDM 2.0 之后自己把 `MapOnDefaultTextures` 置 1；纹理的 `TextureLayout` 字段只在接口不低于 2.0 的结构里存在，低接口下不读。`ROW_MAJOR` 建线性布局，`UNDEFINED` 带 CPU 访问标志走 panfrost 现有的暂存副本，标准 64 KiB 交错与设备相关布局拒绝。判定是纯函数 `TextureLayoutVerdictFor`。
- 负责：`pfnGetResourceLayout`。按 panfrost 的布局回答：线性资源报 `ROW_MAJOR` 与逐子资源的偏移、行距、深度步长；其余报 `UNDEFINED` 与全 0。
- 负责：这类资源的映射。仍走 `ResourceMap`，没有新增入口：panfrost 的映射入口按 BO 等（`panfrost_flush_writer` 加 `panfrost_bo_wait`），GPU 的写在 `Map` 返回前可见；平铺与压缩布局的纹理走 panfrost 的暂存副本。
- 不负责：`TextureLayout` 之外的资源形状限制（格式、维度、采样数），归[资源与上传](../../../d3d-umd/resources/resources-upload/README.md)（`D3D-RES-UPLD`）。
- 依赖：`D3D-RES-UPLD`（资源与上传）。默认资源的映射在它的映射路径上扩展，`ROW_MAJOR` 的线性布局经它的建资源路线建出。

## 怎么接

- 类型 145 与 2.0 的其余类型同走 `Wddm20CapsAnswer`，只在接口不低于 2.0 时回答（`GetCaps` 的判据）。应答结构是 `{BOOL UMA; BOOL CacheCoherent;}`，`DataSize` 只放得下一个字段时只写 `UMA`。
- 默认缓冲：`CreateResource11` 在共享请求判定之后、杂项位检查之前判这一类资源。判定为"不是这一类"时（`MapFlags` 没有 CPU 访问位，或 `Usage` 不是 `DEFAULT`）照原路径建，行为与改前逐行相同。拒绝按建资源入口的口径回 `E_OUTOFMEMORY` 并写一行原因（对象、字段与取值）。
- 默认纹理：WDDM 2.0 起的设备函数表把建资源槽换成 `CreateResource11Wddm2_0`，它读 `TextureLayout` 后转进公共实现。11.x 与 10.x 的表仍用 `CreateResource11` / `CreateResource`，不读这个字段。`ROW_MAJOR` 经 `resource_create_with_modifiers` 指定 `DRM_FORMAT_MOD_LINEAR`；`UNDEFINED` 带 CPU 访问标志照原路径建；标准交错与设备相关布局回 `E_OUTOFMEMORY` 并写原因。
- 映射：`ResourceMap` 不改，映射仍走原来的 `buffer_map` / `texture_map`。次序由 gallium 的映射入口负责：panfrost 按 BO 等，资源解绑之后也等得到；`DONOTWAIT` 时不阻塞，交给驱动的映射自己报忙。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 类型 145 的常量与应答、`MappableDefaultVerdictFor`、`TextureLayoutVerdictFor`、布局出参的纯函数与拒绝文本 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` | `GetCaps` 的注释与 WDK 值的 `static_assert` |
| `src/gallium/frontends/d3d10umd/Resource.cpp` | `CreateResource11` 的收下与拒绝、`CreateResource11WithTextureLayout` 的布局分流与线性布局的建法 |
| `src/gallium/frontends/d3d10umd/Resource.h` | `CreateResource11Wddm2_0` 的声明 |
| `src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp` | 2.0 表的建资源槽与 `pfnGetResourceLayout` |
| `src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp`、`UmdPolicyResource_test.cpp` | 单测第 18d 节（Caps）、第 34、35 节（Resource） |

## 测试

单测、探针与已知限制见 [测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
