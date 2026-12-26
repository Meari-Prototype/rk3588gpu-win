---
id: D12-TEX-FMT
title: 格式表与格式能力
paths:
  - mesa:src/panfrost/d3d12/d3d12_format_support.h
  - mesa:src/panfrost/d3d12/d3d12_format_support.c
  - mesa:src/panfrost/d3d12/d3d12_texture_area.c
  - mesa:src/panfrost/d3d12/d3d12_device_backend.h
---
# 格式表与格式能力

DXGI 格式到 pipe 格式、建资源用的格式与格式族，以及格式支持位与多重采样质量两个设备核心表入口。

## 职责

- 负责：把 `dxgiformat.h` 里的取值换成 pipe 格式，并回答一个元素占多少字节。没有对应时返回 `PIPE_FORMAT_NONE` 与 0 字节。
- 负责：回答建资源用的 pipe 格式（无类型格式与深度格式按族内代表）、可互转格式族与资源的平面数。
- 负责：`pfnCheckFormatSupport` 把 PanVK 交回的格式特性换算成 D3D12 的格式支持位。
- 负责：`pfnCheckMultisampleQualityLevels` 按采样数在格式族内取交集，回答质量档数。
- 负责：`NOT_SUPPORTED` 只给头文件允许的格式；只作采样视图的深度视图不报渲染目标与多重采样位；可读写资源的两位照 Mali 的图像格式规则。
- 负责：`DISPLAY` 位只报翻页模型交换链的六种缓冲格式（四个格式与两个 `_SRGB` 视图），其余格式不报；判定这一位的格式表与[可显示资源](../../present/displayable/README.md)相同。
- 负责：`MULTIPLANE_OVERLAY` 位只报 `B8G8R8A8`、`B8G8R8X8`、`R8G8B8A8` 三族的九个成员（`TYPELESS`、`UNORM` 与 `_SRGB`），只看格式、不看特性位；能不能叠由[直接翻转与多平面能力](../../present/direct-flip/README.md)按内核回答。
- 负责：把 `TILED` 位合入 `pfnCheckFormatSupport` 的回答。这一位由[保留资源与平铺布局](../../tiled/reserved/README.md)（`D12-TILE-RSVD`）按后端的稀疏格式属性判定（`d3d12_reserved.c` 的 `d3d12_reserved_format_tiled`）：平铺资源层级不为 0、且后端接受该格式作单采样稀疏驻留二维图像时报告。
- 负责：`pfnCheckMultisampleQualityLevels` 收到 `D3D12DDI_MULTISAMPLE_QUALITY_LEVEL_FLAG_TILED_RESOURCE` 时，转交保留资源模块回答（`d3d12_reserved_tiled_quality_levels`）。
- 不负责：平面视频五个位的判定，归视频模块；本模块的入口把 `d3d12_format_support_video_bits` 的结果按位或合入。
- 不负责：`OUTPUT_MERGER_LOGIC_OP`：它要求渲染目标同时是纯整数格式，本模块不按格式分类，因此不报。
- 不负责：多重采样资源的建立、采样位置与解析，归[多重采样资源](../msaa/README.md)（`D12-TEX-MSAA`）。
- 不负责：能力位怎样用于建资源与视图，归[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）与[纹理视图](../texture-views/README.md)（`D12-TEX-TVIEW`）。

换算与能力规则见 [design.md](design.md)，接口、日志行与返回值见 [reference.md](reference.md)，运行时建设备期间的查询见 [platform.md](platform.md)，测试见 [testing.md](testing.md)。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_format.h`、`d3d12_format.c` | 换算表、资源格式、格式族与平面数：`d3d12_format_to_pipe`、`d3d12_format_element_bytes`、`d3d12_format_resource_pipe`、`d3d12_format_family`、`d3d12_format_plane_count` |
| `d3d12_format_support.h`、`d3d12_format_support.c` | 两个格式入口与纯函数：位换算、单格式的多重采样答案、族内交集，以及能绑深度模板与只作采样视图两个判定 |
| `d3d12_texture_area.c` | textures 区的按区填表：把两个格式入口从桩换成实现 |
| `tests/d3d12_format_test.c` | 换算、资源格式、格式族与平面数的单测（`D12-TEX-FMT`） |
| `tests/d3d12_format_support_test.c` | 两个格式入口与纯函数的单测（`D12-TEX-FMT (support)`） |
| mesa 的 `src/panfrost/d3d12/d3d12_device_backend.h` | 设备后端表的主表 `struct d3d12_device_backend`（分节头，由 `d3d12_device.h` 在原位置包含）：本模块的 `format_features` |

`d3d12_format.c` 的五个函数不分配内存、不写日志、不加锁。`d3d12_format_support.c` 的纯函数同样不访问设备；两个入口读设备对象的后端表与架构表，经 `format_features` 一项向 PanVK 查询，只写日志。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-FMT` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：换算规则、资源格式与格式族、能力来源、格式支持位与多重采样质量的规则、设计选择。
- [reference.md](reference.md)：两个入口与纯函数的接口、位表、日志行。
- [platform.md](platform.md)：运行时在 `11_0` 等级建设备期间查询的格式与采样档，以及开发板上的回答。
- [testing.md](testing.md)：单测的用例、电脑上的检查、开发板上要看的日志行与开发板实测。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
