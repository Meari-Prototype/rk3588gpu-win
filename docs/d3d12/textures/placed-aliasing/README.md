---
id: D12-TEX-ALIAS
title: 放置与别名
paths:
  - mesa:src/panfrost/d3d12/d3d12_resource_rules.h
  - mesa:src/panfrost/d3d12/d3d12_layout_rules.h
  - mesa:src/panfrost/d3d12/d3d12_texture.c
  - mesa:src/panfrost/d3d12/d3d12_caps_options.c
---
# 放置与别名

堆层级 2 混放、别名资源与放置纹理的 AFBC 选择。

## 职责

- 负责：资源按类别放到 D3D12 堆上。缓冲要 `BUFFERS`，不带渲染目标与深度模板标志的纹理要 `NON_RT_DS_TEXTURES`，带这两个标志之一的纹理要 `RT_DS_TEXTURES`；三类的位可以同在一个堆里（[design.md](design.md) 的"放置的类别判定"）。
- 负责：设备能力的 1006 报 `ResourceHeapTier=2`，同一个堆能混放缓冲与两类纹理（[design.md](design.md) 的"堆层级 2"）。
- 负责：两张放置纹理落在同一偏移、放置纹理与缓冲重叠时仍然建出；D3D12 把别名资源的使用次序交给应用（[design.md](design.md) 的"别名"）。
- 负责：不带 RT 与 DS 的放置纹理不用 AFBC，提交纹理与带 RT 或 DS 的放置纹理按 PanVK 的选择（可以是 AFBC）；各子资源的 AFBC 头部区间经 `d3d12_texture_afbc_header_range` 读取（[design.md](design.md) 的"放置纹理的 AFBC 选择"与"AFBC 头部区间的只读查询"）。
- 不负责：分配信息的大小与对齐、各子资源的布局，归[纹理布局](../layouts/README.md)（`D12-TEX-LAYT`）。
- 不负责：纹理对象的建立、销毁与五个资源查询，归[纹理资源](../texture-resources/README.md)（`D12-TEX-TRES`）。
- 不负责：堆描述的校验、堆的分配与内存对象，归[堆](../../memory/heaps/README.md)（`D12-MEM-HEAP`）。
- 不负责：资源状态转换与别名屏障，归渲染目标与渲染通道（`D12-RT`）的屏障模块。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。类别判定与放置校验是一组纯函数，在头文件里（header-only，`static inline`）；缓冲与纹理的放置入口共用同一组。AFBC 头部区间的查询在纹理对象模块里。

| 文件 | 内容 |
|---|---|
| `d3d12_resource_rules.h` | `d3d12_resource_placement_category`（资源归哪一类堆）、`d3d12_resource_heap_allows_category`（某一位的堆放不放这一类）与 `d3d12_resource_placement_valid`（偏移、分配大小与类别的放置校验） |
| `d3d12_layout_rules.h` | `d3d12_layout_rules_layout_mask` 与 `d3d12_layout_rules_alloc_masks`（放置纹理的 AFBC 选择与要查询的掩码组） |
| `d3d12_texture.c` | 放置纹理入口的类别判定经同一组纯函数（`d3d12_texture_heap_allows`）；`d3d12_texture_afbc_header_range` 回答一个子资源的头部区间 |
| mesa 的 `src/panfrost/d3d12/d3d12_caps_options.c` | 1006 的 `ResourceHeapTier=2` 与摘要串 |
| `tests/d3d12_resource_rules_test.c` | 三个类别位的八种组合对四类资源的判定（`D12-MEM-BUF (rules)`） |
| `tests/d3d12_texture_test.c` | 四种组合的布局类别与大小、两个偏移相同的纹理、纹理与缓冲重叠、AFBC 头部区间（`D12-TEX-TRES (object)`） |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-TEX-ALIAS` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：堆层级 2、放置的类别判定、放置校验、别名、放置纹理的 AFBC 选择与设计选择。
- [reference.md](reference.md)：类别判定与头部区间查询的接口、常量与日志。
- [testing.md](testing.md)：电脑上的检查、真实输入与开发板上的检查。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[内存与缓冲资源](../../memory/README.md)（`D12-MEM`）
被依赖：[呈现与 DXGI](../../present/README.md)（`D12-PRES`）、[渲染目标与渲染通道](../../render-targets/README.md)（`D12-RT`）
<!-- docs-tree:deps:end -->
