---
id: GL-ZINK-XLAT
title: zink 转换
paths:
  - mesa/build.ps1
  - mesa/package.ps1
---
# zink 转换

把 OpenGL 调用转换成 Vulkan 调用，由本项目的 Vulkan 驱动执行。

## 职责

- 负责：OpenGL 调用到 Vulkan 调用的转换，以及转换用到的 Vulkan 设备扩展。
- 负责：本项目的 OpenGL 构建档：meson 参数、ARM64 档的编译参数、产物与打包。
- 不负责：窗口与呈现，归 [窗口显示](../window/README.md)（`GL-ZINK-WIN`）。
- 不负责：程序怎样加载本项目的 OpenGL 库，归[OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）。
- 不负责：Vulkan 驱动的设备、显存、命令与交换链，归 [Vulkan 驱动](../../../vulkan/README.md)（`VK`）。

zink 是 mesa 的上游 Gallium 驱动，本项目没有改它的代码：`mesa/src/mesa-26.0.8`（派生仓库 `rk3588gpu-mesa`）相对基线没有 `src/gallium/drivers/zink/` 下的改动。本项目做的是单开一套 OpenGL 构建配置，并让 Vulkan 驱动提供 zink 要求的扩展。

## 代码位置

| 内容 | 位置 |
|---|---|
| zink | mesa 源码 `src/gallium/drivers/zink/`（上游代码） |
| 薄壳、WGL 前端与目标 | `src/gallium/targets/libgl-gdi/`、`src/gallium/frontends/wgl/`、`src/gallium/targets/wgl/`（上游代码） |
| OpenGL 档的构建 | `mesa/build.ps1` 的 `-Gl` 分支 |
| 打包 | `mesa/package.ps1` 的 `-WithGl` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
被依赖：[OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：转换的输入与输出、能提供的 OpenGL 版本、构建开关、产物、已知限制与设计选择。
