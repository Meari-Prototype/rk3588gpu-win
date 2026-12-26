---
id: D11-OPT-DDI13
title: WDDM 1.3 接口表
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
---
# WDDM 1.3 接口表

报告 WDDM 1.3 一档的设备函数表，并按这一档建设备。

## 职责

- 负责：报告 WDDM 1.3 一档的设备函数表。接口值是 `0x000b0010`（构建号 1），由接口档开关 `RK_UMD_DDI` 的取值 `13` 决定（`UmdPolicy.h` 的 `SupportedDDIVersions`、`Adapter.cpp` 的 `GetSupportedVersions`）。版本表的完整次序见 [设备创建 › 接口版本表](../../../d3d-umd/loading/device-creation/reference.md)。
- 负责：建设备时按运行时给的接口选填充哪张设备函数表。1.3 接口的填表入口是 `DeviceFuncsWddm.cpp` 的 `FillDeviceFuncsWddm1_3`：前部调 11.1 的填表函数，尾部补 9 个新槽，两个换签名的槽由适配函数接上。
- 负责：核对接口升到这一档之后 `D3D11_FEATURE_DATA_D3D11_OPTIONS1` 的取值。驱动的能力结构 `D3DWDDM1_3DDI_D3D11_OPTIONS_DATA1` 只有 `TiledResourcesSupportFlags`，没有 `ClearViewAlsoSupportsDepthOnlyFormats` `[SDK: um/d3d10umddi.h:7372-7375]`。运行时的判据是类型 136 的回答：回答的 `& 1` 置位时（上报了 Tier 1）`ClearViewAlsoSupportsDepthOnlyFormats` 为 1，`& 6` 不为 0 时（Tier 2 以上）`MinMaxFiltering` 为 1，不是按接口版本决定。类型 136 在平铺档上报 Tier 1（接口不低于 1.3、功能等级 11_0 及以上、不是软件屏），运行时据此把 `TiledResourcesTier` 与 `ClearViewAlsoSupportsDepthOnlyFormats` 填 1、`MinMaxFiltering` 仍为 0；实测见 [测试](testing.md)。探针 `fl11probe` 的 `clearview` 一项会比较深度矩形，驱动一侧已按 `viewType` 3 清深度。
- 不负责：WDDM 2.0 及更高一档的表，归 [WDDM 2.x 接口表](../ddi-2-x/README.md)（`D11-OPT-DDI2X`）。
- 依赖：`D3D-LOAD-D111`（D3D11.1 接口）。函数表的填报与接口版本协商按它已有的做法扩展。

## 怎么接

- 表结构：1.3 表在 11.1 表之后追加 9 项（平铺资源 7 项、标记入口 2 项），前 155 项同名同序同偏移；`pfnCheckMultisampleQualityLevels` 与 `pfnRelocateDeviceFuncs` 换签名。填表顺序、桩的策略与 `static_assert` 见 [设计](design.md)。
- 9 个新槽里 7 个平铺入口都已接上平铺实现（含各自的拒绝路径）；两个标记入口（`pfnSetMarker`、`pfnSetMarkerMode`）是不做事的空实现。入口清单与日志行样见 [接口](reference.md)。
- 建设备只在本适配器的 D3D11.1 接口开关开着、`RK_UMD_DDI` 的上限不低于 13 时收 1.3 接口；接口开关不设时报告与函数表都与起点逐行相同。
- DXGI 基础函数表在这一档给 1.3 版（`pfnPresent1`、`pfnCheckPresentDurationSupport`），判法见 `UmdPolicy.h` 的 `DxgiTableFor`。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp` | 1.3 表的填表、两个换签名入口的适配、9 个新槽（7 项平铺实现、2 个标记空实现） |
| `src/gallium/frontends/d3d10umd/Device.cpp` | `CreateDevice` 的接口分派与选表、1.3 接口行的日志 |
| `src/gallium/frontends/d3d10umd/Device.h` | 两个填表入口与 `CheckMultisampleQualityLevels` 的声明 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 接口值常量（`DDI_INTERFACE_WDDM1_3`、`DDI_INTERFACE_WDDM2_0`）、`DdiLimit` 与版本表 |
| `src/gallium/frontends/d3d10umd/DxgiFns.cpp` | DXGI 表的判法与 WDK 宏同判的 `static_assert` |

## 测试

单测、探针与已知限制见 [测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
