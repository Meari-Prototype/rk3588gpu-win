---
id: D12-TEX-SAMP
title: 采样器
paths:
  - mesa:src/panfrost/d3d12/d3d12_sampler_rules.h
  - mesa:src/panfrost/d3d12/d3d12_vX_sampler.c
  - mesa:src/panfrost/d3d12/d3d12_sampler.c
  - mesa:src/panfrost/d3d12/d3d12_arch.h
  - mesa:src/panfrost/d3d12/d3d12_vX_arch.c
  - mesa:src/panfrost/d3d12/d3d12_descriptor_area.c
---
# 采样器

过滤、比较、最小最大、各向异性、边框色与静态采样器。

## 职责

- 负责：把 `D3D12DDI_SAMPLER_DESC_0096` 与 `D3D12DDI_STATIC_SAMPLER_0100` 换成采样器参数，表外取值换成缺省值。
- 负责：把参数编成三个架构的 32 字节硬件描述，并由 `pfnCreateSampler` 写进采样器堆的记录；静态采样器由编码函数写成 32 字节。
- 不负责：边框色能力回答、描述符堆与根签名的建立。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_sampler_rules.h` | 本模块的规则：`D3D12DDI_SAMPLER_DESC_0096` 与 `D3D12DDI_STATIC_SAMPLER_0100` 换成采样器参数（表外取值换成缺省值） |
| mesa 的 `src/panfrost/d3d12/d3d12_vX_sampler.c` | 本模块的编码：采样器参数换成各架构的 32 字节硬件描述（`pack_sampler`），按 `PAN_ARCH` 各编一份 |
| mesa 的 `src/panfrost/d3d12/d3d12_sampler.c`、`.h` | 本模块的入口：`pfnCreateSampler` 把编码结果写进采样器堆的记录；静态采样器描述编成 32 字节的 `d3d12_static_sampler_encode` |
| mesa 的 `src/panfrost/d3d12/d3d12_arch.h`、`d3d12_vX_arch.c` | 按架构的函数表：`pack_sampler` 一项 |
| mesa 的 `src/panfrost/d3d12/d3d12_descriptor_area.c` | descriptors 区的按区填表：装上 `pfnCreateSampler` |

- 表中路径相对 mesa 源码树的根目录。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-SAMP` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：规则——两张描述的字段、过滤的位域与 40 个取值、寻址、比较、各向异性、LOD 偏置与最小最大 LOD、标志、边框色与表外取值；编码——三个架构相同的字段布局、寻址表、比较函数翻转、定点与符号、与 PanVK 的关系、默认值；入口——写在记录里的字节、空描述与失败；设计选择。
- [reference.md](reference.md)：`pfnCreateSampler` 的接口与目的堆、记录的 64 字节布局、着色器可见堆的 GPU 一侧、静态采样器编码的接口与归属、日志行与失败次序。
- [testing.md](testing.md)：电脑上的检查——两种堆的记录写入、描述符拷贝、表外取值与失败、静态采样器边框色的用例，取值来源与自测命令。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
