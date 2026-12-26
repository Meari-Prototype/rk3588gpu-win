---
id: D3D-GSSO-GS
title: 几何着色器编译与直接绘制
paths:
  - mesa:src/gallium/drivers/panfrost/pan_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_gs.h
  - mesa:src/gallium/drivers/panfrost/pan_sidefx.h
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_gs.c
  - mesa:src/gallium/drivers/panfrost/pan_cmdstream_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_screen.c
  - mesa:src/poly/nir/poly_nir_lower_gs.c
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
---
# 几何着色器编译与直接绘制

Mali 没有几何着色器阶段。驱动把 D3D 的几何着色器拆成几段程序，用计算派发加一次硬件绘制模拟它。本模块负责拆分、编译、绘制前的判定与派发链。

## 职责

- 负责：几何着色器字节码进 NIR 后的建时降级、交给 `src/poly` 拆分、四段程序编译成 CSO、绘制前的支持判定、各级数量与缓冲计算、参数上传、派发链与屏障、绘制日志。
- 不负责：流输出声明与目标绑定，归[流输出](../stream-output/README.md)（`D3D-GSSO-SO`）。
- 不负责：rast 怎样把输出写进流输出缓冲，归[几何着色器加流输出](../gs-with-so/README.md)（`D3D-GSSO-GSSO`）。
- 不负责：索引、实例与 DrawAuto 的输入准备，归[带索引、实例化与 DrawAuto](../indexed-instanced/README.md)（`D3D-GSSO-INST`）。
- 不负责：输出数量可变时的 count 着色器与前缀和，归[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md)（`D3D-GSSO-VSO`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 建时 NIR 降级 | `D3D-GSSO-GS-LOWR` | 把拆分结果改写成 bifrost 能编的形状：内部指令、越界保护、计算程序化、rast 的输出修正 | `pan_gs.c` 的 `panfrost_gs_prepare_nir`、`panfrost_gs_lower_poly_intrinsics`、`panfrost_gs_to_compute`、`panfrost_gs_fixup_rast_outputs`、`panfrost_gs_lower_nir`、`panfrost_gs_unsupported_intrinsic`；`pan_gs.h` 的 `panfrost_gs_guard_threads`（驱动与单测共用一份，内联） |
| 拆分与形状判定 | `D3D-GSSO-GS-SPLIT` | 把几何着色器拆成主 GS、count、pre-GS、rast，并按输出拓扑定下形状 | `poly_nir_lower_gs.c` 的 `poly_nir_lower_gs`、`lower_gs_intrinsics`、`lower_gs_inputs`、`lower_gs_instr`、`is_strip_topology` |
| 四段程序与 CSO | `D3D-GSSO-GS-CSO` | 编译四段程序，挂到几何着色器状态上，管理其生命周期 | `pan_gs.c` 的 `panfrost_create_gs_state`、`panfrost_compile_one_variant`、`pan_gs_compile_rast`、`panfrost_bind_gs_state`、`panfrost_delete_gs_state`、`panfrost_gs_context_init`、`pan_gs_rast_variant` |
| 顶点着色器软件变体 | `D3D-GSSO-GS-VSSW` | 为几何着色器前置一份按计算作业执行的顶点着色器；同一份也给外壳供控制点（下一阶段换了，编译的键随之换） | `pan_gs.c` 的 `panfrost_gs_vs_sw_nir`、`lower_vs_sw_input`、`panfrost_gs_compile_vs_sw`；`poly_nir_lower_gs.c` 的 `lower_vs_before_gs` |
| 内部直通几何着色器 | `D3D-GSSO-GS-PASS` | 顶点着色器写外部内存、应用又没有绑几何着色器时，选路、生成并缓存一份直通几何着色器，绘制时绑上，再经过同一条派发链 | `pan_sidefx.h` 与 `pan_sidefx_test.c`；`pan_gs.c` 的 `panfrost_gs_passthrough_state`、`pan_gs_passthrough_nir`；`pan_cmdstream.c` 的 `panfrost_gs_passthrough_draw`、`panfrost_draw_vbo` |
| 支持判定与跳过 | `D3D-GSSO-GS-CHK` | 逐项检查绘制形态、绑定、声明与资源，不满足时整次跳过并限次输出日志 | `pan_gs.c` 的 `panfrost_gs_draw_supported`、`pan_gs_skip`、`pan_gs_decomposable`、`pan_gs_so_missing_target`、`pan_gs_so_used` |
| 数量与缓冲计算 | `D3D-GSSO-GS-PLAN` | 在 CPU 上计算各级网格、缓冲大小与索引，按每批 heap 切分 | `pan_gs.c` 的 `panfrost_gs_plan_init`、`panfrost_gs_plan_init_tess`（输入是细分输出）、`panfrost_gs_heap_fits`、`pan_gs_heap_alloc`、`pan_gs_batch_scratch` |
| 参数缓冲上传 | `D3D-GSSO-GS-PARM` | 填写顶点参数、几何参数与绘制参数三个缓冲，交给系统值 | `pan_gs.c` 的 `panfrost_gs_plan_upload`、`pan_gs_ensure_so_counters`、`pan_gs_ensure_stats` |
| 派发链与屏障 | `D3D-GSSO-GS-DISP` | 依次派发各级计算作业，再绘制一次 rast，每级之间补上一级的等待与缓存失效 | `pan_cmdstream_gs.c` 的 `panfrost_gs_draw_vbo`、`panfrost_gs_single_draw`、`panfrost_gs_dispatch_chain`（派发本体，细分接几何着色器也调它）、`panfrost_gs_dispatch`；`pan_csf.c` 的 `csf_launch_gs_compute`、`csf_launch_gs_rast` |
| 绘制日志 | `D3D-GSSO-GS-LOG` | 每次带几何着色器的绘制输出一行：形态、各级网格、各缓冲地址 | `pan_gs.c` 的 `panfrost_gs_log_draw`、`pan_gs_fmt_dispatch`、`panfrost_gs_shape_name` |

