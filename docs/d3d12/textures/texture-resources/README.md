---
id: D12-TEX-TRES
title: 纹理资源
paths:
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_texture.h
  - mesa:src/panfrost/d3d12/d3d12_resource_rules.h
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
---
# 纹理资源

各维纹理与数组的资源与放置对齐；超大资源按单资源上限拒绝；提交与放置纹理的建立、销毁与五个资源查询。

## 职责

- 负责：纹理描述的校验：维度上限、完整链、布局、标志与虚拟地址（[design.md](design.md) 的"校验"）。
- 负责：子资源个数与最细一级 mip 的字节数。
- 负责：图像大小的 32 位字段核对。
- 负责：提交与放置纹理的建立与销毁：按 PanVK 选出的布局把图像绑在堆的内存对象上，记录资源格式、平面数、布局类别与采样样式（[design.md](design.md) 的"纹理对象"）。
- 负责：五个资源查询的纹理分支：分配信息（描述版与已建资源版）、子资源信息、虚拟地址回 0、分配句柄取所在堆（[design.md](design.md) 的"五个资源查询"）。
- 负责：分配信息的大小与对齐：按[纹理布局](../layouts/README.md)（`D12-TEX-LAYT`）的规则合成，覆盖之后任何放置方式下 PanVK 交回的大小。
- 不负责：多重采样质量、格式能力，归[格式](../formats/README.md)（`D12-TEX-FMT`）。
- 不负责：放置与别名、CPU 访问、纹理视图、采样器，归本中模块的其余小模块。
- 不负责：纹理在 GPU 上的读写、拷贝与状态转换，归着色器的纹理降低与纹理拷贝、屏障等模块。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_texture.c`、`d3d12_texture.h` | 纹理对象、提交与放置纹理的建立与销毁、五个资源查询的纹理分支 |
| `d3d12_resource_rules.h`、`d3d12_layout_rules.h` | 描述校验、分配信息与放置偏移 |
| `tests/d3d12_texture_test.c` | 单测（`D12-TEX-TRES (object)`） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-TRES` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
