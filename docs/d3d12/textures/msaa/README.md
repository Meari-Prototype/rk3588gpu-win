---
id: D12-TEX-MSAA
title: 多重采样资源
paths:
  - mesa:src/panfrost/d3d12/d3d12_texture_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_texture.h
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
---
# 多重采样资源

2、4、8、16 倍多重采样纹理的采样数、质量档、采样样式与放置对齐。

## 职责

- 负责：多重采样纹理描述的校验：采样数在资源格式的采样数掩码内，只允许二维（可带数组层），mip 级数为 1。
- 负责：质量档的校验与采样样式的归类。质量档收 0、`0xFFFFFFFF` 与 `0xFFFFFFFE`，其余拒绝；纹理对象记下采样数、质量档与样式，供渲染通道设采样位置。
- 负责：多重采样纹理的放置对齐：`AlignmentRestriction` 为 64 KiB、最细一级 mip 不超过 4 MiB 时对齐 64 KiB，否则 4 MiB。规则与颜色纹理同在[纹理布局](../layouts/design.md)的"对齐与分配信息"。
- 负责：标准采样位置的说明。Mali 的采样位置是 Vulkan 与 D3D 共用的标准位置，与 D3D 标准样式逐点相同。
- 不负责：`pfnCheckMultisampleQualityLevels` 的回答（族内交集与 v10 没有 2 采样），归[格式](../formats/README.md)（`D12-TEX-FMT`）。
- 不负责：多重采样的解析、渲染目标绑定与采样位置的设置，归渲染目标与渲染通道模块。
- 不负责：布局、修饰符、大小与子资源偏移，由 PanVK 决定，见[纹理布局](../layouts/README.md)（`D12-TEX-LAYT`）与[图像互通](../image-interop/README.md)（`D12-TEX-INTOP`）。

规则见 [design.md](design.md)，接口、常量与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_texture_rules.h` | 采样数掩码位、质量档与采样样式的常量；`d3d12_texture_rules_sample_desc_valid`、`d3d12_texture_rules_sample_style` |
| `d3d12_texture.c` | `d3d12_texture_sample_desc_check`：采样数大于 1 时取资源格式的采样数掩码，再调校验；建立入口与分配信息查询各调一次 |
| `d3d12_texture.h` | 纹理对象的 `sample_count`、`sample_quality`、`sample_style` |
| `d3d12_layout_rules.h` | 多重采样的 64 KiB 与 4 MiB 对齐分支 |
| `tests/d3d12_texture_rules_test.c` | 采样数与质量档的逐值单测（`D12-TEX-TRES (rules)`） |
| `tests/d3d12_layout_rules_test.c` | 多重采样对齐的单测（`D12-TEX-LAYT (rules)`） |
| `tests/d3d12_texture_test.c` | 建立入口的采样数与质量档用例（`D12-TEX-TRES (object)`） |
| `tests/d3d12_texture_panvk_cases.c` | 假 kmod 设备上建 4 与 8 采样图像（`D12-PVK-DEV`） |

`d3d12_texture_rules.h` 的两个函数不访问设备、不写日志、不加锁；`d3d12_texture.c` 的 `d3d12_texture_sample_desc_check` 在采样数大于 1 时经后端表的 `format_features` 一项查询一次，单采样不查询。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-MSAA` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：采样数与质量档的规则、采样样式与标准采样位置的对照、对齐与设计选择。
- [reference.md](reference.md)：接口、常量与日志行。
- [testing.md](testing.md)：单测的用例、电脑上的检查与开发板上要看的日志行。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
