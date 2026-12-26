---
id: D11-PIPE-INDIR
title: 间接绘制
paths:
  - mesa:src/gallium/frontends/d3d10umd/Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/IndirectDrawPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/IndirectDrawPolicy_test.cpp
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_index_range.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavCounterPolicy.h
---
# 间接绘制

两种间接绘制；参数缓冲原样交给驱动读。

## 职责

- 负责：两种间接绘制，绘制参数放在缓冲里。
- 负责：带索引时选一块索引缓冲交给驱动：没绑索引缓冲时用全零索引缓冲，IA 字节偏移非 0 时在 GPU 上拷出偏移之后的一段（见 [design.md](design.md) 的 D11-PIPE-INDIR-INDEX）。
- 依赖：panfrost 驱动的几何链与细分链按 GPU 上的参数处理几何着色器、细分与顶点阶段写外部内存的间接绘制。

## 现状

两个入口（`DrawInstancedIndirect`、`DrawIndexedInstancedIndirect`，`Draw.cpp`）是真实现。判定通过后，参数缓冲与偏移原样交给 gallium 的间接绘制（`pipe_draw_indirect_info`），前端不读参数，也不按几何着色器、流输出、补丁拓扑等绑定状态分流。参数由驱动读：panfrost v10+ 在 GPU 上读，仍不能在 GPU 上读的形态在 `draw_vbo` 开头退到 `util_draw_indirect`；软件屏在 `draw_vbo` 里调 `util_draw_indirect`。运行时写的两个参数结构与 gallium 的排布逐字段相同，不用改排布。

带索引的绘制没绑索引缓冲时按全零索引处理（功能规范第 8.19 节：越界的索引读返回 0）：间接绘制交一块 4 KiB 的全零缓冲，直接绘制按 `IndexCount` 分配（64 位计算，上限 128 MiB）。`IaSetIndexBuffer` 解绑时同时清零 IA 字节偏移。

整次不画并写原因（限频，void 入口返回不了错误）的情形：偏移不是 4 的倍数；从偏移起放不下参数结构（非索引 16 字节、索引 20 字节）；参数句柄不是缓冲资源；补丁状态不对；前端要建的索引缓冲创建失败。判定抽成 `IndirectDrawPolicy.h`，PC 单测 `d3d10umd_indir_draw` 逐值输入偏移、缓冲大小、索引个数与 IA 字节偏移。

原理、结构对照表与设计选择见 [design.md](design.md)；接口、判定与日志行见 [reference.md](reference.md)；测试与验证记录见 [testing.md](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
