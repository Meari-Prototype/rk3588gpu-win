---
id: D12-X12-EBAR
title: 增强屏障
paths:
  - mesa:src/panfrost/d3d12/d3d12_cmd_ebar.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_ebar.h
  - mesa:src/panfrost/d3d12/d3d12_ebar_rules.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_area.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.c
  - mesa:src/panfrost/d3d12/d3d12_cmd_rt.h
  - mesa:src/panfrost/d3d12/d3d12_texture.h
  - mesa:src/panfrost/d3d12/d3d12_heap.h
  - mesa:src/panfrost/d3d12/d3d12_panvk_backend.h
  - mesa:src/panfrost/d3d12/d3d12_cmd_panvk.c
---
# 增强屏障

全局、纹理、缓冲与区间四类增强屏障项；布局的队列相容、拆分对与丢弃。

## 职责

- 负责：命令列表表的 `pfnBarrier`（下标 68，`_0094` 版原型）一次调用里的四类屏障项（全局、纹理、缓冲、区间）的逐项判定，同步到阶段与访问到访问的换算、拆分对的两半、纹理布局的队列相容、子资源区间，以及一次调用把全部合法项合成一条全局屏障交后端。
- 负责：纹理屏障的丢弃（`D3D12_TEXTURE_BARRIER_FLAG_DISCARD`）的判定与处理：直接列表上逐子资源记为待清零，计算与复制列表上把有 AFBC 头部的子资源的头部写零；三维纹理逐 Z 片，写零前后各录一条全阶段屏障。
- 不负责：传统屏障入口 `pfnResourceBarrier` 的四类屏障项、资源状态位到阶段与访问的换算，归[缓冲与全局屏障](../../commands/buffer-barriers/README.md)（`D12-CMD-BBAR`）。
- 不负责：纹理的子资源下标、层数与平面数、布局类别与 AFBC 头部区间的计算，归[纹理布局](../../textures/layouts/README.md)（`D12-TEX-LAYT`）与[放置与别名](../../textures/placed-aliasing/README.md)（`D12-TEX-ALIAS`）。
- 不负责：丢弃记下的待清零怎样兑现（渲染通道里的整子资源清除），归[清除与丢弃](../../render-targets/clears/README.md)（`D12-RT-CLEAR`）。
- 不负责：1006 的 `EnhancedBarriersSupported` 字段的回答，归[加载与设备的能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）；探针组的输出行归[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。
- 边界：本入口只接收运行时换算出的增强屏障。应用的传统屏障在运行时一侧换算成增强屏障，同一子资源上的布局与同步由换算结果决定；本驱动不跟踪布局，`LayoutBefore` 不与当前布局比对。

## 代码位置

mesa 的路径相对 `src/panfrost/d3d12/`。

| 文件 | 内容 |
|---|---|
| `d3d12_cmd_ebar.c`、`d3d12_cmd_ebar.h` | `pfnBarrier` 的入口：逐项判定、合成、交后端、丢弃 |
| `d3d12_ebar_rules.h` | 纯函数（header-only，`static inline`）：同步与访问的换算、布局表与队列相容、拆分计划、子资源区间 |
| `d3d12_cmd_area.c` | 命令列表表的填表（`d3d12_ddi_area_command_lists` 写入下标 68） |
| `d3d12_cmd_rt.c`、`d3d12_cmd_rt.h` | 丢弃共用的逐子资源清零助手 `d3d12_cmd_rt_discard_subresource` |
| `d3d12_texture.h` | 丢弃判定用的 AFBC 头部区间查询 `d3d12_texture_afbc_header_range` 与 Z 片查询 `d3d12_texture_afbc_header_slices` |
| `d3d12_heap.h` | 计算与复制列表写零用的整块 VkBuffer 查询 `d3d12_heap_whole_buffer` |
| `d3d12_panvk_backend.h`、`d3d12_cmd_panvk.c` | 后端表的 `cmd_barrier` 与它的 PanVK 实现 `d3d12_panvk_cmd_barrier` |
| `../vulkan/panvk_d3d12_cmd.c` | `panvk_d3d12_internal_cmd_barrier` 的定义（一条 `VkMemoryBarrier2` 交 `CmdPipelineBarrier2`） |
| `tests/d3d12_ebar_rules_test.c` | 规则头的单测（`D12-X12-EBAR (rules)`） |
| `tests/d3d12_cmd_ebar_test.c` | 入口的单测（`D12-X12-EBAR`） |

## 本目录的文件

- [design.md](design.md)：入口的判定次序、合成一条全局屏障的理由、布局表、拆分对、丢弃与设计选择。
- [reference.md](reference.md)：表项与结构、纯函数的接口、全部原因行与详细行、1006 的这一位。
- [platform.md](platform.md)：运行时把传统屏障换成增强屏障的规则、布局与队列的相容、区间与拆分、丢弃时的压缩元数据。
- [testing.md](testing.md)：两个单测的分组、探针 `-ebar` 的七项与上板时要核对的项。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）
被依赖：无
<!-- docs-tree:deps:end -->
