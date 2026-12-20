---
id: D12-TEX-TCPU
title: CPU 访问纹理
paths:
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_caps.c
---
# CPU 访问纹理

CPU 可见堆上的线性纹理、行主序描述的行距与片距、子资源信息的线性回答，以及设备能力 1000 与 1003 的回答。

## 职责

- 负责：`CPUPageProperty` 不是 `NOT_AVAILABLE` 的堆上的纹理只允许线性布局，建立时按线性建（[design.md](design.md) 的"CPU 可见堆上的纹理"）。
- 负责：行主序描述（`Layout` 为 `D3D12DDI_TL_ROW_MAJOR`）按线性建；`pRowMajorLayout` 非空时核对并交付行距与片距，建立后按图像的实际线性布局核对（[design.md](design.md) 的"行主序描述"）。
- 负责：CPU 可见堆上的深度模板纹理按不支持的布局拒绝（`E_NOTIMPL`）；分配信息照查仅线性掩码，查询失败只说明这一描述不能放进 CPU 可见堆，跳过这一掩码（[design.md](design.md) 的"CPU 可见堆上的深度模板纹理"）。
- 负责：`pfnCheckSubresourceInfo` 的线性回答——偏移、行距与片距（[reference.md](reference.md) 的"子资源信息"）。
- 负责：设备能力 1000（第一版的 12 字节与 `_0001` 的 16 字节）与 1060 的结构形式的回答（行主序位报假：内核驱动不报跨适配器纹理）；1003 报行主序的两组子能力与标志（[design.md](design.md) 的"设备能力的 1000、1003 与 1060"）。
- 不负责：布局类别掩码的其余分支（提交、放置、AFBC）、对齐与分配信息的合成，归[纹理布局](../layouts/README.md)（`D12-TEX-LAYT`）。
- 不负责：纹理对象的建立、销毁与五个资源查询的接线，归[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）。
- 不负责：`Map` 与 `Unmap` 的堆映射（归[堆](../../memory/heaps/README.md)，`D12-MEM-HEAP`）、纹理拷贝（`D12-DRAW-TCOPY`）与清除（`D12-RT-CLEAR`）。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。行主序描述的行距与片距规则是纯函数，在布局模块的头文件里（header-only，`static inline`）；拒绝与建立后的核对在纹理对象模块；四项子能力同时在能力模块回答。

| 文件 | 内容 |
|---|---|
| `d3d12_layout_rules.h` | `d3d12_layout_rules_row_major_valid`（行距与片距的校验）、`D3D12_LAYOUT_ROW_MAJOR_*`（1003 回答的四项取值）与 `d3d12_layout_rules_alloc_masks` 里不带 CPU 可见堆掩码的 DS 分支 |
| `d3d12_texture.c` | CPU 可见堆上的深度模板纹理拒绝（`E_NOTIMPL`）、行主序描述建立后的行距与片距核对、子资源信息的线性回答 |
| `d3d12_caps.c` | 1000 与 1060 的行主序位、1003 的子能力与标志、关键行的摘要 |
| `tests/d3d12_layout_rules_test.c` | 行距与片距的边界、维度与标志的拒绝、DS 描述的掩码组（`D12-TEX-LAYT (rules)`） |
| `tests/d3d12_texture_test.c` | 两种可映射堆上的线性布局、CPU 可见堆上的深度模板拒绝、行主序描述的建立与核对、DS 描述的分配信息（`D12-TEX-TRES (object)`） |
| `tests/d3d12_caps_test.c` | 1000、1003、1060 的各版大小与取值，1003 的开发板实测 `DataSize=20` 与推定的 `pInfo`（`D12-LOAD-CAPS`） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-TCPU` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：CPU 可见堆、行主序描述、深度模板的拒绝、能力回答与设计选择。
- [reference.md](reference.md)：纯函数、常量、子资源信息与日志行。
- [platform.md](platform.md)：运行时对 CPU 读写纹理的规则、开发板实测的 1003 查询（`DataSize=20`）。
- [testing.md](testing.md)：电脑上的检查、真实输入与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
