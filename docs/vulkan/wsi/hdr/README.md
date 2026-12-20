---
id: VK-WSI-HDR
title: HDR 与 10 位交换链
paths:
  - mesa:src/vulkan/wsi/wsi_common_win32_color.h
  - mesa:src/vulkan/wsi/wsi_common_win32.cpp
  - mesa:src/vulkan/wsi/wsi_common.c
  - mesa:src/panfrost/vulkan/panvk_instance.c
  - mesa:src/panfrost/vulkan/tests/wsi_win32_color_test.c
---
# HDR 与 10 位交换链

本模块按显示器的 HDR 状态报告交换链的格式与色彩空间，并把色彩空间与 HDR 元数据交给 DXGI：SDR 的 8 位格式始终报告，10 位 SDR 与两种 HDR 格式只在硬件呈现路线上可用。

窗口所在的显示器打开 HDR 时，表面格式表增加 HDR10（`A2B10G10R10_UNORM_PACK32` 配 `HDR10_ST2084_EXT`）与 scRGB（`R16G16B16A16_SFLOAT` 配 `EXTENDED_SRGB_LINEAR_EXT`）两行。建链时按表里的行设置 DXGI 色彩空间，每帧呈现之前把 `VkHdrMetadataEXT` 换算成 DXGI 的 HDR10 元数据交出去。软件路线按 32 位 8 位通道的 DIB 逐行拷贝，因此 10 位与 FP16 的格式在它上面建链失败。

## 职责

- 负责：表面格式表五行与过滤条件（硬件路线、实例的 `VK_EXT_swapchain_colorspace`、显示器 HDR 状态）。
- 负责：判断窗口所在的显示器是否打开 HDR，判不出时按 SDR 处理并写出原因。
- 负责：按格式表的行设置合成交换链与窗口交换链的 DXGI 色彩空间。
- 负责：`vkSetHdrMetadataEXT` 的元数据换算与向 DXGI 的转交。
- 负责：软件路线拒绝 10 位与 FP16 格式，写出格式、色彩空间、选路原因与会话号；硬件路线失败后不再退回时写失败的那一步与返回码。
- 不负责：交换链图像的共享纹理与行距，归[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）；本模块只决定纹理的 DXGI 格式。
- 不负责：显示器自身的 HDR 设置与 HDR10 上屏，归[显示输出](../../../display/README.md)（`DSP`）。
- 不负责：`vkSetHdrMetadataEXT` 的入口与参数校验，归 mesa 公共层（见 [design.md](design.md)）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 格式表与过滤 | `VK-WSI-HDR-TABLE` | 五行的取值与三个条件位、按条件过滤、按格式与色彩空间查行、软件路线可用的行 | `wsi_common_win32_color.h` 的 `wsi_win32_color_table`、`wsi_win32_color_filter`、`wsi_win32_color_find`、`wsi_win32_color_sw_ok` |
| 显示器选择与 HDR 状态 | `VK-WSI-HDR-OUT` | 枚举 DXGI 输出、按交叠面积选显示器、读 `IDXGIOutput6::GetDesc1` | 同文件的 `wsi_win32_rect_intersection`、`wsi_win32_color_pick_output`、`wsi_win32_color_output_is_hdr`；`wsi_common_win32.cpp` 的 `wsi_win32_output_is_hdr`、`wsi_win32_color_factory_get` |
| 色彩空间与元数据 | `VK-WSI-HDR-SET` | 建链时设置色彩空间、元数据换算与转交 | 同文件的 `wsi_win32_color_needs_set`、`wsi_win32_color_metadata_ok`、`wsi_win32_hdr10_metadata`；`wsi_common_win32.cpp` 的 `wsi_win32_set_hdr_metadata`、`wsi_win32_apply_hdr_metadata` |
| 日志与原因计数 | `VK-WSI-HDR-LOG` | 显示器判不出的九种原因、判为 SDR 时的显示器与读数（按取值去重）、建链被拒的三种情形、色彩空间支持位、元数据未转交的两类原因 | `wsi_common_win32_color.h` 的 `wsi_win32_output_key_make`、`wsi_win32_output_note_should_log`；`wsi_common_win32.cpp` 的 `wsi_win32_log_hdr_note`、`wsi_win32_log_hdr_on`、`wsi_win32_log_hdr_off`、`wsi_win32_log_color_unknown`、`wsi_win32_log_color_hw_failed`、`wsi_win32_log_color_sw_reject`、`wsi_win32_log_colorspace_support`、`wsi_win32_log_hdr_metadata_row`、`wsi_win32_log_hdr_metadata_fail` |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 源码 `src/vulkan/wsi/wsi_common_win32_color.h` | 格式表、过滤、查行、软件路线可用的行、矩形交叠与选屏、HDR10 元数据换算。纯函数，不引 Windows 头，C 与 C++ 都能包含 |
| mesa 源码 `src/vulkan/wsi/wsi_common_win32.cpp` | 格式查询、显示器 HDR 状态、建链时查表与设置色彩空间、元数据转交、拒绝非 8 位格式的日志 |
| mesa 源码 `src/vulkan/wsi/wsi_common.c` | `wsi_SetHdrMetadataEXT` 给每条链传自己那一份 `pMetadata[i]` |
| mesa 源码 `src/panfrost/vulkan/panvk_instance.c` | 实例扩展 `.KHR_get_surface_capabilities2` 与 `.EXT_swapchain_colorspace` |
| mesa 源码 `src/panfrost/vulkan/tests/wsi_win32_color_test.c` | 主机单测，见 [testing.md](testing.md) |

## 边界

- 格式表只管 Win32 后端的 Vulkan 驱动。dozen 的 D3D12 路线（驱动注册了 `get_d3d12_command_queue`）不查这张表，格式仍是 `B8G8R8A8_UNORM`。
- `A2R10G10B10` 一类没有对应 DXGI 格式的 10 位排列不报告。
- 显示器不支持 HDR 时应用仍能建 SDR 的 10 位链；报告哪几行只看显示器当时的状态。
- 元数据的值只转交，不改变画面：DXGI 文档写明不保证元数据送到显示器，判据只看返回值。
- 支持位（`CheckColorSpaceSupport`）只写日志，不作建链成败的依据。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `wsi_win32_color`、`wsi_win32_route`、`wsi_win32_present`、`wsi_win32_copy_wait` | 格式表、选路与呈现的单测 | `meson test -C <构建目录> wsi_win32_color wsi_win32_route wsi_win32_present wsi_win32_copy_wait -v` |
| L3 | `VK-WSI-HDR:stutter` | 开发板切片（HDR 内容与切换） | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-WSI-HDR:stutter` |

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：格式表、显示器选择、色彩空间与元数据的原理与设计选择。
- [reference.md](reference.md)：格式与色彩空间的取值、DXGI 常量、日志行与原因表。
- [testing.md](testing.md)：主机单测、可见画面、开发板判据与验证记录。
- [troubleshooting.md](troubleshooting.md)：HDR 打开后格式表没有 HDR10 与 scRGB 时的判读。
