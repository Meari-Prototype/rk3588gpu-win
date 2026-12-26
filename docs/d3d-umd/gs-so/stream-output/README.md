---
id: D3D-GSSO-SO
title: 流输出
paths:
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/InputAssembly.cpp
  - mesa:src/gallium/drivers/panfrost/pan_gs.h
  - mesa:src/gallium/drivers/panfrost/pan_sidefx.h
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_context.c
  - mesa:src/gallium/drivers/panfrost/pan_context.h
  - mesa:src/gallium/drivers/panfrost/pan_blit.c
---
# 流输出

流输出把光栅化之前最后一级（顶点、域或几何着色器）写出的顶点按声明抄进缓冲。之后的绘制可以把这块缓冲当作顶点数据，程序也可以读回。

## 职责

- 负责：收下 D3D 的流输出声明并翻译成 `pipe_stream_output_info`；识别"只写流输出的几何着色器"；在绘制前把声明挂到当时绑着的那一级上：没有绑域着色器时挂到顶点着色器，绑着域着色器时改用域的程序建"域 + 流输出"状态、绑进几何槽；顶点着色器带声明时把绘制改走几何链（内部直通几何着色器）；创建流输出目标与它在 GPU 上的偏移槽；提供 `DrawAuto` 的顶点数。
- 不负责：几何着色器的编译与派发链，归[几何着色器编译与直接绘制](../gs-compile/README.md)（`D3D-GSSO-GS`）。
- 不负责：几何链怎样把输出写进流输出缓冲、截断与偏移在 GPU 上怎样推进，归[几何着色器加流输出](../gs-with-so/README.md)（`D3D-GSSO-GSSO`）。
- 不负责：输出数量可变时的 count 着色器与前缀和，归[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md)（`D3D-GSSO-VSO`）。
- 不负责：几何链的取索引与实例化，归[带索引、实例化与 DrawAuto](../indexed-instanced/README.md)（`D3D-GSSO-INST`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 声明收下与翻译 | `D3D-GSSO-SO-DECL` | 把 D3D 的声明翻成 `pipe_stream_output_info`，识别只写流输出的几何着色器；绑着域着色器时以域为来源，用域自己的 TGSI 加声明建"域 + 流输出"状态绑进几何槽 | `Shader.cpp` 的 `CreateGeometryShaderWithStreamOutput`、`CalcPrivateGeometryShaderWithStreamOutput`、`GsSetShader`、`ShaderNextSoSerial`；程序类型的分类在 `TessShaderPolicy.h` 的 `CheckSoProgramType` |
| 绘制前的顶点着色器变体 | `D3D-GSSO-SO-VAR` | 用同一份 TGSI 加流输出声明另建一份顶点着色器并绑定，每个顶点着色器缓存一份；绑着域着色器时不是这一支，以域为来源的建状态归 `D3D-GSSO-SO-DECL` | `Shader.cpp` 的 `CreateStreamOutVariant`、`ShaderSoVariant`、`ShaderResolveStreamOutVs`；`Draw.cpp` 的 `ResolveState` |
| 声明转换与选路 | `D3D-GSSO-SO-XFB` | 把声明转成 NIR 的 `xfb_info`；顶点着色器带声明且绑着目标的绘制绑内部直通几何着色器，由几何链写缓冲；几何着色器模拟关着时编上游的硬件 XFB 程序 | `pan_gs.h` 的 `panfrost_xfb_from_decl`；`pan_sidefx.h` 的 `pan_draw_gs_route`；`pan_shader.c` 的 `panfrost_nir_clone_for_xfb` |
| 目标、偏移与 `DrawAuto` | `D3D-GSSO-SO-TGT` | 创建与绑定流输出目标，偏移只有 GPU 上的偏移槽一份；`DrawAuto` 的顶点数由命令流算 | `pan_context.c` 的 `panfrost_create_stream_output_target`、`panfrost_set_stream_output_targets`；`pan_csf.c` 的 `csf_emit_drawauto_args`、`csf_xfb_barrier` |

## 一次流输出绘制的数据流

| 数据 | 谁写 | 谁读 |
|---|---|---|
| 流输出声明 | D3D 运行时经 `CreateGeometryShaderWithStreamOutput` 交给驱动 | 绘制时按绑着的那一级创建变体："顶点着色器加流输出"或"域 + 流输出" |
| 目标与偏移槽 | 应用经 `SoSetTargets` 给出目标；显式偏移由 CPU 写进偏移槽，`-1` 保留原值 | 几何链的 pre-GS 按剩余空间截断并推进；`DrawAuto` 由命令流读 |
| 流输出缓冲 | 几何链的 rast 段 | 应用读回；同一帧的后续绘制把它当顶点缓冲或采样视图 |
| 写出数与需要数 | 几何链的 pre-GS 在 GPU 上按流累加（`panfrost_so_counters`） | `SO_STATISTICS` 与溢出谓词，查询在 `Begin`、`End` 由命令流拷快照 |

