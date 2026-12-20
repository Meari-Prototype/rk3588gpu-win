---
id: GL-ZINK-GL4
title: OpenGL 4.x
paths:
  - mesa:src/mesa/main/version.c
  - mesa:src/mesa/state_tracker/st_extensions.c
  - mesa:src/gallium/drivers/zink/zink_screen.c
  - mesa:src/gallium/drivers/zink/zink_compiler.c
  - mesa:src/compiler/nir/nir_lower_double_ops.c
  - mesa:src/compiler/glsl/float64.glsl
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_physical_device.c
  - mesa:src/panfrost/vulkan/panvk_image.c
  - mesa/tests/glprobe/glprobe.c
  - mesa/tests/glprobe/glprobe_tess.h
  - mesa/tests/glprobe/glprobe_fp64.h
  - mesa/tests/glprobe/glprobe_gl4.h
  - mesa/tests/glprobe/glprobe_core.h
  - mesa/tests/glprobe/gen_glprobe_reqs.py
  - mesa/tests/glprobe/glprobe_reqs.h
---
# OpenGL 4.x

报告并验证 4.0～4.6：版本由 mesa 按扩展位与常量下限逐级判定，细分由 PanVK 模拟，双精度由 zink 换成软件实现。

## 职责

- 负责：OpenGL 库报告的版本怎样从 Vulkan 的特性与限值换算而来。
- 负责：4.0 与 4.1 各自依赖哪几项能力，缺口怎样放开。
- 负责：用探针 `glprobe` 在电脑与开发板上验证版本、细分、双精度与各级代表功能。
- 不负责：OpenGL 调用到 Vulkan 调用的转换与构建档，归 [zink 转换](../translation/README.md)（`GL-ZINK-XLAT`）。
- 不负责：窗口画面的呈现，归[窗口显示](../window/README.md)（`GL-ZINK-WIN`）。
- 不负责：细分链在计算着色器上怎样执行，归[细分模拟](../../../vulkan/gs-tess-so/tessellation/README.md)（`VK-GTS-TESS`）。
- 不负责：软件双精度函数本身的实现，归 mesa 的 `src/compiler/glsl/float64.glsl`。

## 版本与能力

| 项 | 内容 | 详见 |
|---|---|---|
| 报告的版本 | `compute_version` 把 4.0～4.6 每级写成一组条件的"且"，报告满足的最高一级 | [design.md](design.md#版本怎样得出) |
| 3.2 与 3.3 | 几何着色器由 PanVK 用计算着色器模拟，zink 因此报告几何着色器的能力 | [design.md](design.md#4.0%20由什么满足) |
| 4.0 | 细分由 PanVK 模拟；双精度由 zink 换成软件实现 | [design.md](design.md#4.0%20由什么满足) |
| 4.1 | 常量下限中四项是图像上限：最大纹理与渲染缓冲 16384、立方体 15 级、三维 12 级；数组 2048 层已满足 | [design.md](design.md#4.1%20的图像上限) |
| 版本要求表 | 由脚本从 mesa 的 `version.c` 与 `extensions_table.h` 生成，不手写 | [reference.md](reference.md#版本要求表的生成) |

## 代码位置

| 内容 | 位置 |
|---|---|
| 版本判定 | mesa 源码 `src/mesa/main/version.c` 的 `compute_version`（上游代码） |
| 扩展位与常量的换算 | mesa 源码 `src/mesa/state_tracker/st_extensions.c` 的 `st_init_limits`（上游代码） |
| zink 的能力换算 | `src/gallium/drivers/zink/zink_screen.c` 的 `zink_init_shader_caps` 与屏初始化（上游代码） |
| 双精度的降低 | `src/gallium/drivers/zink/zink_compiler.c`；`src/compiler/nir/nir_lower_double_ops.c`（上游代码） |
| 软件双精度函数 | `src/compiler/glsl/float64.glsl`（上游代码） |
| PanVK 的图像上限 | `src/panfrost/vulkan/panvk_vX_physical_device.c` 的设备属性；`panvk_physical_device.c` 的 `get_image_format_properties` |
| 建图像时的大小限制 | `src/panfrost/vulkan/panvk_image.c` |
| 探针 | `mesa/tests/glprobe/glprobe.c`、`glprobe_tess.h`、`glprobe_fp64.h`、`glprobe_gl4.h`、`glprobe_core.h` |
| 版本要求表的生成器 | `mesa/tests/glprobe/gen_glprobe_reqs.py` 与生成文件 `glprobe_reqs.h` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
被依赖：[OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）
<!-- docs-tree:deps:end -->

## 依赖的原因

- 依赖 [Vulkan 驱动](../../../vulkan/README.md)（`VK`）：版本所需的扩展位与限值都由 Vulkan 驱动报告；细分与几何着色器由它模拟，双精度是否降低由它报的 `shaderFloat64` 决定。
- 依赖 [Mali 编译器](../../../umd-common/shader-compiler/compiler/README.md)（`UMC-CC-COMP`）：软件双精度的函数随着色器一起编成 Mali 指令。
- 被 [OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）依赖：加载方式决定进程里用哪一份 OpenGL 库，版本由这份库报告。

## 本目录的文件

- [design.md](design.md)：版本怎样得出，4.0 与 4.1 的依赖，双精度的实现与判法，设计选择。
- [reference.md](reference.md)：`glprobe -caps` 的输出行与版本要求表的生成器。
- [testing.md](testing.md)：四个子命令的判定、开发板上的步骤与验证记录。
- [troubleshooting.md](troubleshooting.md)：`-gl4` 子测试失败时的现象、原因与处理。
