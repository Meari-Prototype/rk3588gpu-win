---
id: D11-F111-UAVS
title: 各阶段的可读写资源
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/Uav.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavBindPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavBindPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/gallium/drivers/panfrost/pan_shader.c
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/drivers/panfrost/pan_sidefx.h
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
---
# 各阶段的可读写资源

输出合并侧绑定的可读写资源在 11_1 设备上对顶点、外壳、域、几何与像素五个阶段可见。

## 职责

- 负责：11_1 与 12_x 设备上，输出合并侧绑定的一批可读写资源与计数槽同时绑给顶点、外壳、域、几何与像素五个阶段；10_x 与 11_0 设备仍只绑像素阶段。
- 负责：六个阶段的着色器翻译放行可读写资源：声明、读取、写入、原子与追加/消耗计数器都按像素阶段的同一套规则翻译。
- 负责：panfrost 在几何着色器模拟开着时对顶点、几何、外壳与域阶段报 64 个图像槽与 32 个着色器缓冲槽，关着时为 0；顶点与域着色器的着色器对象记下有没有写外部内存的指令，供绘制选路使用。
- 负责：细分接几何着色器时细分链只执行一遍（GPU 上接链），外壳与域的写各执行一次；写内存的域走细分链之后的几何链，域的软件变体作第一步。
- 不负责：槽位约定、计数器映射表与视图对象，归[可读写资源](../../uav/README.md)（`D11-UAV`）的绑定、计数器与视图对象。
- 不负责：顶点或域着色器写外部内存时改走几何链的选路，归[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）与[细分接几何着色器](../../tessellation/tess-gs-so/README.md)。

## 阶段与槽数

| 设备等级 | 绑给哪些阶段 | 每阶段的槽数 |
|---|---|---|
| 11_1、12_0、12_1 | 顶点、几何、像素、外壳、域 | 64 |
| 11_0 | 像素 | 8 |
| 10_x、9_x 与表外值 | 像素（这些等级没有可读写资源，绑定入口走不到） | 8 |

- 槽数与[可读写资源的绑定](../../uav/binding/README.md)的"槽位上限与拒绝"一致：11_0 的 8 个取自 `D3D11_PS_CS_UAV_REGISTER_COUNT`，11_1 的 64 个取自 `D3D11_1_UAV_SLOT_COUNT` `[SDK: um/d3d11.h:842、:1054]`。
- 阶段与槽数由纯函数 `OutputMergerUavStages` 给出，按 3D 管线等级的枚举值逐个判断，不按接口家族推，也不比较数值大小（9_x 的枚举值比 11_0 大）。
- 12_x 本驱动不报，按 11_1 处理，将来接上时不用改。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_uav.c` | `uav_stage_has_images`：放行顶点、几何、外壳、域、像素与计算六个阶段 |
| 同目录 `Uav.cpp` | `UavBindOutputMerger`：按阶段各绑一次图像槽与计数槽；`UavBoundShaderForStage` 按阶段取当前着色器（外壳取 `bound_hs`、域取 `bound_ds`） |
| 同目录 `UavBindPolicy.h` | `OutputMergerUavStages`：等级到阶段集合与每阶段槽数 |
| 同目录 `UavBindPolicy_test.cpp` | 第 8 组判据：等级 0～8 与表外的 9 逐值的阶段与槽数 |
| 同目录 `ShaderSM5_test.c` | 外壳与域阶段读 UAV 的翻译结果 |
| `mesa/src/mesa-26.0.8/src/gallium/drivers/panfrost/pan_screen.c` | `panfrost_init_shader_caps`：几何着色器模拟开着时顶点、几何、外壳与域阶段报 64 个图像槽、32 个着色器缓冲槽，关着时为 0 |
| 同目录 `pan_shader.c` | `panfrost_nir_writes_external_memory`：按指令扫描写外部内存；`panfrost_alloc_shader` 把结果记到着色器对象 |
| 同目录 `pan_context.h` | `panfrost_uncompiled_shader::writes_external_memory` |
| 同目录 `pan_sidefx.h`、`pan_gs.c`、`pan_cmdstream.c` | 域写外部内存时改走细分链之后的几何链；内部直通几何着色器与几何槽的恢复 |

## 测试

- 单测 `d3d10umd_uav_bind` 的第 8 组：等级 0～8 与表外的 9 逐个核阶段集合与每阶段槽数；11_1 是顶点、几何、像素、外壳与域五阶段、64 槽，11_0 只有像素与 8 槽。
- 着色器单测 `d3d10umd_shader_sm5`：外壳与域阶段读有类型 UAV 翻成一条图像取数（槽 0、`R32_FLOAT`、2D）；`gs5_uav_atomic_out` 另核 GS 的图像原子与缓冲计数器原子返回值经主 GS → rast 转交区送输出。
- 探针 `fl11probe -f111` 新增 `uavs_gs_ret`、`uavs_gs_ret_idx`、`uavs_gs_ret_ind`：三种绘制形态共用四个象限三角形，GS 原子旧值经 `nointerpolation uint` 输出给 PS；`g_count` 为 `{4, 0xdeadbeef}`，`g_seen` 前四字为 `{1, 4, 7, 10}`，其余留在哨兵。
- 单测 `pan_gs_tess_so`：由域字节码生成的直通几何着色器没有外部内存写。
- 离线编译 `d3d10umd_shader_test --vs-sw`：全部用例（含几何着色器与流输出）编译通过，输出与基线逐行相同。
- 59 个 dwm 着色器的 `bin_hash` 不变：这些着色器都不用 UAV，改动不触及它们的翻译结果。
- 上板判据见探针 `fl11probe -f111` 的 `uavs_vs`、`uavs_gs`、`uavs_gs_ret`、`uavs_gs_ret_idx`、`uavs_gs_ret_ind`、`uavs_vs_ps` 与 `uavs_hs_ds` 各项。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 阶段集合与槽数、翻译的放行与拒绝、绑定的顺序、设计选择 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
