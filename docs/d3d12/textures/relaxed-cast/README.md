---
id: D12-TEX-CAST
title: 可转换格式列表
paths:
  - mesa:src/panfrost/vulkan/panvk_d3d12_image.c
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
  - mesa:src/panfrost/d3d12/d3d12_resource_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture_view_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_texture_panvk.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
---
# 可转换格式列表

RelaxedFormatCastingSupported 与建资源时给出的可转换格式表；AFBC 与 u-interleaved 下的允许范围。


## 职责

- 负责：核对描述自带的可转换格式表（表指针、缓冲只收 `DXGI_FORMAT_UNKNOWN`、格式认识、不是平面格式、单元或块的字节数、用途的并集），拒绝时交出下标、格式与原因。
- 负责：资源格式缺用途而表内格式有时，建图像参数带上 `EXTENDED_USAGE`，用途由视图格式满足。
- 负责：按表内格式与资源格式的 AFBC 压缩模式决定可变格式的颜色图像能否用 AFBC；模式不同或没有格式表时不用。
- 负责：回答能力 0090 的 `RelaxedFormatCastingSupported`。
- 不负责：表的格式如何换成 Vulkan 格式列表、`MUTABLE_FORMAT` 与 `BLOCK_TEXEL_VIEW_COMPATIBLE` 两位，归[图像互通](../image-interop/README.md)（`D12-TEX-INTOP`）。
- 不负责：视图本身的核对接口，即视图的 mip 级数与层数的判定入口在[纹理视图](../texture-views/README.md)（`D12-TEX-TVIEW`）的 `d3d12_texture_view_rules.h`；本模块只按可转换格式表决定压缩资源的非压缩视图成立与否，规则与理由见 [design.md](design.md)。
- 不负责：资源标志与缓冲描述的其余校验、分配信息，归[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）与[内存与缓冲资源](../../memory/buffers/README.md)（`D12-MEM-BUF`）。

规则见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。


## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。表的核对、用途掩码与建图像参数是一组纯函数（header-only，`static inline`）；PanVK 一侧的 AFBC 判定在 `src/panfrost/vulkan/panvk_d3d12_image.c` 的 `panvk_d3d12_image_afbc_view_modes_bad`，由 `panvk_d3d12_image_afbc_unusable` 与 `panvk_d3d12_image_fill_ci` 调用。x64 档在电脑上单测，开发板上由探针 `-tex` 的四项核对。

| 文件 | 内容 |
|---|---|
| `d3d12_layout_rules.h` | `d3d12_layout_rules_castable_valid`、`d3d12_layout_rules_format_usage_mask`、`d3d12_layout_rules_image_params`：表的逐项核对、用途的并集与 `EXTENDED_USAGE` |
| `d3d12_resource_rules.h` | 缓冲描述校验里的"表内只收 `DXGI_FORMAT_UNKNOWN`" |
| `d3d12_texture_view_rules.h` | `d3d12_texture_view_block_cast_range_valid`：压缩资源的非压缩视图只许一级 mip、一层 |
| `d3d12_texture.c` | 建立与分配信息两个入口调用表核对的一处 |
| `d3d12_texture_panvk.c` | 表的 Vulkan 格式列表与 `EXTENDED_USAGE` 的换位 |
| `d3d12_caps.c` | 能力 0090 的回答 |
| `tests/d3d12_layout_rules_test.c`、`tests/d3d12_resource_rules_test.c`、`tests/d3d12_texture_view_rules_test.c`、`tests/d3d12_texture_test.c`、`tests/d3d12_caps_test.c` | 表的核对、缓冲表、非压缩视图、两个入口与能力的单测 |


## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-CAST` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：表的合法范围、用途的并集与 `EXTENDED_USAGE`、压缩资源的非压缩视图、AFBC 的取舍与能力 0090。
- [reference.md](reference.md)：函数、常量、能力、原因短语与日志行。
- [testing.md](testing.md)：单测的输入与用例、开发板上探针四项的判读与验证记录。