## 四段程序

各段做什么、什么条件下存在，见[几何着色器加流输出](../gs-with-so/README.md)的"四个程序"一节。本模块负责编译与派发。

| 段 | 编译成 | 网格 |
|---|---|---|
| 顶点着色器的软件变体 | 顶点阶段程序，按计算作业执行 | （顶点数，实例数），工作组 1×1×1 |
| 主 GS | 计算程序 | （图元数，实例数），工作组 64 |
| count | 计算程序，输出数量不是常数时才存在 | 同主 GS |
| pre-GS | 计算程序 | 1×1×1 |
| rast | 硬件顶点着色器，经过 IDVS 绘制 | 数量与索引格式由形状决定 |

## 哪些绘制形态支持

| 形态 | 处理 |
|---|---|
| 非索引直接绘制、单实例、不写流输出 | 支持 |
| 有索引、实例化、`DrawAuto` | 支持，见[带索引、实例化与 DrawAuto](../indexed-instanced/README.md) |
| 拓扑含邻接顶点 | 支持，见[邻接图元](../adjacency/README.md) |
| 输入图元是细分输出（补丁拓扑后面接几何着色器） | 支持，见[与几何着色器、流输出的组合](../../../d3d11/tessellation/tess-gs-so/README.md)。索引在细分 heap 里、只有 GPU 地址，数量由细分的因子定。前缀和写的输出绘制参数由几何链的 setup 内核在 GPU 上接着读，CPU 不读回；实例数取 1 |
| 几何着色器加流输出 | 支持，见[几何着色器加流输出](../gs-with-so/README.md) |
| 几何槽里是用域着色器字节码建的流输出对象（只做流输出、应用没有写几何着色器） | 补丁拓扑下支持：第一次补丁绘制时按细分输出的图元编一份内部直通几何着色器，之后与应用的几何着色器同一套计划与派发链，见[几何着色器编译与直接绘制的设计](design.md)的 `D3D-GSSO-GS-CSO` 一节。非补丁拓扑的绘制跳过并写原因 |
| 输出数量可变加流输出 | 支持，见[可变输出数量的流输出与邻接条带重启](../variable-so-restart/README.md) |
| 间接绘制 | 跳过。D3D 用户态驱动只有直接绘制入口，这一条是防御 |
| 有索引 | 支持：GPU 从应用的索引缓冲取索引，图元重启在 GPU 上展开成列表，见[带索引、实例化与 DrawAuto](../indexed-instanced/README.md)。CPU 不读索引缓冲，同一批里 GPU 刚写过的索引缓冲仍然画 |
| 绘制拓扑与几何着色器的输入图元不一致 | 跳过。D3D 运行时本应拦下这种情况，此处为防御。输入是细分输出时比的是细分输出的图元（点、线、三角形），见[与几何着色器、流输出的组合](../../../d3d11/tessellation/tess-gs-so/README.md) |
| 流输出声明用到的缓冲槽没有绑定目标 | 仍然绘制与光栅化，这个槽按已满的缓冲处理（D3D11 功能规范 14.6 节） |
| 带邻接拓扑、应用没有绑几何着色器 | 改走内部直通几何着色器，见[邻接图元](../adjacency/README.md) |
| 顶点着色器写外部内存、应用没有绑几何着色器 | 改走内部直通几何着色器，见 [design.md](design.md) 的"内部直通几何着色器"一节 |
| 顶点着色器写外部内存，同时声明流输出 | 支持。流输出声明交给直通几何着色器（照 Asahi 的 `xfb_passthrough`），由它写；不再经过 `panfrost_launch_xfb` |
| 顶点着色器写外部内存，绘制拓扑无法直通（补丁等） | 跳过 |
| 顶点着色器写外部内存，一个输出也不写 | 跳过。原因串 `the vertex shader has no output to pass through`，没有可以直通送出的输出 |
| 没有顶点或片元着色器、顶点着色器软件变体无法编译 | 跳过 |
| 单次绘制超过每批 heap，或数量超过 32 位 | 跳过 |
| 分配失败 | 跳过 |