一帧内的顺序：

1. 应用调用 `SoSetTargets`。显式偏移写进目标的偏移槽；偏移为 `-1` 时偏移槽保留原值。
2. 应用绘制。`ResolveState` 先确认绑着的那一级上有流输出变体：绑着域着色器时是几何槽里的"域 + 流输出"状态，否则是顶点槽里的"顶点着色器加流输出"变体；没有时按当时绑着的那一级创建一份。
3. 驱动选路（`pan_draw_gs_route`）：顶点着色器带声明且绑着目标时绑内部直通几何着色器，绘制经几何链执行。
4. 几何链的 pre-GS 按每个缓冲的剩余空间算能写几个整图元、推进偏移槽、累加写出数与需要数；rast 段写缓冲。
5. 查询在 `Begin` 与 `End` 各拷一次快照，`GetData` 相减得出结果。

## 哪些绘制形态会写

| 形态 | 处理 |
|---|---|
| 点、线、三角形列表与条带，直接与实例化绘制 | 经几何链写 |
| 有索引、图元重启 | 几何链按索引缓冲的 GPU 地址取索引，切断值在 GPU 上展开 |
| 间接绘制 | 数量在 GPU 内存里，由 setup 内核在 GPU 上接链 |
| 缓冲放不下 | 只写放得下的整图元 |
| 拓扑含邻接顶点 | 内部直通几何着色器按原拓扑取出图元本身的顶点后写 |
| 声明用到的缓冲槽没有绑定目标 | 按已满的缓冲处理：那一槽不写，需要数照记，光栅化照常 |
| `DrawAuto` | 命令流按 0 号目标的偏移槽算顶点数，写成一条间接绘制命令 |
| 绑着几何着色器 | 几何着色器自己的声明，见[几何着色器加流输出](../gs-with-so/README.md) |
| 几何着色器模拟关着（`RK_GS=0`） | 上游 panfrost 的硬件 XFB 程序按 CPU 上的顶点数与偏移写；间接绘制在 `draw_vbo` 开头回退成直接绘制 |

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/Shader.cpp` | 创建几何着色器与流输出、`SoSetTargets`、`GsSetShader`、"顶点着色器加流输出"变体与以域为来源的"域 + 流输出"状态 |
| `src/gallium/frontends/d3d10umd/Draw.cpp` | `ResolveState` 与 `DrawAuto` |
| `src/gallium/frontends/d3d10umd/InputAssembly.cpp` | `DrawAuto` 只取 0 号槽 |
| `src/gallium/drivers/panfrost/pan_gs.h` | `panfrost_xfb_from_decl`（声明 → `xfb_info`） |
| `src/gallium/drivers/panfrost/pan_sidefx.h` | `pan_draw_gs_route`（顶点着色器的流输出改走几何链） |
| `src/gallium/drivers/panfrost/pan_cmdstream.c`、`pan_cmdstream_gs.c` | 选路、`panfrost_indirect_command`（`DrawAuto` 的命令）、`RK_GS=0` 时的 `panfrost_launch_xfb` 在 `pan_cmdstream.c`；`panfrost_drawauto_cpu_count` 在 `pan_cmdstream_gs.c` |
| `src/gallium/drivers/panfrost/pan_csf.c` | `csf_emit_drawauto_args`、`csf_xfb_barrier`；`RK_GS=0` 时的 `csf_launch_xfb` |
| `src/gallium/drivers/panfrost/pan_context.c`、`pan_context.h` | 流输出目标、偏移槽与查询快照 |
| `src/gallium/drivers/panfrost/pan_blit.c` | blitter 存取流输出目标 |

文件路径相对 mesa 源码树的根目录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../shader-translation/README.md)（`D3D-SHD`）
被依赖：[绘制与管线扩展](../../../d3d11/pipeline/README.md)（`D11-PIPE`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：为什么流输出一律经几何链、偏移为什么只有 GPU 上一份、`DrawAuto` 怎样在命令流里算。
- [reference.md](reference.md)：入口、声明被拒的条件、日志行、开关。
- [platform.md](platform.md)：D3D 运行时对流输出与 `DrawAuto` 的规则，Mali-G610 一侧的实现事实。
- [troubleshooting.md](troubleshooting.md)：缓冲没写、读到旧数据、`DrawAuto` 数量不对时的检查方法。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L3 | — | 探针 `-so` 的流输出缓冲写入与 `DrawAuto` 计数 | `vdecprobe.exe -so` |
| L3 | — | 2026-10-22 记录：探针 `-so` 12 项全部通过 | — |
| L3 | — | 2026-10-17 记录：带索引、线带与三角形带的拆表在板上通过，`-so` 全过 | — |
