---
id: VK-RAST-SLOC
title: 采样位置
paths:
  - mesa:src/panfrost/vulkan/panvk_sample_locations.h
  - mesa:src/panfrost/vulkan/panvk_sample_locations.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c
  - mesa:src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c
  - mesa:src/panfrost/vulkan/panvk_vX_physical_device.c
  - mesa:src/panfrost/vulkan/meson.build
  - mesa:src/panfrost/vulkan/tests/meson.build
  - mesa:src/panfrost/vulkan/tests/panvk_sample_locations_test.c
state: 不实施
---
# 采样位置

上级：[光栅化补齐](../README.md)。

Mali 的帧缓冲描述符里有一个采样位置表地址（`Sample Locations`，64 位）。硬件按采样号从这张表取点，片元着色器的 `gl_SamplePosition` 也读同一张表。PanVK 原来把这个地址固定指向设备建时上传的六张固定表之一。应用给出自定义采样位置（`VK_EXT_sample_locations`）时，本模块按应用的坐标生成一张表写进命令缓冲内存，把地址换过去。硬件是否真的按这张表光栅化没有确认，因此扩展缺省不报。只有 `RK_VK_SAMPLE_LOCATIONS=1` 且 `RK_VK_GS` 非 0 时，才在 v10 上报名（`panvk_sample_locations.c` 的 `panvk_has_sample_locations`）。

代码约 200 行，不划分微模块。

## 职责

- 负责：把 `VkSampleLocationsInfoEXT` 的坐标换算成硬件的 8:8 定点，生成整张表。
- 负责：渲染通道第一次建帧缓冲描述符时，把表写进命令缓冲内存并把帧缓冲参数的指针指过去。
- 负责：应用的状态不合硬件表格式时，沿用固定表并写一行限次日志，写清原因与取值。
- 负责：`VK_EXT_sample_locations` 的开关、扩展位、五项属性与网格上限查询。
- 不负责：采样数本身与多重采样的渲染通道，归 Vulkan 驱动的渲染通道与帧缓冲部分。
- 不负责：多视口与逐视口裁剪框，归[多视口与裁剪数组](../viewports/README.md)（`VK-RAST-VPORT`）。
- 不负责：裁剪与剔除距离，归[裁剪与剔除距离](../clip-cull/README.md)（`VK-RAST-CLIP`）。

## 代码位置

路径相对 mesa 源码树 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/panfrost/vulkan/panvk_sample_locations.h` | 表格式常量、8:8 换算、整表生成、开关的纯函数 |
| `src/panfrost/vulkan/panvk_sample_locations.c` | 读两个环境变量并写日志、总开关、网格上限查询 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c` | 生成表并填指针（`get_fb_descs`）；三种沿用固定表的原因与限次日志 |
| `src/panfrost/vulkan/csf/panvk_vX_cmd_buffer.c` | 两个动态命令的入口，转发到 `src/vulkan/runtime` 的同名实现 |
| `src/panfrost/vulkan/panvk_vX_physical_device.c` | 扩展位、五项属性 |
| `src/panfrost/vulkan/meson.build` | 新文件的登记 |
| `src/panfrost/vulkan/tests/meson.build` | 离线单测的登记 |
| `src/panfrost/vulkan/tests/panvk_sample_locations_test.c` | 离线单测 |

离线单测由 `src/panfrost/vulkan/tests/meson.build` 注册为 `panvk_sample_locations`，只在 x86_64 主机、开了单测时编。

## 限制

- 硬件是否按这张表光栅化未确认。确认前扩展缺省不报；开发板上按"覆盖是否随表变化"判，见 [testing.md](testing.md)。
- 一个渲染通道实例内只有一张表。规范在 `variableSampleLocations` 为假时允许在子通道之间改表（`VkRenderPassSampleLocationsBeginInfoEXT` 的 `pPostSubpassSampleLocations`），本驱动没有实现这一路。
- 采样位置网格只支持 1×1。网格更大的应用按固定表画，日志写 `the sample location grid is larger than 1x1`。
- 每像素最多 32 个采样点，采样数只支持 1、4、8、16。v10 的采样模式表里没有 2 倍（`src/panfrost/lib/pan_desc.h`）。
- 采样位置的状态有两条来源：管线状态的 `VkPipelineSampleLocationsStateCreateInfoEXT`，和两个动态命令 `vkCmdSetSampleLocationsEXT`、`vkCmdSetSampleLocationsEnableEXT`。两个命令转发到 `src/vulkan/runtime` 的公共实现，写的就是 `get_fb_descs` 读的那两项状态（`src/vulkan/runtime/vk_graphics_state.c`）。`vkgeom -raster` 的用例走管线状态，动态这条路径没有用例。
- 表按应用的坐标原样换算，不做"是否落在像素内"的检查。坐标范围外的值由换算夹住。
- 采样位置只影响多重采样的颜色与深度取值。硬件按固定表取点时，斜边附近的像素覆盖数对不上，用例判不通过。

做法、表格式与设计选择见 [design.md](design.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../commands/README.md)（`VK-CMD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `panvk_sample_locations` | 换算函数与固定表的单测 | `meson test -C <构建目录> panvk_sample_locations` |
| L1 | `vkgeom -raster` | 自定义采样位置的四个用例 | `mesa\tests\out\x64\vkgeom.exe -raster -d <设备号> --validate -t 10000` |

## 本目录的文件

- 本文件：职责、代码位置与限制。
- [design.md](design.md)：表格式与换算、指针怎么填、沿用固定表的三种情形、开关与属性。
- [testing.md](testing.md)：离线单测的用例与判据，`vkgeom -raster` 里四个采样位置用例的画法、判据与验证记录。

## 术语

| 术语 | 定义 |
|---|---|
| 采样位置表 | 帧缓冲描述符指向的 256 字节表，每项是两个 8:8 定点坐标 |
| 8:8 定点 | 整数部分 8 位、小数部分 8 位，单位 1/256 像素 |
| 固定表 | 设备建时上传的六张标准采样位置表，按采样数选一 |
| 网格 | `VkSampleLocationsInfoEXT` 的 `sampleLocationGridSize`，本驱动只支持 1×1 |