## 开关

- `RK_GS=0` 关闭几何着色器：不注册创建、绑定、删除三个钩子，创建真实几何着色器返回 `E_OUTOFMEMORY`。
- `RK_GS` 缺省打开，只在 Mali v10 及以上的硬件打开。
- 排障开关 `RK_GS_DEBUG` 的取值与位含义见 [reference.md](reference.md) 的"开关"一节。

## 测试

- `d3d10umd_shader_sm5` 的 `gs5_uav_atomic_out`：一条图像原子加一条着色器缓冲计数器原子，核 `atomic_result_words = 2`、主 GS 各有一条结果写入，rast 有两条转交区读回且没有外部内存写；关闭 `forward_atomic_results` 时这些检查失败。
- `fl11probe -f111 -only uavs_gs_ret,uavs_gs_ret_idx,uavs_gs_ret_ind -fl 11_1`：四个图元的原子旧值经 `nointerpolation uint` 输出交给像素着色器，分别覆盖 `Draw`、`DrawIndexed`、`DrawInstancedIndirect`；被测侧与 WARP 都比对 `g_count = {4, 哨兵}` 与 `g_seen = {1, 4, 7, 10, 哨兵…}`。
- 没有结果被用到的原子的着色器不受转交影响：59 个 dwm 着色器的 `bin_hash` 与既有 SM5 语料输出不变。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/drivers/panfrost/pan_gs.c` | 建时准备与降级、拆分调用、编译、CSO 生命周期、支持判定、索引拆分、数量与参数、日志 |
| `src/gallium/drivers/panfrost/pan_gs.h` | 四段程序的 CSO 结构与工作组大小 |
| `src/gallium/drivers/panfrost/pan_sidefx.h` | 绘制时顶点阶段走哪条路的纯函数，驱动与主机单测共用 |
| `src/gallium/drivers/panfrost/pan_cmdstream_gs.c`、`pan_cmdstream.c` | `panfrost_gs_draw_vbo` 的入口与派发链在 `pan_cmdstream_gs.c`；`panfrost_draw_vbo` 的选路与 `panfrost_gs_passthrough_draw` 在 `pan_cmdstream.c` |
| `src/gallium/drivers/panfrost/pan_csf.c` | `csf_launch_gs_compute`、`csf_launch_gs_rast` 的命令与屏障 |
| `src/gallium/drivers/panfrost/pan_screen.c` | `RK_GS` 读取与几何着色器能力位 |
| `src/poly/nir/poly_nir_lower_gs.c` | 拆分算法与形状判定 |
| `src/gallium/frontends/d3d10umd/Shader.cpp` | `CreateGeometryShader`、`GsSetShader` 等 DDI 入口 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[管线与绘制](../../pipeline/README.md)（`D3D-PIPE`）、[着色器翻译](../../shader-translation/README.md)（`D3D-SHD`）
被依赖：[绘制与管线扩展](../../../d3d11/pipeline/README.md)（`D11-PIPE`）、[曲面细分](../../../d3d11/tessellation/README.md)（`D11-TESS`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：为什么拆成四段、形状怎么定、参数缓冲与每批 heap 怎么切、派发次序与设计选择。
- [reference.md](reference.md)：DDI 入口、能力位、日志行、建失败的原因、开关。
- [platform.md](platform.md)：D3D10 对几何着色器的要求，Mali-G610 一侧的实现事实。
- [troubleshooting.md](troubleshooting.md)：绘制被静默丢弃、页错误、空二进制这几类问题的检查方法。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L3 | — | 探针 `-gs` 的几何着色器四段拆分与编译结果 | `vdecprobe.exe -gs` |
| L3 | — | 2026-10-22 记录：探针 `-gs` 连续运行 5 次，每次 21 项全部通过 | — |
