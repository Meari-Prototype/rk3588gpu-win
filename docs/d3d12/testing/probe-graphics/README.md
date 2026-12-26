---
id: D12-TEST-PGFX
title: 探针：图形
paths:
  - mesa/tests/d3d12probe/d3d12probe.c
  - mesa/tests/d3d12probe/d3d12probe_priv.h
  - mesa/tests/d3d12probe/d3d12probe_core.c
  - mesa/tests/d3d12probe/d3d12probe_device.c
  - mesa/tests/d3d12probe/d3d12probe_usage.c
  - mesa/tests/d3d12probe/d3d12probe_x12.h
  - mesa/tests/d3d12probe/d3d12probe_adv.h
  - mesa/tests/d3d12probe/d3d12probe_dbt.h
  - mesa/tests/d3d12probe/d3d12probe_sfb.h
  - mesa/tests/d3d12probe/d3d12probe_etw.h
  - mesa/tests/d3d12probe/d3d12probe_tools.h
  - mesa/tests/d3d12probe/d3d12probe_tex.h
  - mesa/tests/d3d12probe/d3d12probe_gsh_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_gfx.h
  - mesa/tests/d3d12probe/d3d12probe_gfx_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_gsh.h
  - mesa/tests/d3d12probe/d3d12probe_draw.h
  - mesa/tests/d3d12probe/d3d12probe_ebar_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_fl.h
  - mesa/tests/d3d12probe/d3d12probe_fl_dxil.h
  - mesa/tests/d3d12probe/gen-pso-dxil.ps1
  - mesa/tests/d3d12probe/d3d12probe_rpl.h
  - mesa/tests/d3d12probe/d3d12probe_rpl_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_dxbc.h
  - mesa/tests/d3d12probe/d3d12probe_draw_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_qry.h
  - mesa/tests/d3d12probe/d3d12probe_qry_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_indir.h
  - mesa/tests/d3d12probe/d3d12probe_indir_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_pred.h
  - mesa/tests/d3d12probe/d3d12probe_pred_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_istat.h
  - mesa/tests/d3d12probe/d3d12probe_istat_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_input.h
  - mesa/tests/d3d12probe/d3d12probe_input_dxil.h
  - mesa/tests/d3d12probe/d3d12probe_input_dxbc.h
  - mesa/tests/d3d12probe/d3d12probe_gts.h
  - mesa/tests/d3d12probe/d3d12probe_gts_dxil.h
  - mesa/tests/d3d12probe/hlsl/qry_stats_cs.hlsl
  - mesa/tests/d3d12probe/hlsl/cs_null_desc.hlsl
  - mesa/tests/d3d12probe/d3d12probe_present.h
  - mesa/tests/d3d12probe/d3d12probe_share.h
  - mesa/tests/d3d12probe/d3d12probe_sharefence.h
  - mesa/tests/d3d12probe/d3d12probe_on12.h
  - mesa/tests/build-tests.ps1
---
# 探针：图形

本模块是测试程序 `d3d12probe` 的二十一个图形类子命令。

`-tex` 对每个目标适配器建一次 `1_0_CORE` 设备，查询最高功能等级，再查格式能力、多重采样质量档与纹理分配信息，建拆九种提交纹理与放置纹理，按质量档的回答核对多重采样纹理能否建立，在 UMA 架构的自定义可映射堆上核对纹理的 CPU 读写，做带 mip 链的纹理的建拆循环，并为各维纹理写 SRV、UAV、RTV、DSV，在着色器可见的采样器堆上写过滤、寻址、比较、各向异性与边框色的采样器，建一个带两个静态采样器的根签名，再核对可转换格式能力、按表内格式清除与读回、坏表的拒绝与 BC1 资源的非压缩 SRV。

`-gfx` 对每个目标适配器建一次 `11_0` 设备，照运行时建设备时的内部图形管线建一份点图元管线，再建顶点加像素、带两元素输入布局与三种状态的管线，核对三个拒绝项，并做建拆循环（缺省 200 次）；只建管线状态，不绘制。

`-draw` 对每个目标适配器建一次 `11_0` 设备，用 64×64 的 `R8G8B8A8_UNORM` 提交纹理作渲染目标，在直接队列上清整张与两个矩形、画一个左上四分之一的四边形、画带条带切断的两个 16 位索引四边形、画两个逐实例偏移的四边形，再核对视口与裁剪框加混合系数、深度测试与只读 DSV、模板测试、图形根参数与一次计算派发的交替、纹理到足迹的拷贝（目的坐标非 0、BC1 与三维）与两个纹理的整资源拷贝、Bundle 的建立与录制以及 200 次录制的句柄数、多重采样的三段解析（颜色整张平均、区域平均、深度模板的最小与最大）、资源堆层级 2 上混放缓冲与渲染目标的丢弃、三次 UAV 清除、Bundle 的两次执行、线框三角形与索引和实例的系统值，每次画完或拷完拷进回读缓冲逐像素（逐元素）比对。

`-qry` 对每个目标适配器建一次 `11_0` 设备，在 64×64 的颜色目标与 `D32_FLOAT` 深度目标上画背景与测试四边形，核对遮挡、二进制遮挡与跨两段的遮挡查询数出的像素，并在一次管线统计查询里画一个三角形、派发两组 64 线程的计算，读回 11 个计数并核对着色器写出的元素。

`-indir` 对每个目标适配器建一次 `11_0` 设备，每一项把同一组绘制或派发参数用两种方式各做一遍：一遍逐个直接调 `DrawInstanced`、`DrawIndexedInstanced` 或 `Dispatch`，另一遍装进参数缓冲用一次 `ExecuteIndirect` 执行；两遍画进两张 64×64 的离屏渲染目标，拷进回读缓冲后逐像素比对，覆盖两种绘制签名与派发签名、计数缓冲的 0、2、9 三种取值、参数由计算着色器写进 UAV、两个系统值、Bundle 里的执行与 28 字节的派发参数缓冲。

`-pred` 对每个目标适配器建一次 `11_0` 设备，先给目的填上已知图样，再按六种"值×操作"组合各画一次，并把派发、间接执行、三种拷贝、五种清除、多重采样解析、`SetPredication` 之后改写谓词缓冲、遮挡查询、UAV 写入、流输出统计、Bundle、遮挡查询包住被跳过的绘制与计算和复制列表上的命令各按谓词做一遍，跳过时读回须与图样相同、执行时须与不设谓词的一遍相同。

`-istat` 对每个目标适配器建一次 `11_0` 设备，按十一条改状态的命令签名各做一遍：十条图形命令各做两遍（逐个直接调用与一次 `ExecuteIndirect`），两遍画进两张 64×64 的离屏渲染目标后逐像素比对，覆盖根常量的位移、常量缓冲与 SRV 指向的根视图、两块顶点缓冲的槽与步长、16 与 32 位两种索引缓冲、计数缓冲的 0、2、9、由计算着色器写出的参数、递增常量、执行之后的根常量复位、带几何段与线框的管线状态、逐实例偏移的起始实例；`istat_compute` 的计算签名把四条命令各自的常量写进各自的根 UAV 并逐双字比对。

`-input` 对每个目标适配器建一次 `11_0` 设备，在 16×16 的 `R32G32B32A32_UINT` 整数渲染目标上各画一组单像素的点并把整张拷进回读缓冲逐位比对：前两项核对 `SV_VertexID` 与 `SV_InstanceID` 的基值（第二次绘制是索引绘制，`input_ids_dxbc` 用同一份 HLSL 由 fxc 编的 DXBC），`input_step` 核对六个按实例元素的步进率 0、1、2、3、7 与 `0xffffffff`，`input_gs` 在两份带透传几何着色器的管线状态上重复前两项的绘制，期望值按"`-input` 的步骤"一节的规则算；后六项核对取数本身：`input_formats` 对 47 个允许的顶点取数格式各建一份管线状态，核对读数与 `IA_VERTEX_BUFFER` 支持位（期望位模式按同一节的规则算），`input_offsets` 核对元素的追加与显式偏移及步长 0 的视图，`input_unused` 核对顶点着色器不声明的元素只占布局的字节，`input_missing` 核对着色器声明了布局没有的输入时的运行时行为，`input_unbound` 核对未绑定输入槽的读数，`input_oob` 核对越过视图字节数的顶点取数；`input_unbound` 与 `input_formats` 的三个 D3D9 复活 16 位 B 格式按适配器分流（WARP 记观察值、其它适配器按规范与脚本值，判据表见"`-input` 的步骤"）。

`-gts` 对每个目标适配器建一次 `11_0` 设备，用几何着色器把一个点扩成 16×16 像素的四边形、按 `SV_ViewportArrayIndex` 在两个视口与两个裁剪框上各画一个四边形、核对 `SV_ClipDistance0` 裁掉的左半、四种带邻接的拓扑在没有几何段与带几何段两种情形下的画面，再带外壳与域段运行十一项细分子测试（四边形域的渐变、域点、等值线、输出拓扑的绕向、补丁号取色的三项、域段输出视口号、等值线划分与域点经 UAV 的读回、剔除的计数、控制点的求和、管线统计、fxc 编的外壳与域、间接绘制与双队列），再核对六项流输出（没有几何段的一块缓冲与间隔、几何段把两个属性写进两块缓冲、续写与放不下的统计、跨渲染通道累加的统计、不光栅化、域段直接带流输出），再核对四项未细分的补丁（补丁送几何段及其三角形输入的对照、补丁直送流输出、缓冲放不下时只写整补丁；补丁送几何段的间接绘制），三十项都把渲染目标拷进回读缓冲逐像素（或经回读堆逐双字）比对；`-gsh` 对每个目标适配器建一次 `11_0` 设备：前六项与 `cs_dxbc` 在 UMA 架构的自定义堆上用计算着色器核对纹理 `Load`、堆内采样器、静态采样器、`ResourceMinLODClamp`、空描述符、`RWTexture2D` 的读写与 fxc 编的 DXBC 计算着色器，结果经回读堆读回比对；`gsh_ps_static` 在离屏渲染目标上画一次，像素段经根签名里像素可见的静态采样器采样同一张纹理，结果写进 UAV 缓冲读回比对；其余五项只建图形管线状态，核对带资源与可见性的根签名、像素系统值十一项、两个阶段的 UAV 写、两个拒绝项与 fxc 编的 DXBC 图形管线状态，不建渲染目标资源、不建描述符、不绘制。

`-x12` 对每个目标适配器建一次 `11_0` 设备，先打一行设备回答的六项能力，再用显式渲染通道（`BeginRenderPass` 与 `EndRenderPass`）、三个动态状态入口（`OMSetFrontAndBackStencilRef`、`RSSetDepthBias`、`IASetIndexBufferStripCutValue`）与视图实例化（`D3D12_VIEW_INSTANCING_DESC` 与 `SetViewInstanceMask`）运行二十项离屏 64×64 的读回比对：渲染目标的 CLEAR 与 PRESERVE、DISCARD 开始、深度模板只挂深度一面、整幅与带矩形解析、挂起与恢复的三张列表、正反面模板参考值、动态深度偏移的三轮、动态条带切断与静态参照、Bundle 带出深度偏移，以及按 `SV_ViewID` 放左半或右半与两个视口的视图实例化、实例掩码 0、`0x2` 与 `0x3`、遮挡查询与两层像素数、`ViewInstanceCount` 为 0 时 `SV_ViewID` 读到 0，以及按视图逐次绘制的三种写法（几何段与域段按 `SV_ViewID` 放左半或右半、两个视图同在一层经两个视口）。

`-present` 对每个目标适配器建一次 `11_0` 设备，开一个固定底色的窗口，在它上面建四种格式、两种翻页模型的交换链并做不呈现的改尺寸，打印运行时交来的每个缓冲；再每帧整清同一底色、在固定的一行画一个移动的 32×32 绿色方块并 `Present`，核对屏上的两处颜色、同步间隔、撕裂、呈现中改尺寸与 50 次建拆的句柄数。

`-dflip` 在第一个目标适配器上建一次 `11_0` 设备，开一个铺满主显示器的无边框窗口，建一条 `FLIP_DISCARD`、3 个缓冲、`B8G8R8A8_UNORM` 的交换链，每帧整清深灰底色、在屏幕中线上画一个每帧右移 4 像素的 48×48 绿色方块并 `Present`，缺省运行 20 秒；每秒打印一次媒体帧统计的合成模式与呈现计数，不判直接翻转。

`-cache` 对每个目标适配器建一次 `11_0` 设备，在一个管线库上存入计算与图形两份管线状态并把库序列化到 `%TEMP%` 下的固定文件，释放对象后换一台新设备从该文件建库、按同样的名字与描述取回两份管线状态，再各运行一轮（计算派发 64 组读回 64 个双字、离屏画左上四分之一的四边形读回整张 64×64），与直接建的读回逐字节比对；另在一个空库里存入 `-gts` 的五份带几何、细分或流输出的图形管线状态，序列化到内存后放掉库与管线状态，用同一份数据建新库并同名同描述取回，各画一轮按 `-gts` 的期望判；再用 `gts_so_ds` 建一份管线状态，经 `GetCachedBlob` 取数据并以同一描述加 `CachedPSO` 建第二份，画一轮按域段带流输出的期望判；`-cache -second` 只做载入一半，按着色器的确定输出判。

`-share` 对每个目标适配器建一次 `11_0` 设备，先打印共享的三项能力（只打印、不判），再把带 `SHARED` 标志的堆、缓冲与纹理按可继承的 NT 句柄交给一个子进程打开、读回逐字节比对，深度模板纹理按深度 0.5、模板 3 清后交给子进程逐平面读回比对，跨适配器的堆、缓冲与行主序纹理只记录各步的 `hr`；带 `-d3d11` 时在十二项之后追加六项，D3D11 与 D3D12 在同一 LUID 适配器上互开纹理并读回比对（D3D11 经 `LoadLibraryA("d3d11.dll")` 动态取，全部在本进程内完成，不起子进程）；带 `-rtpriv` 时另取运行时私有数据的样本：打一行本进程装载的 `D3D12Core.dll`（`D12P-RTPRIV-RUNTIME`），每取到一个 NT 句柄经 D3DKMT 读回运行时私有数据与资源级私有数据、按双字打一行（`D12P-RTPRIV`），十二项之后追加只取样的 `share_rtpriv_tex64`；不开窗口、不画任何东西。

`-sharefence` 对每个目标适配器建一次 `11_0` 设备，测共享栅栏的互发互等：D3D12 的共享栅栏跨进程互发互等，D3D11 与 D3D12 互开栅栏互发互等，带跨适配器标志的栅栏只记录建出的 `hr`；不开窗口、不画任何东西。

`-handletypes` 不建设备、不开窗口，只按类型统计本进程当前打开的句柄。除 `-present` 与 `-dflip` 外，程序不建窗口、不出可见画面；`-gsh` 不录纹理拷贝与纹理屏障。程序的能力、设备、内存、计算与绑定类子命令归[探针：能力与计算](../probe-compute/README.md)（`D12-TEST-PCS`）。电脑与开发板上用同一个程序。

`-fl` 对每个目标适配器建一台 `11_0` 设备（建不成时改核心级），查询等级、逐项能力与两组格式能力，建十三份管线状态（不绘制），再另建一台设备做十六项离屏绘制，并与同一适配器上的 WARP 参照设备逐像素比对。

`-rplayers` 在没有附件的显式渲染通道里画 256 个实例，按层号属性计数，核对驱动为写层号与不写层号的管线开出的通道能正常执行、各层计数等于期望、设备没有被移除。

## 职责

- 负责：`d3d12probe` 的图形类子命令 `-tex`、`-gfx`、`-draw`、`-qry`、`-indir`、`-pred`、`-istat`、`-input`、`-gts`、`-gsh`、`-x12`、`-adv`、`-dbt`、`-sfb`、`-present`、`-dflip`、`-cache`、`-fl`、`-rplayers`、`-share` 与 `-sharefence` 的步骤、输出行、判定规则与画面。
- 不负责：`-caps`、`-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd` 与 `-compute` 的子命令与输出行，归[探针：能力与计算](../probe-compute/README.md)（`D12-TEST-PCS`）；被测驱动的行为，归[加载与设备](../../loading/README.md)（`D12-LOAD`）、[纹理与格式](../../textures/README.md)与[图形管线](../../gfx-pipelines/README.md)下各模块。

## 子命令

| 子命令 | 做什么 |
|---|---|
| `-tex` | 对每个目标适配器建一次 `1_0_CORE` 设备，查询 `D3D12_FEATURE_FEATURE_LEVELS`；最高功能等级低于 `11_0` 时纹理子测试打 `SKIP` 与等级；等级达到时依次运行 `tex_fmt`、`tex_alloc`、`tex_create`、`tex_placed`、`tex_msaa`、`tex_cpu`、`tex_cpu_shapes`、`tex_loop`、`tex_views`、`tex_sampler`、`tex_minlod`、`tex_cast_caps`、`tex_cast_rtv`、`tex_cast_bad` 与 `tex_cast_bc` 十五个子测试；建不成设备时十五个子测试打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-gfx`、`-draw`、`-gsh`、`-present`、`-dflip` 与 `-cache` 互斥 |
| `-gfx` | 对每个目标适配器建一次 `11_0` 设备（图形对象不能在核心级设备上建）；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `gfx_internal`、`gfx_vs_ps`、`gfx_input`、`gfx_states`、`gfx_reject` 与 `gfx_loop` 六项，只建管线状态；建不成设备时六项打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-draw`、`-gsh`、`-present`、`-dflip` 与 `-cache` 互斥 |
| `-fl` | 对每个目标适配器建一次 `11_0` 设备（建不成时改核心级），查询最高功能等级、逐项能力、两组格式能力与无输出渲染的采样数，建十三份管线状态（不绘制）；再另建一台设备（优先 `11_1`）做十六项离屏绘制，与同一适配器上的 WARP 参照设备逐像素比对。查询与管线状态在不是 WARP 且没有给 `D12P_FL_EXPECT` 时按 `SKIP reason=record_only` 只记录；WARP 上按 12_x 的判定，给了期望等级时按该等级判定。需要 `11_1` 的项在低等级上打 `SKIP` 并写字段与取值。不开窗口、不画到屏幕；与其余任一子命令互斥 |
| `-rplayers` | 对每个目标适配器按次序运行 `rpl_flat` 与 `rpl_layered_256` 两项，每项各建一台新的 `11_0` 设备、项后释放，前一项使设备被移除时不连带后一项。两项都在 `BeginRenderPass(0, NULL, NULL, D3D12_RENDER_PASS_FLAG_ALLOW_UAV_WRITES)` 开的、没有渲染目标与深度模板的显式通道里画 256 个实例，像素着色器按层号属性对 256 项计数缓冲原子加 1；`rpl_layered_256` 的顶点段另写 `SV_RenderTargetArrayIndex`。每项一行 `INFO` 读数；读回的 256 个计数都等于期望才记 `PASS`；建对象失败、命令列表 `Close` 失败、设备被移除（`GetDeviceRemovedReason` 不是 `S_OK`）、设备未被移除而栅栏、事件、`Signal`、`SetEventOnCompletion` 失败、等待没有成功、回读缓冲映射失败、计数与期望不同，都记 `FAIL` 并在判定行写出原因。设备不报 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation` 时 `rpl_layered_256` 打 `SKIP`。不开窗口、不画到屏幕；与其余任一子命令及 `-core` 互斥。步骤、输出行与驱动日志的读法见"`-rplayers` 的步骤" |
| `-draw` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `draw_clear`、`draw_tri`、`draw_slots`、`draw_index`、`draw_inst`、`draw_dyn`、`draw_depth`、`draw_stencil`、`draw_root`、`draw_tcopy`、`draw_tcopy_bc`、`draw_rcopy`、`draw_bundle_create`、`draw_loop`、`draw_resolve`、`draw_resolve_region`、`draw_discard`、`draw_uavclr`、`draw_bundle`、`draw_wire` 与 `draw_sysval` 二十一项，真的绘制或拷贝并把结果拷进回读缓冲逐像素比对（`draw_bundle_create` 与其它项一样在每个适配器上判定，分配器、列表与关闭三步都成功为 `PASS`；`draw_resolve_region` 在可编程采样位置层级低于 1 的适配器上打 `SKIP`）；建不成设备时二十一项打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-qry`、`-gts`、`-gsh`、`-present`、`-dflip` 与 `-cache` 互斥 |
| `-qry` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `qry_occ`、`qry_binary`、`qry_span` 与 `qry_stats` 四项：前三项在 64×64 的颜色目标与 `D32_FLOAT` 深度目标上画背景与测试四边形，把查询计数解析进回读缓冲按 64 位比对；`qry_stats` 在一次管线统计查询里画一个三角形再派发两组 64 线程的计算，读回 11 个计数并核对着色器写出的 128 个元素；建不成设备时四项打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gts`、`-gsh`、`-present`、`-dflip` 与 `-cache` 互斥 |
| `-indir` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `indir_draw`、`indir_indexed`、`indir_count`、`indir_gpu`、`indir_sysval`、`indir_bundle` 与 `indir_dispatch_range` 七项：每一项把同一组参数用直接绘制或派发与 `ExecuteIndirect` 各做一遍，两遍的结果逐像素（逐元素）比对；建不成设备时七项打 `SKIP`；与其余任一子命令互斥 |
| `-pred` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `pred_draw`、`pred_dispatch`、`pred_indirect`、`pred_copy`、`pred_clear`、`pred_resolve`、`pred_snap`、`pred_occ`、`pred_uav`、`pred_so`、`pred_bundle`、`pred_query` 与 `pred_lists` 十三项：每一项先给目的填已知图样，再录同样的一遍不设谓词与两遍各设一种谓词，跳过的一份读回须与图样相同、执行的一份须与不设谓词的一份相同；`pred_so` 在无法创建流输出统计查询堆或流输出管线状态时打 `SKIP` 并写 `reason=so_statistics_heap`；与其余任一子命令互斥 |
| `-istat` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `istat_const`、`istat_views`、`istat_vb`、`istat_ib`、`istat_count`、`istat_gpu`、`istat_incr`、`istat_compute`、`istat_reset`、`istat_gs` 与 `istat_instance` 十一项：十项图形的两遍（直接调用与 `ExecuteIndirect`）逐像素比对，`istat_compute` 的两遍输出与按参数计算出的期望逐双字比对；`istat_incr` 在 `ExecuteIndirectTier` 低于 1_1 的适配器上打 `SKIP` 并写 `reason=tier_1_1`；建不成设备时十一项打 `SKIP`；与其余任一子命令互斥 |
| `-input` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `input_ids`、`input_ids_dxbc`、`input_step`、`input_gs`、`input_formats`、`input_offsets`、`input_unused`、`input_missing`、`input_unbound` 与 `input_oob` 十项，在 16×16 的整数渲染目标上各画一组单像素的点并把整张拷进回读缓冲逐位比对：前四项核对 `SV_VertexID` 与 `SV_InstanceID` 的基值（非索引与索引两种绘制、DXIL 与 DXBC 两种着色器）、六个按实例元素的步进率 0、1、2、3、7 与 `0xffffffff`，以及两份带透传几何着色器的管线状态；`input_formats` 核对 47 个输入格式的顶点取数，`input_offsets` 核对五个元素的偏移与步长，`input_unused` 核对未被顶点段声明的元素不读，`input_missing` 在运行时建成时核对缺失输入读 0、运行时拒绝时判拒绝，`input_unbound` 与 `input_oob` 按双口径核对未绑定槽与越界顶点；本驱动建不成几何段时 `input_gs` 打 `SKIP` 并写 `reason=gs_pso`；建不成设备时十项打 `SKIP`；与其余任一子命令互斥 |
| `-gts` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `gts_gs`、`gts_vp`、`gts_vp_vs`、`gts_clip`、`gts_adj`、`gts_tess_quad`、`gts_tess_points`、`gts_tess_lines`、`gts_tess_winding`、`gts_tess_primid`、`gts_tess_gs`、`gts_tess_vp`、`gts_tess_spacing`、`gts_tess_cull`、`gts_tess_cp`、`gts_tess_stats`、`gts_tess_fxc`、`gts_tess_indirect`、`gts_tess_queues`、`gts_so_vs`、`gts_so_gs`、`gts_so_append`、`gts_so_stats`、`gts_so_norast`、`gts_so_ds`、`gts_patch_gs`、`gts_patch_gs_tri`、`gts_patch_so`、`gts_patch_so_full` 与 `gts_patch_indirect` 三十项，真的绘制并把结果拷进回读缓冲逐像素（或经回读堆逐双字）比对：`gts_gs` 由几何着色器把一个点扩成 16×16 像素的四边形，`gts_vp` 按 `SV_ViewportArrayIndex` 在两个视口与两个裁剪框上各画一个四边形，`gts_vp_vs` 由顶点段直接写 `SV_ViewportArrayIndex` 在两个视口上各画一个三角形、像素段按视口号取色，`gts_clip` 由 `SV_ClipDistance0` 裁掉左半，`gts_adj` 用四种带邻接的拓扑各画一个图元（没有几何段时只画真顶点，带几何段时几何段读邻接顶点取色）；细分十一项带外壳与域段、按补丁拓扑绘制：`gts_tess_quad` 判四边形域因子全 4 的逐像素渐变，`gts_tess_points` 判整数因子 2 的 9 个域点，`gts_tess_lines` 判线密度 4 的四条等值线，`gts_tess_winding` 核对输出拓扑的绕向（两份外壳各画进一个半区、剔除背面），`gts_tess_primid` 与 `gts_tess_gs` 按 `SV_PrimitiveID`（像素段与几何段）取色，`gts_tess_vp` 由域段输出 `SV_ViewportArrayIndex`，`gts_tess_spacing`、`gts_tess_cull` 与 `gts_tess_cp` 经域段可见的根 UAV 读写（判等值线划分的域点、剔除的计数与控制点的求和，像素不判），`gts_tess_stats` 在管线统计查询里判外壳与域段的调用数与细分之后的裁剪计数；`gts_tess_spacing` 在 WARP 上整项打 `SKIP reason=warp_isoline`（WARP 的等值线因子互换缺陷，实测值写进 `stage=` 明细），其余适配器完整判定；`gts_tess_fxc` 用 fxc 编的 SM 5.0 四个阶段重画 `gts_tess_quad` 的渐变，`gts_tess_indirect` 经 DRAW 命令签名间接画 quad 与 gs 两份形状，`gts_tess_queues` 在两条直接队列上各画渐变与线框细分三角、重复 20 遍判稳定；`gts_tess_lines` 在 WARP 上整项打 `SKIP reason=warp_isoline`（WARP 的等值线细分有缺陷，见"`-gts` 的步骤"的平台缺陷）；流输出六项把流输出缓冲与填充大小拷进回读缓冲逐字比对：`gts_so_vs` 由顶点段写位置的两个分量、一个间隔与 `TEXCOORD0` 的三个分量（步长 24、填充大小 72），`gts_so_gs` 由几何段按 pid 的奇偶把 `TEXCOORD0` 与 `TEXCOORD1` 分别写进流 0 与流 1 的两块缓冲（步长 16 与 8、填充大小 32 与 16），`gts_so_append` 判 360 字节缓冲的续写、放不下的第 4 个三角形与查询的数出来 3 与需要 4，`gts_so_stats` 判三条查询跨渲染通道累加的 2、2 与 0（两次绘制的 `SV_PrimitiveID` 各从 0 起），`gts_so_norast` 的 `RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM`、没有像素段、渲染目标 4096 个像素全黑，`gts_so_ds` 由域段直接带流输出、判三个域点；补丁五项的拓扑类型为补丁、没有外壳与域段：`gts_patch_gs` 把 3 控制点的补丁直接送几何段、`gts_patch_gs_tri` 是同一几何段逻辑按三角形输入的对照，`gts_patch_so` 把补丁的控制点直接写进流输出缓冲（只写整补丁），`gts_patch_so_full` 判缓冲放不下第二块补丁时只写第一块、查询的数出来 1 与需要 2，`gts_patch_indirect` 是 `gts_patch_gs` 改经 `ExecuteIndirect` 画；带流输出声明的管线状态要求根签名带 `D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT`（缺了运行时以 `E_INVALIDARG` 拒绝建管线状态，电脑上 WARP 实测）；建不成设备时三十项打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-qry`、`-gsh`、`-present`、`-dflip` 与 `-cache` 互斥 |
| `-gsh` | 对每个目标适配器建一次 `11_0` 设备。前六项与 `cs_dxbc` 在 UMA 架构的自定义堆上用计算着色器核对纹理 `Load`、堆内采样器、静态采样器、`ResourceMinLODClamp`、空描述符、`RWTexture2D` 的读写与 fxc 编的 DXBC 计算着色器；`gsh_ps_static` 画一次，像素段经根签名的静态采样器采样，结果经 UAV 缓冲读回比对；其余五项只建图形管线状态，核对资源与可见性、像素系统值十一项、两个阶段的 UAV 写、两个拒绝项与 fxc 编的 DXBC 图形管线状态。适配器最高只到核心级、给了 `-core` 或架构不是 UMA 时整组打 `SKIP` 并写 `reason`；否则依次运行 `cs_tex_load`、`cs_tex_sample`、`cs_tex_static`、`cs_tex_minlod`、`cs_null_desc`、`cs_tex_uav`、`gsh_res`、`gsh_ps_static`、`gsh_pssv`、`gsh_uav`、`gsh_reject`、`gsh_dxbc` 与 `cs_dxbc` 十三项；建不成设备时十三项打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-present`、`-dflip` 与 `-cache` 互斥 |
| `-x12` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则先打一行设备回答的六项能力（显式渲染通道的层级与 `RenderPassesValid`、视图实例化的层级、正反面模板参考值、动态条带切断、动态深度偏移），再依次运行 `rpass_clear`、`rpass_clear_draw`、`rpass_preserve`、`rpass_discard`、`rpass_ds`、`rpass_resolve`、`rpass_resolve_rect`、`rpass_suspend`、`opt_stencil_fb`、`opt_depth_bias`、`opt_strip_cut`、`vinst_two`、`vinst_vp`、`vinst_mask`、`vinst_query`、`vinst_sysval0`、`vinst_gs`、`vinst_tess`、`vinst_samelayer` 与 `opt_bundle` 二十项，全部离屏 64×64、读回逐像素比对（`rpass_discard` 像素不判，只核执行完成与设备未移除）；显式通道的八项在 `RenderPassesValid` 为 0 时打 `SKIP` 并写 `reason=render_passes_valid`，层级为 0 时仍然运行（应用的调用由运行时换算），`rpass_discard` 让像素着色器读正在写的渲染目标，是 D3D12 不允许的用法，电脑上 WARP 与本机的 NVIDIA 适配器上进程都崩在它上面，WARP 上打 `SKIP` 并写 `reason=warp_rt_self_read`，电脑上这一组只带 `-warp` 运行，它的结果不作为驱动合规与否的依据（见"`-x12` 的步骤"），`rpass_resolve_rect` 另在可编程采样位置层级低于 1 时打 `SKIP` 并写 `reason=ProgrammableSamplePositionsTier=<值>`；`opt_stencil_fb`、`opt_depth_bias`、`opt_strip_cut` 与 `opt_bundle` 各在自己的能力位为 0 时打 `SKIP`，`vinst_` 八项在 `ViewInstancingTier` 为 0 时打 `SKIP`；所需接口取不到时同样打 `SKIP` 并写原因；其余每条路径恰好打一行 `TEST`，建对象失败也判 `FAIL`，子测试返回时没有判定行的由运行器记 `FAIL reason=no_result`；建不成设备时二十项打 `SKIP`；与其余任一子命令互斥；不建窗口、不出可见画面 |
| `-adv` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `adv_caps`、`adv_prot_caps`、`adv_prot_create`、`adv_prot_set_null` 与 `adv_til3d_reserved` 五项：打印七项高级能力（其中 `OPTIONS7` 的 `SamplerFeedbackTier` 与 `MeshShaderTier` 两个字段出自同一次查询），判受保护会话支持为 `NONE` 且类型数为 0，判旧版受保护会话建立失败，设空会话后核对 256 字节拷贝往返，并只记录三维保留资源的建立；每项必须给出一行 `TEST`，没有判定行时运行器记 `FAIL reason=no_result`；建不成设备时五项打 `SKIP`；与其余任一子命令互斥；不开窗口、不画任何东西 |
| `-dbt` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；`DepthBoundsTestSupported` 为 0 或 `OPTIONS2` 查询失败时整组打 `SKIP` 并写 `reason=caps`；否则在 64×16 的离屏颜色与深度纹理上依次运行 `dbt_mid`、`dbt_full`、`dbt_inverted`、`dbt_nan`、`dbt_left`、`dbt_exact_edge`、`dbt_dynamic`、`dbt_bundle`、`dbt_msaa4`、`dbt_occlusion`、`dbt_no_dsv` 与 `dbt_early` 十二项：前六项核对六种界限通过的列数，`dbt_dynamic` 与 `dbt_bundle` 核对同一列表上的两组界限与 Bundle 的继承和留存，`dbt_msaa4` 核对 4 倍多重采样的逐样本解析，`dbt_occlusion` 核对遮挡查询的样本数，`dbt_no_dsv` 核对没有深度模板视图时一律通过，`dbt_early` 打印提前深度趟的颜色列数、深度平均值与 UAV 计数器值；每一项读回颜色或查询结果并逐像素（逐样本）比对，建对象失败也判 `FAIL`，没有判定行时运行器记 `FAIL reason=no_result`；建不成设备时十二项打 `SKIP`；与其余任一子命令互斥；不开窗口、不上屏，绘制只落在 64×16 的离屏纹理上 |
| `-sfb` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则先查两项层级，各打一行 `test=sfb_caps`（`OPTIONS7` 的 `SamplerFeedbackTier` 与 `OPTIONS2` 的 `ProgrammableSamplePositionsTier`；查询失败时写出 `hr`，取值按 0 处理）；`SamplerFeedbackTier` 为 0 时十项都打 `SKIP` 并写 `reason=SamplerFeedbackTier=0`；不为 0 而 `ProgrammableSamplePositionsTier` 低于 1 时，除 `sfb_create` 外九项打 `SKIP` 并写 `reason=ProgrammableSamplePositionsTier=<值>`，`sfb_create` 仍然判定；两项层级都不触发跳过时依次运行 `sfb_create`、`sfb_clear_decode`、`sfb_minmip_roundtrip`、`sfb_mipused_roundtrip`、`sfb_write_level`、`sfb_write_ps`、`sfb_copy`、`sfb_null`、`sfb_discard` 与 `sfb_buffer` 十项：建立两种不透明反馈图并记录一次应当被拒的 2×4 区域，解码新建与清除后的 MinMip 图、逐级解码 MipRegionUsed 图，核对十个 MinMip 值的编码与解码、64×64 图样的逐级往返，用计算着色器按四组（级、uv）写入、用像素着色器画全屏四边形写入，核对拷贝、空配对资源与丢弃，并把解码结果同时落到纹理与 1024 字节缓冲后比对；最高着色器模型低于 6.5 时 `sfb_write_level` 与 `sfb_write_ps` 打 `SKIP` 并写 `reason=shader_model`；每一项读回并比对，建对象失败也判 `FAIL`，没有判定行时运行器记 `FAIL reason=no_result`；建不成设备时十项打 `SKIP`；与其余任一子命令互斥；不开窗口、不上屏，绘制只落在 64×64 的离屏纹理上 |
| `-present` | 对每个目标适配器建一次 `11_0` 设备；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则开一个窗口，依次运行 `present_factory`、`present_create` 与 `present_resize0` 三项建立类子测试（打印 DXGI 工厂、撕裂支持与输出的叠加回答，建四种格式、两种翻页模型、2 与 3 个缓冲的交换链并打印每个缓冲，再做不呈现的 `ResizeBuffers`），再运行 `present_frames`、`present_formats`、`present_interval`、`present_tearing`、`present_resize` 与 `present_loop` 六项呈现类子测试（每帧整清底色与一个移动的方块并 `Present`，之后取屏幕上的颜色）；建不成设备时九项打 `SKIP`；适配器不拥有探针窗口所在的显示器时同样九项打 `SKIP` 并写 `reason=window_not_on_adapter`（只测拥有窗口所在显示器的适配器；给了 `-warp` 时不查这条规则）；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gsh`、`-dflip` 与 `-cache` 互斥 |
| `-handletypes` | 不建设备、不开窗口，按类型统计本进程当前打开的句柄，写一行 `D12P-HANDLES <类型>=<个数> …` 与末行 `RESULT pass=1 fail=0 exit=0`：`GetProcessHandleCount` 取个数，句柄值从 4 起按 4 递增用 `GetHandleInformation` 判有效，有效的用 `NtQueryObject` 的 `ObjectTypeInformation` 取类型名（`ntdll.dll` 的导出经 `GetProcAddress` 取，不加链接库）；类型名里的空格写成下划线。与其余子命令同给时只做本项 |
| `-dflip` | 只在第一个目标适配器上建一次 `11_0` 设备（全屏窗口只进入一次、退出一次，运行时长就是 `-seconds` 的时长）；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则开一个铺满主显示器的无边框窗口（`-size <n>` 时改为居中的 n×n 窗口），运行 `dflip_run`：一条 `FLIP_DISCARD`、3 个缓冲、`B8G8R8A8_UNORM` 的交换链上每帧整清深灰底色、在屏幕中线上清一个每帧右移 4 像素的 48×48 绿色方块并 `Present(1, 0)`，缺省 20 秒（`-seconds <n>`）；每秒打印一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode` 与 `PresentCount` 连同这一秒里 `Present` 的 `hr`；不判直接翻转；建不成设备时 `dflip_run` 打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gsh`、`-present` 与 `-cache` 互斥 |
| `-cache` | 对每个目标适配器建一次 `11_0` 设备（图形对象与管线库要在 `11_0` 及以上）；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则在一个 `ID3D12PipelineLibrary` 上存入计算与图形两份管线状态（`StorePipeline`），用 `GetSerializedSize` 与 `Serialize` 写到 `%TEMP%` 下的固定文件，释放对象后用 `d12p_gfx_renew_device` 换一台新设备，从该文件建库并按同样的名字与描述 `LoadComputePipeline`、`LoadGraphicsPipeline` 取回，两份各运行一轮（计算派发 64 组读回 64 个双字、离屏画左上四分之一的四边形读回整张 64×64），与直接建的两轮读回逐字节比对；再运行 `cache_lib_stage_mismatch`（带几何段的管线状态以名字 `gs` 存进新建的空库，以同名、去掉几何段的描述与原描述各载入一次）、`cache_lib_gts`（五份带几何、细分或流输出的管线状态存进一个空库，序列化到内存后建新库并同名同描述取回，各画一轮）、`cache_lib_vinst`（四个视图实例化形状按流描述存进一个空库，序列化到内存后建新库并同名同流描述取回，各画一轮）与 `cache_cpso_tess_so`（`GetCachedBlob` 取数据后加 `CachedPSO` 建第二份并画一轮）；`-cache -second` 只做载入一半（这四项各打 `SKIP`），文件不在时整组打 `SKIP reason=no_library`；建不成设备时整组打 `SKIP` 与建设备的返回值；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-qry`、`-gts`、`-gsh`、`-present`、`-dflip` 与 `-share` 互斥 |
| `-share` | 对每个目标适配器建一次 `11_0` 设备（共享的堆、缓冲与纹理要在 `11_0` 及以上的设备上建）；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `share_caps`、`share_heap`、`share_buffer`、`share_tex_rt`、`share_tex_uav`、`share_tex_mips`、`share_tex_fmt`、`share_tex_ds`、`share_tex_1d`、`share_tex_3d`、`share_tex_msaa` 与 `share_cross_adapter` 十二项：`share_caps` 打印共享的三项能力（只打印、不判取值）；跨进程的十项按同一条链运行——父进程建带 `SHARED` 标志的对象、经上传堆写图样并等队列完成、`CreateSharedHandle` 取可继承的 NT 句柄、起一个子进程（子进程按同一 LUID 适配器自建设备与队列，`OpenSharedHandle` 打开后读回逐字节比对，限时 `-t`，缺省 60000 ms），父进程等子进程退出才释放；`share_tex_fmt` 三种格式各起一次子进程；`share_tex_ds` 的四种深度模板格式各起一次子进程，父进程用 `ClearDepthStencilView` 写内容、子进程读回之后再反向清一次；`share_cross_adapter` 只记录跨适配器堆、缓冲与行主序纹理四步的 `hr`，恒 `PASS`；带 `-d3d11` 时在十二项之后追加 `share11_to_12_rt`、`share11_to_12_mips`、`share11_to_12_nv12`、`share12_to_11_rt`、`share12_to_11_uav` 与 `share12_to_11_mips` 六项，在本进程内让 D3D11 与 D3D12 互开纹理并读回比对（D3D11 经 `LoadLibraryA("d3d11.dll")` 动态取、建在同一 LUID 适配器上，同步见"`-share` 的步骤"）；带 `-rtpriv` 时在十二项之后（`-d3d11` 的六项之前）追加 `share_rtpriv_tex64`，另打 `D12P-RTPRIV-RUNTIME` 与 `D12P-RTPRIV` 两种行（见"`-share` 的步骤"），不给 `-rtpriv` 时输出不变；建不成设备时十二项（带 `-d3d11`、`-rtpriv` 时连同追加的项）打 `SKIP`；不开窗口、不画任何东西；`-d3d11` 与 `-rtpriv` 只与 `-share` 同用，单独给出按参数错误处理；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-hang`、`-tex`、`-gfx`、`-draw`、`-qry`、`-gts`、`-gsh`、`-ebar`、`-sm6`、`-present`、`-dflip`、`-cache`、`-sharefence` 与视频组互斥 |
| `-sharefence` | 对每个目标适配器建一次 `11_0` 设备（共享栅栏要在 `11_0` 及以上的设备上建）；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；否则依次运行 `fence_child`、`fence_11_to_12`、`fence_12_to_11` 与 `fence_cross_adapter` 四项：`fence_child` 两轮（明细 `item=cpu` 与 `item=queue`）各建一个共享栅栏（初值 0）与共享提交缓冲，取两个可继承的 NT 句柄起一个子进程（子进程按同一 LUID 适配器自建设备与队列，打开后 `Wait(1)`、录一条把图样写进共享缓冲的拷贝、`Signal(2)`，限时 `-t`，缺省 60000 ms），父进程发 1（cpu 轮经 CPU 侧的 `ID3D12Fence::Signal`，queue 轮经 `ID3D12CommandQueue::Signal`）、等栅栏到 2 后把共享缓冲拷进回读堆按种子比对，之后才收割子进程并释放；`fence_11_to_12` 与 `fence_12_to_11` 在本进程内让 D3D11 与 D3D12 互开共享栅栏互发互等（D3D11 经 `LoadLibraryA("d3d11.dll")` 动态取、建在同一 LUID 适配器上）：等待方先排 `Wait(1)` 与一条拷贝，发信号的一方发 1 之前等 300 毫秒、等待之后的拷贝不得已完成，发 1 之后拷贝须在 5 秒内完成且读回与图样一致；`fence_cross_adapter` 只记录带 `SHARED_CROSS_ADAPTER` 标志的建栅栏 `hr`，恒 `PASS`；两项互开在取不到 D3D11 的栅栏接口时打 `SKIP` 与 `reason=no_d3d11_fence`；建不成设备时四项打 `SKIP`；不开窗口、不画任何东西；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-hang`、`-tex`、`-gfx`、`-draw`、`-qry`、`-gts`、`-gsh`、`-ebar`、`-sm6`、`-present`、`-dflip`、`-cache`、`-share` 与视频组互斥 |
| `-on12` | 对每个目标适配器建一次 `11_0` 设备与直接队列，经 `D3D11On12CreateDevice`（运行时经 `LoadLibraryA("d3d11.dll")` 取，`D3D11_CREATE_DEVICE_BGRA_SUPPORT`，功能等级只要 `11_0`）建 D3D11 设备，接口取到 `ID3D11Device1` 与 `ID3D11On12Device`；依次运行 `on12_device`（功能等级与线程查询）、`on12_clear`（256×256 清屏后读回）、`on12_wrapped`（D3D12 纹理经 `CreateWrappedResource` 包成 D3D11 渲染目标，清除后由 D3D12 拷回读）、`on12_draw`（DXBC 顶点与像素段画覆盖中心的三角形，读中心与角像素）、`on12_compute`（DXBC 计算段写 256 个 `3*i+1`，判总和 98176）与 `on12_query`（事件与时间戳不连续查询在 5 秒内完成）六项；前一项失败时后面的项打 `SKIP` 并写 `reason=<前一项名>`；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；建不成 D3D11 一侧时 `on12_device` 判 `FAIL`，其余五项打 `SKIP` 并写 `reason=on12_device`；不开窗口、不画到屏幕（绘制只落在进程自建的离屏纹理上）；与其余任一组同给时按参数错误处理。步骤、输出行与判定见"`-on12` 的步骤" |

- 除 `-present` 与 `-dflip` 外，程序不开窗口，不在屏幕上绘制任何内容。这两个子命令的窗口见"探针的画面"。
- 程序只读：不改注册表，不写驱动库目录。`tex_fmt` 与 `tex_alloc` 只查询能力与分配信息；`tex_create`、`tex_placed`、`tex_msaa`、`tex_cpu`、`tex_cpu_shapes` 与 `tex_loop` 建拆提交纹理、放置纹理与堆，建完即拆；`tex_views` 建拆纹理、描述符堆与描述符；`tex_sampler` 建拆采样器堆、采样器与根签名；`tex_minlod` 建拆自定义堆、纹理、缓冲、描述符堆、根签名、计算管线状态、命令队列与命令列表，派发计算着色器，结果只落在本程序自建的 UAV 缓冲上，不绘制。`tex_cast_rtv` 建拆提交纹理、RTV 堆、回读缓冲与命令列表，清除与拷贝只落在本程序自建的离屏纹理与回读缓冲上；`tex_cast_bad` 只建一次资源；`tex_cast_bc` 建拆提交纹理、SRV 堆与 SRV，不提交命令。`tex_cpu` 与 `tex_cpu_shapes` 的写入只落在本程序自建的自定义堆上的纹理，写进去的是固定图样。`-gfx` 只建拆根签名与图形管线状态，不建队列、不提交命令、不绘制，建完即拆。`-draw` 建拆渲染目标、深度模板纹理、回读缓冲、顶点与索引缓冲、根签名、管线状态、队列与命令列表；绘制与清除只落在本程序自建的离屏纹理上，结果拷进本程序自建的回读缓冲，建完即拆。`-gsh` 建拆自定义堆、纹理、描述符堆、根签名、计算管线状态、命令队列与缓冲；其余五项另建拆根签名与图形管线状态，不建渲染目标资源、不建描述符、不建队列、不提交命令、不绘制，建完即拆。着色器写出的图样只落在本程序自建的纹理与 UAV 缓冲上。`-present` 建拆 DXGI 工厂、直接队列、命令分配器与命令列表、交换链与它的 `RTV` 堆；建立类三项不上屏，呈现类六项把固定的底色与一个移动的方块送屏（"探针的画面"），建完即拆。`-dflip` 建拆同样的对象；全屏窗口里的底色与一个移动的方块送屏（"探针的画面"第 3 条），建完即拆。`-cache` 建拆管线库、两份根签名、两份管线状态、命令队列、缓冲、描述符堆与回读缓冲，把库序列化到 `%TEMP%` 下的固定文件并读回；计算与绘制的输出只落在本程序自建的 UAV 缓冲、离屏纹理与回读缓冲上，建完即拆。`-share` 建拆共享堆、放置缓冲、提交缓冲与纹理、上传堆暂存、队列与命令对象，图样只写进本程序自建的对象；子进程在同一适配器上另建设备读回比对，父进程等子进程退出才释放，`share_caps` 与 `share_cross_adapter` 不起子进程；带 `-d3d11` 时另建拆 D3D11 设备与立即上下文（每项各建一副）、D3D11 纹理与暂存纹理、D3D12 的回读堆缓冲、直接队列与命令对象，图样只写进本程序自建的对象。带 `-rtpriv` 时另经 D3DKMT 在同一 LUID 的适配器上开一次适配器、建一个内核设备（整组跑完关掉），每个 NT 句柄经 `D3DKMTQueryResourceInfoFromNtHandle` 与 `D3DKMTOpenResourceFromNtHandle` 读回两级私有数据、随即经 `D3DKMTDestroyAllocation2` 关掉打开的资源，只读不写；`share_rtpriv_tex64` 建拆一张提交纹理与它的句柄，不写内容、不起子进程。`-sharefence` 建拆共享栅栏、共享提交缓冲、上传堆暂存、回读堆缓冲、队列与命令对象，互开两项另建拆 D3D11 设备、栅栏、缓冲、事件查询与一张本进程的完成栅栏；图样只写进本程序自建的对象，子进程在同一适配器上另建设备写共享缓冲，父进程发 1、读回并等子进程退出才释放，`fence_11_to_12`、`fence_12_to_11` 与 `fence_cross_adapter` 不起子进程。`-on12` 建拆直接队列、D3D11 设备与立即上下文、渲染目标与暂存纹理、UAV 与暂存缓冲、命令对象，绘制、清除与计算只落在本程序自建的离屏纹理与缓冲上，结果拷进本程序自建的暂存资源，建完即拆。
- `-fl` 只建拆设备、根签名、管线状态、离屏渲染目标与 UAV、回读缓冲、队列与命令对象；查询、建管线状态、绘制与读回只落在本程序自建的对象上，不建交换链，不把任何内容送屏。
- `-warp` 与 `-tex`、`-gfx`、`-fl`、`-draw`、`-qry`、`-indir`、`-pred`、`-istat`、`-input`、`-gts`、`-gsh`、`-ebar`、`-x12`、`-adv`、`-dbt`、`-sfb`、`-present`、`-dflip`、`-cache`、`-share`、`-sharefence` 或 `-on12` 同用时只测 WARP 适配器（电脑上的自测）。`-x12` 在电脑上只带 `-warp` 运行：不带 `-warp` 时进程崩在 `rpass_discard`，见"`-x12` 的步骤"。
- `-fl` 与其余任一子命令互斥；其它组与它同给时按参数错误处理（退出码 2）。
- `-rplayers` 与其余任一子命令及 `-core` 互斥，同给时按参数错误处理（退出码 2）；给 `-warp` 时只测 WARP 适配器。它只建拆设备、根签名、管线状态、计数缓冲、上传与回读缓冲、描述符堆、队列与命令对象，绘制只落在本程序自建的计数缓冲上，不建交换链，不把任何内容送屏。
- `-core` 与 `-gfx`、`-draw`、`-qry`、`-indir`、`-pred`、`-istat`、`-input`、`-gts`、`-gsh`、`-ebar`、`-x12`、`-adv`、`-dbt`、`-sfb`、`-present`、`-dflip`、`-cache`、`-share`、`-sharefence` 或 `-on12` 同用时整组打 `SKIP` 并写 `reason=core_level`：图形对象与交换链只能在 `11_0` 及以上的设备上建，`-core` 的写法对这二十组没有意义。
- `-agility <目录>` 与 `-agilityver <n>` 成对给出时，本程序的每一次建设备都经 `<目录>` 里的 D3D12 运行时，版本为 `<n>`：`D3D12GetInterface(CLSID_D3D12SDKConfiguration)` 取 `ID3D12SDKConfiguration1`，它的 `CreateDeviceFactory(<n>, <目录>)` 取 `ID3D12DeviceFactory`，再由工厂的 `CreateDevice` 建设备 [参考: ext-src/DirectX-Specs/d3d/IndependentDevices.md:116-120]。每个适配器在第一次为它建设备时写一行 `D12P-MEM a<序号> agility path=<目录> ver=<n> config_hr=0x<8 位> factory_hr=0x<8 位> device_hr=0x<8 位>`，没有走到的步骤写 `0x80004005`；指定的运行时装不上时按行里的返回值报告，不退回系统运行时（退回会让"指定的运行时没装"看起来像通过）。只给其中一个时按参数错误处理（退出码 2）。对每一组自己建设备的子命令都生效，`-agility` 不影响不建设备的 `-handletypes` 与 `-vpure`。
- `-mem` 的四个紧密放置对齐子测试依赖运行时的特性 54：步骤、输出行与期望值见[紧密放置对齐的测试](../../textures/tight-alignment/testing.md)的"开发板上的检查"一节。
- `-gfxloop <n>` 把 `gfx_loop` 的建拆次数改为 n（1～1000，缺省 200），只能与 `-gfx` 同用；不给 `-gfx`、不给 n 或 n 不在范围内时按参数错误处理（退出码 2，标准错误写出原因）。
- `-second` 只能与 `-cache` 同用：只做载入一半，库文件由前一次运行留下；单独给出时按参数错误处理（退出码 2）。
- `-adapter first|<高 32 位>:<低 32 位>` 只留一个适配器，`-coldcache` 在每个适配器第一次建出设备之后清空运行时替驱动保管的着色器缓存；两者对本模块各组都生效，写法与输出行见[探针：能力与计算的参考](../probe-compute/reference.md)的"命令行"一节。`-dbt -coldcache` 与随后不带 `-coldcache` 的第二次 `-dbt` 用来读驱动着色器缓存的冷、热两次计数。
- `-t <毫秒>` 只能与 `-share` 或 `-sharefence` 同用：改子进程的收割限时（1000～600000，缺省 60000），限时未退的子进程被终止、所在子测试判 `FAIL` 并写 `step=child_timeout`；单独给出或毫秒数不在范围内时按参数错误处理（退出码 2）。
- `-debuglayer` 只能与 `-sm6` 或访问 GPU 的视频组同用，与本模块的其余子命令同给时按参数错误处理（退出码 2）。与 `-sm6` 同用时，建设备之前打开 D3D12 调试层（缺 `d3d12SDKLayers.dll` 时打一行 `D12P-DBG debug_layer=unavailable ...` 继续运行），建设备之后与每个子项结束时把设备 `ID3D12InfoQueue` 里的消息逐条打 `D12P-DBG <严重级> <ID> <文字>` 并清空，格式与视频组相同（见[探针：D3D12 视频](../../../video/testing/d3d12probe-video/README.md)）。运行时在调用驱动之前拒绝的建管线状态，原因只出现在这些行里，驱动日志里没有对应的行。`-gsh` 在 `-warp` 下自行打开调试层，只打 `D12P-GSH a0 test=debug_layer` 一行，不排空消息。
- `-seconds <n>` 与 `-size <n>` 只给 `-dflip` 用；单独给出时按参数错误处理（退出码 2）。电脑上不运行铺满屏幕的 `-dflip`：自测一律带 `-size`，窗口不覆盖桌面。

## `-tex` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器。目标是硬件适配器（`DXGI_ADAPTER_FLAG_SOFTWARE` 为 0 的适配器）；给 `-warp` 时目标只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时与期间装载、卸载的 DLL）。
4. 建出设备时查询 `D3D12_FEATURE_FEATURE_LEVELS`，请求 `12_0`、`11_0`、`1_0_CORE` 与 `1_0_GENERIC` 四级，打印 `test=feature_levels` 行。运行时只对回答 `11_0` 及以上的设备收纹理资源，最高功能等级低于 `11_0` 时十五个子测试各打一行 `SKIP` 与等级；等级查询失败时无法判断运行时收不收纹理资源，十五个子测试各打一行 `SKIP` 与 `hr`。两种情况都释放设备，不做子测试。
5. 最高功能等级不低于 `11_0` 时依次运行十五个子测试，各打印明细行与一行 `TEST`（`tex_loop` 只打印明细行）：
   - `tex_fmt`：42 个格式各查一次 `FORMAT_SUPPORT`（`D3D12_FEATURE_FORMAT_SUPPORT`）与 `FORMAT_INFO`（`D3D12_FEATURE_FORMAT_INFO`）；8 个渲染目标格式在 1、2、4、8、16 采样下各查一次 `MULTISAMPLE_QUALITY_LEVELS`，质量档查询的 `Flags` 为 `NONE`。取值全部打印；某次查询失败时只写 `hr`、不写字段：失败时驱动可能未写入结构，写了会把垃圾当成结果。格式表覆盖四通道的 `R32G32B32A32_TYPELESS`、`R32G32B32A32_FLOAT`、`R16G16B16A16_FLOAT` 与 `R16G16B16A16_UNORM`、四个深度族、8～32 位各宽度的类型化格式、压缩格式 BC1～BC7、B5/B8 的四个格式与格式号 0。
   - `tex_alloc`：九种描述各调一次 `GetResourceAllocationInfo`：一维、二维、二维数组、三维、立方（二维纹理加 6 层）、15 级 mip（16384×16384）、4 采样（带渲染目标标志）、BC1 与带深度模板标志的 `R32_TYPELESS`；再各调一次请求 4 KiB 对齐的 64×64 小纹理与带渲染目标标志的同尺寸纹理，共打印 11 行。
   - `tex_create`：默认堆上九种提交纹理各建一次：一维、二维、二维数组、三维、立方、9 级 mip 链、BC1、`D32_FLOAT` 与 `D24_UNORM_S8_UINT`，建立即释放。再建三个大尺寸纹理，只打印 `hr`：16384×16384 的 `R8G8B8A8_UNORM` 与 `R32G32B32A32_FLOAT`、2048³ 的 `R8_UNORM`。另调两次 `GetCopyableFootprints`：256×256 `R8G8B8A8_UNORM` 的单 mip 与 9 级 mip 链，打印首个子资源的行距与行数、末个子资源的偏移与总字节数。
   - `tex_placed`：查 `D3D12_FEATURE_D3D12_OPTIONS` 的 `ResourceHeapTier`。层级 2 时建一个 `ALLOW_ALL_BUFFERS_AND_TEXTURES` 的堆，在其中放一个 64 KiB 缓冲、一张 256×256 `R8_UNORM` 纹理与一张同尺寸的渲染目标纹理，并在普通纹理的同一偏移再放一张普通纹理。层级 1 时缓冲、普通纹理与渲染目标纹理各用自己的堆：`ALLOW_ONLY_BUFFERS`、`ALLOW_ONLY_NON_RT_DS_TEXTURES`、`ALLOW_ONLY_RT_DS_TEXTURES`，同偏移的别名纹理放在普通纹理的堆里。堆与资源建完即拆。
   - `tex_msaa`：4、8 采样只判建出；2、16 采样按质量档判，质量档为 0 时建立须失败、不为 0 时须成功。四个采样数都是 256×256 的 `R8G8B8A8_UNORM` 渲染目标纹理；2、16 采样先查 `MULTISAMPLE_QUALITY_LEVELS`，四个采样数的质量档都打印。
   - `tex_cpu`：先查 `D3D12_FEATURE_ARCHITECTURE` 的 `UMA`；查询失败或不是 UMA 时打一行 `SKIP`，不做后面的步骤（自定义 L0 堆只在 UMA 架构上可用）。UMA 时在 `WRITE_BACK` 与 `WRITE_COMBINE` 两种页面属性的自定义 L0 堆上各建一张 256×256 `R8G8B8A8_UNORM` 的放置纹理；纹理描述用未知布局，堆只允许非渲染目标、非深度模板纹理。对每张纹理用 `GetCopyableFootprints` 取首个子资源的行距与行数，按行的有效字节写递增图样（`WriteToSubresource`），再读回（`ReadFromSubresource`）逐字节比对。两张纹理、两个堆建完即拆。
   - `tex_cpu_shapes`：UMA 条件与两种堆同 `tex_cpu`。每种页面属性各建四张 `R8G8B8A8_UNORM` 的放置纹理（未知布局，每张一个堆，堆按该描述的分配大小建出）：二维 64×64 3 级 mip（`mip2d_64x64_m3`，3 个子资源）、二维 64×64 数组 2 层（`array2d_64x64_l2`，2 个子资源）、三维 32×32×8（`tex3d_32x32x8`，1 个子资源、8 片）与一维 256（`tex1d_256`，1 个子资源）。用 `GetCopyableFootprints` 取每个子资源的行距、行数与片数，逐子资源 `WriteToSubresource` 写入图样 `(列 + 行 × 3 + 片 × 29 + 子资源号 × 91) & 0xff`，全部写完再逐子资源 `ReadFromSubresource` 读回，按每行的有效字节逐字节比对。先写完再读，子资源之间的地址有重叠时后写的会覆盖先写的，读回即可看出。
   - `tex_loop`：1024×1024 `R8G8B8A8_UNORM` 带完整 11 级 mip 链的提交纹理与放置纹理各建拆 200 次。放置纹理建在一个 `ALLOW_ONLY_NON_RT_DS_TEXTURES` 的默认堆上，堆按该描述的分配大小建出。循环前两种各建拆一次预热，之后取进程的句柄数与私有字节数，循环后再取一次；两次取值与建出次数只打印，不判定。
   - `tex_views`：在默认堆上建十种带视图标志的纹理并各建拆一次：一维、二维、二维数组（4 层）、三维、立方（二维纹理加 6 层）、9 级 mip 链、BC1、`D32_FLOAT`、`D24_UNORM_S8_UINT` 与 `R32_UINT`；前六种带 `ALLOW_RENDER_TARGET`，两个深度格式带 `ALLOW_DEPTH_STENCIL`，`R32_UINT` 带 `ALLOW_UNORDERED_ACCESS`。建两个 `CBV/SRV/UAV` 堆（各 13 个描述符，一个 CPU 侧、一个着色器可见）、一个 `RTV` 堆（5 个）与一个 `DSV` 堆（2 个）。同一份 13 个 SRV/UAV 描述写进两个 `CBV/SRV/UAV` 堆，RTV、DSV 只写进 CPU 侧的 `RTV`、`DSV` 堆（D3D12 不许着色器可见的 `RTV`、`DSV` 堆）。SRV 覆盖一维、二维、二维数组（层 1 起的 2 层）、三维、立方、BC1、`R32_FLOAT` 取样的 `D32_FLOAT` 与 `D24_UNORM_S8_UINT` 的深度、模板两个平面切片；二维 SRV 的分量映射是 R=1、G=2、B=3、A=0，另有两个二维 SRV 的分量映射全强制 0 与全强制 1；9 级 mip 链的 SRV 取 mip 2 起的 3 级，UAV 是二维 `R32_UINT` 的 mip 0。RTV 覆盖一维、mip 2 的二维、层 1 起的 2 层二维数组、三维与立方的 6 层；DSV 是 `D32_FLOAT` 与 `D24_UNORM_S8_UINT` 各一张。写完把 13 个描述符从 CPU 侧堆 `CopyDescriptorsSimple` 到着色器可见堆一次，再核对设备未移除。
   - `tex_sampler`：查 `D3D12_FEATURE_SHADER_MODEL` 的最高着色器模型，建一个 24 个描述符的着色器可见采样器堆。写 12 个过滤采样器（八种点与线性的组合、`MIN_MAG_ANISOTROPIC_MIP_POINT`、`ANISOTROPIC`、`COMPARISON_MIN_MAG_MIP_LINEAR` 与 `COMPARISON_ANISOTROPIC`，比较过滤的 `ComparisonFunc` 为 `LESS`，各向异性过滤的 `MaxAnisotropy` 为 4）；五种寻址各一个（`WRAP`、`MIRROR`、`CLAMP`、`BORDER`、`MIRROR_ONCE`，过滤为三线性）；一个比较采样器（`COMPARISON_MIN_MAG_MIP_LINEAR`，`ComparisonFunc` 为 `LESS_EQUAL`）；一个各向异性 16 的采样器；一个浮点边框色的采样器（三个轴都 `BORDER`，边框色 1.0、0.5、0.25、0.0）；最高着色器模型为 6.7 且取到 `ID3D12Device11` 时再写一个整数边框色的采样器（边框色 0、0、0、1，`Flags` 为 `UINT_BORDER_COLOR`），否则该采样器打印 `SKIP` 与模型、接口的 `hr`，不计入判定。`SDK` 与 `DDI` 头没有单独的整数边框色能力位，微软要求着色器模型 6.7 且 `ID3D12Device11`，这也是上面两条条件的由来。最后序列化并建一个 1.0 版根签名，带两个静态采样器：各向异性 16 的 `WRAP` 与比较的 `BORDER`（边框色 `OPAQUE_WHITE`）。写采样器与建根签名之后核对设备未移除。
   - `tex_minlod`：UMA 条件同 `tex_cpu`。在自定义 L0、`WRITE_BACK` 堆上建一张 4×4、三级 mip 的 `R8G8B8A8_UNORM` 放置纹理，用 `WriteToSubresource` 把三级各填一种颜色（`0xff332211`、`0xff665544`、`0xff998877`，按 R、G、B、A 字节）。着色器取 `-gsh` 组的 `cs_tex_minlod`（两张 SRV `t0`、`t1`，表内采样器 `s0`，在纹理中心 `SampleLevel(0)`，打包成 R、G、B、A 字节写进原始 UAV 的两个双字）。两个采样器的过滤都是 `MIN_MAG_POINT_MIP_LINEAR`，`MinLOD` 分别为 0 与 2。四轮派发在一张命令列表里依次录制，每轮的 UAV 视图指向输出缓冲的两个双字：采样器 0 配资源值 {0, 1} 与 {1.5, 1.5}，采样器 2 配 {0, 1} 与 {1.5, 1.5}，覆盖资源值 0、1、1.5 与采样器值 0、2 的六种组合。有效 LOD 取 max(资源值, 采样器值)：0 得第 0 级、1 得第 1 级、1.5 得第 1 级与第 2 级各半的混合色、2 得第 2 级。混合色逐字节容差 2，其余逐字节相等。
   - `tex_cast_caps`：查 `D3D12_FEATURE_D3D12_OPTIONS12` 的 `RelaxedFormatCastingSupported` 与 `D3D12_FEATURE_D3D12_OPTIONS3` 的 `CastingFullyTypedFormatSupported`，两个取值都打印；前者为 1 时通过。
   - `tex_cast_rtv`：默认堆上三张 64×64 的 `R8G8B8A8_UNORM` 渲染目标，都用 `ID3D12Device10::CreateCommittedResource3` 建（初始布局 `COMMON`），可转换格式表分别为 `{R32_UINT}`（`list=r32`）、`{R8G8B8A8_UINT}`（`list=uint`）与 `{R8G8B8A8_UINT, R32_UINT}`（`list=both`）。建一个 `RTV` 堆，按表内每个格式建 RTV 并 `ClearRenderTargetView`：`R32_UINT` 清 0x11223340、`R8G8B8A8_UINT` 清 (1,2,3,4)；随后再按资源格式清一次 (1.0,0.25,0.75,0.0)。每次清除后把整张 `CopyTextureRegion` 到 16384 字节的回读缓冲（行距 256、64 行），按 64×64 个像素逐个与期望字节比对。期望字节按内存次序是 `40 33 22 11`、`01 02 03 04`、`ff 40 bf 00`。
   - `tex_cast_bad`：`R8G8B8A8_UNORM` 64×64 带表 `{R16_UINT}`（元素 2 字节，与资源格式的 4 字节不同），`CreateCommittedResource3` 须回 `E_INVALIDARG`（`0x80070057`）。
   - `tex_cast_bc`：默认堆上 `BC1_UNORM` 256×256、一级 mip 的提交资源（不带 `DENY_SHADER_RESOURCE`，可建 SRV），表 `{R32G32_UINT}`；建成后建一个 `R32G32_UINT`、一级 mip 的 SRV，`GetDeviceRemovedReason` 为 `S_OK` 时通过。本项不加着色器，也不读回像素。
   - 后三项先查一次 `D3D12_FEATURE_D3D12_OPTIONS12`：`RelaxedFormatCastingSupported` 为 0 时各打一行 `TEST <测试名> SKIP a<序号> reason=relaxed_casting_0`；查询失败时各打一行 `SKIP` 与 `reason=options12_hr=0x<8 位>`。两种情况都不计入 `pass` 与 `fail`。
6. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 多重采样描述带渲染目标标志：D3D12 规定多重采样纹理须带 `ALLOW_RENDER_TARGET` 或 `DENY_SHADER_RESOURCE` 标志；不带时运行时拒绝描述。`tex_msaa` 的四个采样数都带 `ALLOW_RENDER_TARGET`。
- `tex_cpu` 的纹理描述用未知布局：电脑实测 WARP 对 `ROW_MAJOR` 的放置纹理返回 `E_INVALIDARG`，对未知布局的同一描述建出。CPU 可见堆上的纹理按驱动回答的线性布局读写。
- `tex_cpu_shapes` 覆盖运行时按子资源换算地址的几种情形：mip 的偏移、层的偏移、三维的片距与只有一行的一维。图样含子资源号，两个子资源落在同一地址时读回不一致。
- `tex_cpu` 在不是 UMA 的架构上打 `SKIP`：自定义 L0 堆的 CPU 页属性与内存池 L0 要求显存与系统内存同一地址空间。架构查询失败时同样跳过，因为无法判断能不能建这种堆。
- 立方纹理在资源描述里没有单独的维度：立方纹理是二维纹理加 6 层，布局与分配与同尺寸的二维数组相同。
- `tex_cast_rtv` 的 `R32_UINT` 清除值取 0x11223340 而非 0x11223344：`ClearRenderTargetView` 的颜色参数是四个浮点分量，整数格式按数值换算（本驱动的清除入口按每通道位宽钳位并截断），0x11223344 不是单精度浮点能精确表示的值，写完读回是 0x11223340。`R8G8B8A8_UINT` 与 `R8G8B8A8_UNORM` 的清除值都能精确表示。
- 明细行的前缀是 `D12P-TEX`。行格式：
  - `test=feature_levels`：`a<序号> test=feature_levels hr=0x<8 位> max=0x<等级>`。
  - `tex_fmt` 的格式行：`a<序号> test=tex_fmt format=<格式号> name=<DXGI 格式名> support_hr=0x<8 位> support1=0x<位> support2=0x<位> info_hr=0x<8 位> planes=<平面数>`。对应查询失败时不写 `support1`、`support2` 或 `planes`。
  - `tex_fmt` 的多重采样行：`a<序号> test=tex_fmt msaa format=<格式号> name=<DXGI 格式名> count=<采样数> hr=0x<8 位> quality=<质量档数>`。查询失败时不写 `quality`。
  - `tex_alloc` 的分配行：`a<序号> test=tex_alloc kind=<1d|2d|2d_array|3d|cube|mips15|msaa4|bc1|ds_r32|small|small_rt> format=<DXGI 格式名> requested_align=<请求对齐> size=<字节> align=<对齐>`。运行时拒绝描述时 `size` 为全 1。
  - `tex_create` 的提交行：`a<序号> test=tex_create kind=<1d|2d|2d_array|3d|cube|mips9|bc1|d32|d24s8|large_2d_rgba8|large_2d_rgba32f|large_3d_r8> format=<DXGI 格式名> width=<宽> height=<高> depth=<深或层> mips=<mip 数> samples=<采样数> judged=<0 或 1> hr=0x<8 位>`。
  - `tex_create` 的拷贝布局行：`a<序号> test=tex_create footprints=<2d_rgba8_256_1mip|2d_rgba8_256_9mip> subres=<子资源数> first_row_pitch=<字节> first_rows=<行数> last_offset=<字节> last_row_pitch=<字节> last_rows=<行数> total=<字节>`。
  - `tex_placed` 的能力行：`a<序号> test=tex_placed opts_hr=0x<8 位> tier=<层级>`。查询失败时 `tier` 为 0。
  - `tex_placed` 的堆行：`a<序号> test=tex_placed heap=<all|buffers|non_rt_ds|rt_ds> flags=0x<位> size=<字节> hr=0x<8 位>`。
  - `tex_placed` 的资源行：`a<序号> test=tex_placed kind=<buffer|texture|rt_texture|alias_texture> heap=<堆名> offset=<字节> hr=0x<8 位>`。
  - `tex_msaa` 的行：`a<序号> test=tex_msaa count=<采样数> quality_hr=0x<8 位> quality=<质量档数> create_hr=0x<8 位>`。质量档查询失败时不写 `quality`。
  - `tex_cpu` 的架构行：`a<序号> test=tex_cpu arch_hr=0x<8 位> uma=<0 或 1>`。查询失败时 `uma` 为 0。
  - `tex_cpu` 的分配行：`a<序号> test=tex_cpu size=<字节> align=<对齐> row_pitch=<字节> rows=<行数> row_bytes=<字节> plane=<字节>`。取值来自 `GetResourceAllocationInfo` 与 `GetCopyableFootprints`。
  - `tex_cpu` 的每种页面属性一行：`a<序号> test=tex_cpu page=<write_back|write_combine> heap_hr=0x<8 位> create_hr=0x<8 位> write_hr=0x<8 位> read_hr=0x<8 位> mismatch=<字节数>`。`mismatch` 是读回与写入的图样在每行有效字节内不一致的字节数。
  - `tex_cpu_shapes` 的每种页面属性、每种形状一行：`a<序号> test=tex_cpu_shapes page=<write_back|write_combine> shape=<形状名> size=<字节> align=<对齐> subresources=<个数> heap_hr=0x<8 位> create_hr=0x<8 位> write_hr=0x<8 位> read_hr=0x<8 位> mismatch=[<各子资源的字节数>]`。`write_hr` 与 `read_hr` 是第一个失败的调用的返回值，全部成功时为 0；`mismatch` 按子资源号逗号分隔。
  - `tex_loop` 的行：`a<序号> test=tex_loop n=<次数> committed=<建出次数> placed=<建出次数> heap_hr=0x<8 位> size=<字节> align=<对齐> handles=<前>-><后> private_bytes=<前>-><后>`。
  - `tex_views` 的资源行：`a<序号> test=tex_views kind=<1d|2d|2d_array|3d|cube|mips9|bc1|d32|d24s8|r32uint> format=<DXGI 格式名> width=<宽> height=<高> depth=<深或层> mips=<mip 数> hr=0x<8 位>`。
  - `tex_views` 的堆行：`a<序号> test=tex_views heap=<cpu_views|shader_views|rtv|dsv> type=<堆类型> [vis=shader] count=<描述符数> hr=0x<8 位>`。着色器可见堆另写 `vis=shader`。
  - `tex_views` 的视图行：`a<序号> test=tex_views view=<srv_1d|srv_2d|srv_2d_mip|srv_2d_array|srv_3d|srv_cube|srv_bc1|srv_d32|srv_d24_plane0|srv_d24_plane1|srv_2d_zero|srv_2d_one|uav_2d|rtv_1d|rtv_2d_mip|rtv_2d_array|rtv_3d|rtv_cube|dsv_d32|dsv_d24> dimension=<维度> slot=<槽位> ...`。后半段按视图写 `mip=`、`levels=`、`first_layer=`、`layers=`、`plane=`、`first_w=`、`depth=`、`mapping=` 或 `format=` 中适用的几项。
  - `tex_views` 的拷贝行：`a<序号> test=tex_views op=copy_simple descriptors=<个数> from=cpu_views to=shader_views type=cbv_srv_uav`。
  - `tex_views` 的收尾行：`a<序号> test=tex_views views=<SRV 与 UAV 数> rtv=<RTV 数> dsv=<DSV 数> removed=0x<8 位>`。
  - `tex_sampler` 的着色器模型行：`a<序号> test=tex_sampler shader_model_hr=0x<8 位> model=0x<模型>`。查询失败时 `model` 为 0。
  - `tex_sampler` 的堆行：`a<序号> test=tex_sampler heap=sampler type=sampler vis=shader count=<描述符数> hr=0x<8 位>`。
  - `tex_sampler` 的过滤行：`a<序号> test=tex_sampler kind=filter slot=<槽位> filter=<过滤名> value=0x<枚举值> address=clamp aniso=<最大各向异性> compare=<比较函数>`。
  - `tex_sampler` 的寻址行：`a<序号> test=tex_sampler kind=address slot=<槽位> address_u=<寻址> address_v=<寻址> address_w=<寻址> value=0x<枚举值>`。
  - `tex_sampler` 的比较行：`a<序号> test=tex_sampler kind=comparison slot=<槽位> filter=<过滤名> compare=<比较函数>`。
  - `tex_sampler` 的各向异性行：`a<序号> test=tex_sampler kind=aniso slot=<槽位> filter=<过滤名> aniso=<最大各向异性>`。
  - `tex_sampler` 的浮点边框色行：`a<序号> test=tex_sampler kind=border_float slot=<槽位> address=border border=<四个分量>`。
  - `tex_sampler` 的整数边框色行：`a<序号> test=tex_sampler kind=border_uint slot=<槽位> address=border border=<四个分量> flags=0x<位>`；不支持时打 `a<序号> test=tex_sampler kind=border_uint SKIP shader_model_hr=0x<8 位> model=0x<模型> device11_hr=0x<8 位>`。
  - `tex_sampler` 的根签名行：`a<序号> test=tex_sampler root_signature serialize_hr=0x<8 位> create_hr=0x<8 位> static_samplers=<个数>`。
  - `tex_sampler` 的收尾行：`a<序号> test=tex_sampler samplers=<写入个数> root_signature=<created|none> removed=0x<8 位>`。
- `tex_minlod` 的每个组合一行：`a<序号> test=tex_minlod round=<轮> view=<0 或 1> ResourceMinLODClamp=<值> MinLOD=<值> got=0x<8 位> want=0x<8 位> tol=<容差> <match|MISMATCH>`。
- `tex_cast_caps` 的行：`a<序号> test=tex_cast_caps opt12_hr=0x<8 位> relaxed=<0 或 1> opt3_hr=0x<8 位> fully_typed=<0 或 1>`。对应查询失败时该取值写 0。
- `tex_cast_rtv` 的资源行：`a<序号> test=tex_cast_rtv list=<r32|uint|both> resource_hr=0x<8 位> formats=<表项数>`。
- `tex_cast_rtv` 的回读缓冲行：`a<序号> test=tex_cast_rtv list=<r32|uint|both> readback_hr=0x<8 位> row_pitch=<字节> rows=<行数> total=<字节>`。
- `tex_cast_rtv` 的每次清除一行：`a<序号> test=tex_cast_rtv list=<r32|uint|both> view=<DXGI 格式名> bytes=<第一个像素的 4 个字节，空格分隔> bad=<不符的像素数>`。`view` 是本次 RTV 的格式，每张纹理的最后一次是资源格式 `R8G8B8A8_UNORM`。
- `tex_cast_bad` 的行：`a<序号> test=tex_cast_bad format=R8G8B8A8_UNORM list=R16_UINT hr=0x<8 位>`。
- `tex_cast_bc` 的行：`a<序号> test=tex_cast_bc format=BC1_UNORM list=R32G32_UINT srv=R32G32_UINT hr=0x<8 位> srv_heap_hr=0x<8 位> removed=0x<8 位>`。
- 建不成设备时不做子测试：十五个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`，不计入 `pass` 与 `fail`。`tex_cpu` 不是 UMA 时另打一行 `TEST tex_cpu SKIP a<序号> uma=0`（架构查询失败时为 `arch_hr=0x<8 位>`），同样不计入；`tex_cpu_shapes` 与 `tex_minlod` 同样另打 `TEST <测试名> SKIP a<序号> uma=0`。`tex_sampler` 的整数边框色在着色器模型低于 6.7 或取不到 `ID3D12Device11` 时打一行明细 `SKIP`，本子测试仍按其余部分判定。`tex_cast_rtv`、`tex_cast_bad` 与 `tex_cast_bc` 在运行时不支持可转换格式时各打一行 `SKIP` 与 `reason=relaxed_casting_0`，查不到能力时写 `reason=options12_hr=0x<8 位>`。

## `-gfx` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器。目标是硬件适配器（`DXGI_ADAPTER_FLAG_SOFTWARE` 为 0 的适配器）；给 `-warp` 时目标只有 WARP 适配器。打印 `D12P-ADAPTER` 行；不是 `-warp` 时软件适配器不测。
3. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行（`fl=11_0`，含耗时与期间装载、卸载的 DLL）。图形对象不能在核心级设备上建，因此本组的设备不用其它组的 `1_0_CORE`。
   - 建不成设备时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时六项各打一行 `SKIP`，行末写 `reason=core_level`；否则六项各打一行 `SKIP` 与 `D3D12CreateDevice` 的返回值。两种情况都不判定、不计入 `pass` 与 `fail`。
4. 建出设备时查一次能力，打印 `test=feature_levels` 与 `D12P-DEV a<序号> caps …` 两行（字段与其它组相同）。`core=1`（适配器最高只到核心级，或给了 `-core`）时六项各打一行 `SKIP`，行末写 `reason=core_level`，释放设备，不建任何图形对象。
5. 依次运行六项子测试，各打印明细行与一行 `TEST`。每一项开始前查 `GetDeviceRemovedReason`，设备已被移除时写一行 `D12P-DEV … device removed by <上一项> reason=0x…`，释放旧设备并按同一个适配器重建一台 `11_0` 设备（`D12P-DEV … device recreated for <本项> refs=… fl=11_0 hr=… removed=… us=…`），重查能力后运行；换不出设备时本项记 `FAIL`。换设备的规则与其它组的运行器相同（见[探针：能力与计算](../probe-compute/README.md)的"子测试的运行与换设备"），区别只有新设备建在 `11_0` 上。`gfx_reject` 另在每一项开始前换一台新设备，写法相同，`recreated for` 后写 `gfx_reject/<项>`。
   - `gfx_internal`：照运行时在 `11_0` 设备上建内部图形管线用的参数建一份：1.2 版、0 个参数、0 个静态采样器的根签名；没有输入、只输出 `SV_Position` 的顶点着色器；三种缺省状态；`SampleMask` 为 0；点拓扑；没有渲染目标与深度（`NumRenderTargets` 为 0、`DSVFormat` 为 `UNKNOWN`）；`SampleDesc` 为 1/0；`NodeMask` 为 1；没有输入布局。建成且设备未移除为通过。这一份与运行时建设备时建的内部图形管线同参数，是开发板 `11_0` 上第一条必须建成的管线。
   - `gfx_vs_ps`：没有输入的顶点着色器加输出常量颜色的像素，一个 `R8G8B8A8_UNORM` 渲染目标，三角拓扑。
   - `gfx_input`：两元素的输入布局，`POSITION` 在输入槽 0、`R32G32B32_FLOAT`、偏移 0，`TEXCOORD` 在输入槽 1、`R32G32_FLOAT`、偏移 `APPEND_ALIGNED_ELEMENT`，两个都是每顶点数据；顶点把 `POSITION` 送 `SV_Position`、把 `TEXCOORD` 传给像素，像素读插值后的 `TEXCOORD`。这一份的根签名同样是 0 个参数，另带 `ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT`：顶点着色器读应用提供的顶点数据时运行时要这个标志，缺了回 `E_INVALIDARG`。像素同时声明 `SV_Position`：运行时的阶段链接按输入寄存器与顶点输出的寄存器对位（顶点的用户在寄存器 1、像素的用户在寄存器 0），只声明 `TEXCOORD` 时运行时回 `E_INVALIDARG`（电脑上 WARP 实测）。
   - `gfx_states`：三份管线状态各建一次。`blend`：`IndependentBlendEnable` 为真，8 个渲染目标各有自己的混合，第 0 个是 `SRC_ALPHA` / `INV_SRC_ALPHA`、颜色与 alpha 都用 `ADD`；第 1、2 个用两种非双源的混合，颜色与 alpha 各用一种运算：第 1 个颜色 `ONE` / `ONE` / `ADD`、alpha `ONE` / `ONE` / `MAX`，第 2 个颜色 `SRC_ALPHA_SAT` / `ONE` / `MIN`、alpha `INV_SRC_ALPHA` / `SRC_ALPHA` / `ADD`。`raster`：线框、正面剔除、深度偏移（`DepthBias` 1000、`SlopeScaledDepthBias` 2.0、`DepthBiasClamp` 1.0），带 `D24_UNORM_S8_UINT` 的深度。`depth`：深度只读（写掩码 0）、比较 `GREATER_EQUAL`，模板开且正反面的比较与操作不同（正面 `INCR_SAT` / `REPLACE` / `ALWAYS`，背面 `ZERO` / `DECR_SAT` / `INVERT` / `NOT_EQUAL`），带 `D24_UNORM_S8_UINT` 的深度。三份都建成且设备未移除为通过。
   - `gfx_reject`：三项各一次，次序固定。1. 带几何着色器：三角输入、原样输出的几何着色器，空根签名，三角拓扑，没有渲染目标。2. 读 `SV_RenderTargetArrayIndex` 的像素着色器：像素段读渲染目标数组下标，空根签名，三角拓扑，一个渲染目标。3. 不受支持的渲染目标格式：`BC1_UNORM`（格式 71，块压缩格式；本驱动对它的格式支持回答 1002 是 `0x4001`，没有渲染目标位 `0x2`），空根签名，三角拓扑，一个渲染目标。每一项在一台新设备上运行：驱动拒绝管线状态时，不论返回 `E_INVALIDARG` 还是 `E_NOTIMPL`，运行时都以 `DXGI_ERROR_DRIVER_INTERNAL_ERROR`（`0x887a0020`）移除设备，同一台设备上的后续调用都回 `DXGI_ERROR_DEVICE_REMOVED`（`0x887a0005`）。三项都只核对调用返回、打印 `hr` 与 `removed`，返回码按下表的期望比对；WARP 上建成的项与本驱动拒绝之后的设备移除都不判成失败。
   - `gfx_loop`：`gfx_vs_ps` 的一份先建拆一次预热（第 0 次），再建拆 n 次；n 缺省 200，`-gfxloop <n>` 改为 1～1000 中的值。取读数的时刻：预热之前（`pre`）、预热之后（`0`），第 1、10、50、100、200、400、600、800、1000 次之后中不超过 n 的各次；n 不在其中时另取第 n 次之后的一份。缺省 200 次共 7 份读数，1000 次共 11 份。每份读数取进程的句柄数、按类型的句柄计数、线程数、私有字节数与自进程创建起的毫秒数，并列出与上一份相比新出现的线程及其起始地址所在的模块。
     - 判定以第 10 次之后的读数为基准，相邻两份读数之间为一段：基准之后的各段里，句柄数超过自基准起的最大值（创新高）的段至多一段，且 `ok` 等于 n，为通过；两段及以上创新高为失败。第 10 次之前的增长、线程数与私有字节数只打印。n 小于 10 时基准是最后一份，句柄不判。
     - 允许一段创新高的原因：x64 探针（ARM64 上经 x64 仿真运行）在每个进程里恰好多出一次 6 个句柄，类型差为 `Event+5,ALPC_Port-2,Thread+3`，出现在驱动日志里本进程第一次建设备之后约 19～35 秒，与建拆次数无关，落在哪一个适配器、哪一段读数之间不定。开发板实测：7 个进程里每个进程都只多一次；有的落在第一个适配器的循环里（第二个适配器从 211 起不变），有的落在第二个适配器的第 100～200 次之间，有一个落在两个适配器的循环之间（两个循环都不增长，第二个从 211 起）；ARM64 探针两个适配器都不增长（`178->178`）；驱动日志每次拆设备时 `unreleased after teardown` 的各项计数都为 0。泄漏随建拆次数增加，在其后的每一段里都创新高：1000 次一档在第 10 次之后有 7 段，按每 200 次至少多 1 个句柄的速度泄漏时至少 4 段创新高。以固定的次数（例如第 200 次之后）为基准不能区分两者：一次性的增长落在基准之后时也会判成失败。
     - 电脑上（x64，WARP 与四个硬件适配器）缺省 200 次与 1000 次两档的各份读数都相同，没有新线程。
     - 新出现的线程：每份读数先取本进程的线程表（`CreateToolhelp32Snapshot` 的 `TH32CS_SNAPTHREAD`，按本进程的 ID 过滤 [SDK: um/tlhelp32.h:55,212-221]），按类型统计句柄时另记类型为 `Thread` 的句柄与其线程 ID（`GetThreadId`）。与上一份比，线程表里新出现的线程与新开的线程句柄所指的线程都列出。起始地址取 `NtQueryInformationThread` 的 `ThreadQuerySetWin32StartAddress`（信息类 9 [SDK: km/ntddk.h:5499]；用户态 SDK 的枚举不列这一项 [SDK: um/winternl.h:361-364]），先用本进程持有的句柄，权限不够时用 `OpenThread` 开一个只查询的句柄、查完即关；地址所在的模块用 `GetModuleHandleExW` 的 `GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS` 取 [SDK: um/libloaderapi.h:258-259]。起始地址是建线程时交给系统的入口：系统线程池的工作线程落在 `ntdll.dll`，经 C 运行库（`_beginthreadex`）建的线程落在运行库所在的模块（静态链接时是调用者自己的模块），不一定是调用者的模块。取读数的各步不留下句柄：线程表的快照句柄与只查询的线程句柄都在取句柄数之前关闭。
     - 按类型的句柄计数：句柄值是 4 的倍数，从 4 起逐个用 `GetHandleInformation` 试出本进程打开的句柄，再用 `NtQueryObject` 的 `ObjectTypeInformation` 取类型名 [SDK: um/winternl.h:413,430-436]；找到的句柄数到 `GetProcessHandleCount` 的值即停。类型名里的空格写成下划线（`ALPC_Port`）。
6. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-GFX`。行格式：
  - `test=feature_levels`：`a<序号> test=feature_levels hr=0x<8 位> max=0x<等级>`。
  - 根签名的行：`a<序号> test=<子测试名> [item=<项>] stage=<serialize|create> hr=0x<8 位>`。
  - 管线状态的行：`a<序号> test=<子测试名> [item=<项>] shader=<顶点>[,<像素>][,<几何>] stage=pso hr=0x<8 位> removed=0x<8 位>`。`removed` 是建完之后 `GetDeviceRemovedReason` 的返回值。`item` 只出现在 `gfx_states` 的 `blend`、`raster`、`depth` 与 `gfx_reject` 的三项上。
  - `gfx_loop` 有四行：
    - 读数行：`a<序号> test=gfx_loop readings at=<各份的标名> handles=<各份的值> typed=<各份的值> threads=<各份的值> private_bytes=<各份的值> ms=<各份的值>`。各组值按 `at` 的顺序，以逗号分隔；缺省 200 次时 `at=pre,0,1,10,50,100,200`，1000 次时 `at=pre,0,1,10,50,100,200,400,600,800,1000`。`typed` 是按类型统计时找到的句柄数，与同一时刻的 `handles` 相等时类型差是完整的；扫描途中别的线程开关句柄时会少几个。`threads` 是本进程的线程数，`ms` 是自进程创建起的毫秒数，用于与开发板驱动日志的时刻对照。
    - 类型差行：`a<序号> test=gfx_loop type_diff <前>-><后>=<差> …`，相邻两份读数各一段，例如 `pre->0=<差> 0->1=<差> … 100->200=<差>`。`<差>` 写成 `<类型名>+<个数>` 或 `<类型名>-<个数>`，多个类型以逗号分隔，例如 `Thread+4,Event+2`；没有差时写 `none`。
    - 新线程行：`a<序号> test=gfx_loop new_threads <前>-><后>=<线程> …`，分段与类型差行相同。`<线程>` 是这一段里新出现的线程，每个写成 `<线程 ID>:<起始地址>:<状态>`，以逗号分隔；没有时写 `none`；一段多于 8 个时写前 8 个，再写 `+<余下个数>more`。`<起始地址>` 是 `<模块名>+0x<偏移>`；不在已装载的模块里时是 `0x<地址>`；取不到时是 `?0x<NTSTATUS>`（没有可用的句柄时是 `?`）。`<状态>` 由 `+` 连接：`new`（上一份读数时还没有这个线程）或 `old`（已在，只是新开了句柄）；`run`（这一份读数时还在运行）或 `gone`（已退出，只剩句柄）；末尾的 `h` 表示本进程在这一段里新开了它的句柄。句柄没有查询权限、取不到线程 ID 时写成 `0:<起始地址>:noaccess+h`。
    - 结果行：`a<序号> test=gfx_loop n=<次数> ok=<建出次数> [first_fail=<序号>:0x<8 位>] base=10 handles=<第 10 次之后>-><最后一份> warmup_handles=<预热之前>-><第 10 次之后> grew=<创新高的段> private_bytes=<第 10 次之后>-><最后一份>`。`<创新高的段>` 写成 `<前>-><后>:+<超出此前最大值的个数>`，多段以逗号分隔，没有时写 `none`。n 小于 10 时 `base` 是最后一份的标名。
- `gfx_internal` 的 `NodeMask` 为 1，与运行时的内部图形管线相同；其余各份为 0（单 GPU 的 API 值，运行时再写成驱动看到的节点位）。
- `gfx_internal`、`gfx_vs_ps`、`gfx_states`、`gfx_loop` 与 `gfx_reject` 的三项用 1.2 版、0 个参数、标志为 0 的根签名，与运行时的内部根签名相同；`gfx_input` 的一份只多 `ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT` 标志。

### `gfx_reject` 各项的期望返回码

`gfx_reject` 只核对调用返回、打印 `hr` 与 `removed`，不把返回码判成失败：WARP 与本驱动对这三项的回答不同，上板时按下表比对。驱动回给运行时的返回码不传到应用：运行时收到驱动的拒绝后移除设备，应用得到的是 `hr=0x887a0005`、`removed=0x887a0020`。判据因此是驱动日志里这一项的拒绝原因行。

| 项 | 电脑上的 WARP 实测 | 本驱动 `11_0` 的期望 | 驱动日志的拒绝原因行（判据） | 依据 |
|---|---|---|---|---|
| `geometry` | `S_OK`（建成） | 拒绝、设备被移除：`hr=0x887a0005 removed=0x887a0020` | `pfnCreatePipelineState: graphics pipeline state <地址> rejected: hGeometryShader=<地址> set, only the vertex and pixel stages are implemented, …, return 0x80004001`（开发板实测） | 几何阶段不在本段，管线的拒绝表把几何着色器句柄非空列为 `E_NOTIMPL`（[图形 PSO](../../gfx-pipelines/graphics-pso/reference.md)） |
| `rta_array_index` | `E_INVALIDARG`（`0x80070057`） | 运行时一侧拒绝、设备未移除：`hr=0x80070057 removed=0x00000000`（开发板实测，与 WARP 相同） | 没有：运行时没有调到驱动的 `pfnCreatePipelineState`（开发板实测，驱动日志里没有这一项的行） | 运行时在交给驱动之前拒绝，原因与 WARP 相同：像素段读 `SV_RenderTargetArrayIndex` 而管线只有一个非数组的渲染目标 [推断]。驱动一侧的像素系统值白名单同样把这个像素输入列为拒绝项（[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)的系统值表），这一项走不到 |
| `rt_format` | `S_OK`（建成） | 拒绝、设备被移除：`hr=0x887a0005 removed=0x887a0020` | `pfnCreatePipelineState: graphics pipeline state <地址> rejected: render target 0 format 71 is not supported as a render target (pipe format <取值>, optimal tiling features 0x<取值>), …, return 0x80070057; nothing is translated and no count changes`（未上板，按管线的拒绝表推定） | 渲染目标格式没有颜色附件位，管线的拒绝表列为 `E_INVALIDARG`（[图形 PSO](../../gfx-pipelines/graphics-pso/reference.md)）。运行时建管线状态时不按格式支持核对渲染目标格式（WARP 实测建成），这一项因此走到驱动 |

- WARP 在建管线状态时不核对 `geometry` 与 `rt_format`，两项都能建成；`rta_array_index` 在 WARP 与开发板上都由运行时拒绝（`E_INVALIDARG`，设备未移除），原因是渲染目标形状。本驱动拒绝 `geometry` 与 `rt_format` 两项。每项各在一台新设备上运行，前一项的设备移除不影响后一项：三项的 `D12P-DEV … recreated for gfx_reject/<项>` 行都是 `refs=0 … hr=0x00000000 removed=0x00000000`，根签名行都是 `hr=0x00000000`。
- `rt_format` 不用 `R32G32B32_FLOAT`（格式 6）：本驱动对格式 6 的格式支持回答是 `0x2471f`，含渲染目标位，开发板上这样一份管线状态建成（`stage=pso hr=0x00000000`，与 WARP 相同，开发板实测），测不到拒绝路径。
- 开发板上核心级与 `1_0_CORE` 的设备无法创建图形对象，本组整组打 `SKIP`；`RK_D3D12_LEVEL=11_0` 时才运行六项。

## `-draw` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器。目标是硬件适配器（`DXGI_ADAPTER_FLAG_SOFTWARE` 为 0 的适配器）；给 `-warp` 时目标只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行（`fl=11_0`，含耗时与期间装载、卸载的 DLL）。本组与 `-gfx` 共用运行器，因此建设备、能力行与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）。
   - 建不成设备时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时二十项各打一行 `SKIP`，行末写 `reason=core_level`；否则二十项各打一行 `SKIP` 与 `D3D12CreateDevice` 的返回值。两种情况都不判定、不计入 `pass` 与 `fail`。
4. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时二十一项各打一行 `SKIP`，行末写 `reason=core_level`，释放设备，不建任何绘制对象。
5. 依次运行二十一项子测试，各打印建立行、运行行与一行 `TEST`（`draw_bundle_create` 在不是 WARP 的适配器上不打印 `TEST`）。每一项开始前查 `GetDeviceRemovedReason`，换设备的规则与 `-gfx` 相同。
   - 公共做法（`draw_tcopy`、`draw_tcopy_bc` 与 `draw_rcopy` 除外，见这三项）：建一张 64×64 的 `R8G8B8A8_UNORM` 提交纹理（带 `ALLOW_RENDER_TARGET`，从 `COMMON` 开始）与它的 RTV；用 `GetCopyableFootprints` 取首个子资源的布局，按总字节数建回读堆缓冲；建一个直接队列、一个直接命令分配器与一张直接命令列表。录完把渲染目标从 `RENDER_TARGET` 转到 `COPY_SOURCE`，用 `CopyTextureRegion` 拷进回读缓冲，关闭列表、执行、经栅栏与事件等待完成，再映射回读缓冲逐像素比对，每通道容差 1。
   - `draw_clear`：整张清成（0、0.25、0.5、1），再把左上（8,8）～（24,24）清成红、右下（40,40）～（56,56）清成绿。另建一张 64×64 的 `D32_FLOAT` 深度模板纹理与它的 DSV，从 `COMMON` 转到 `DEPTH_WRITE` 后清一次深度 1.0；深度模板的内容不判，只核设备未移除。
   - `draw_tri`：清除色为黑，画左上四分之一的四边形（`POSITION` 的 x 为 -1～0、y 为 0～1，两个三角形、六个顶点），顶点着色器用 `-gfx` 一套的 `gfx_input_vs`、像素着色器用 `gfx_color_ps`（常量颜色 0.25、0.5、0.75、1）。判左上象限是三角形颜色、其余是清除色；Y 方向翻转时着色的是左下象限，判据随之失败。
   - `draw_slots`：清除色为黑，`POSITION` 放在输入槽 30（步长 12 字节）、`TEXCOORD` 放在输入槽 31（步长 8 字节），各用一个上传堆顶点缓冲，经 `IASetVertexBuffers` 从槽 30 起绑两个；画右上象限的四边形（`POSITION` 的 x 为 0～1、y 为 0～1、z 为 0，`TEXCOORD` 恒为 0.25、0.75），顶点着色器用 `gfx_input_vs`、像素着色器用 `gfx_interp_ps`。判右上象限是（64、191、0、255）、其余是清除色。D3D12 有 32 个输入槽，本项核对其中最高的两个：槽号映射错、后端只支持 16 个绑定，或两个槽的数据取反时判据失败。画面只画在离屏渲染目标上，静止，不闪烁。
   - `draw_index`：`gfx_input_vs` 加 `gfx_color_ps`，16 位索引、三角形条带、`IBStripCutValue` 为 `0xFFFF`。索引缓冲的前两个索引不被索引到（`StartIndexLocation` 为 2），顶点缓冲的前四个顶点不被索引到（`BaseVertexLocation` 为 4）；两个四边形分别位于左上四分之一（`POSITION` 的 x 为 -1～0、y 为 0～1）与右下角（x 为 0.5～1、y 为 -1～-0.5），二者不相接；条带切断 `0xFFFF` 把它们分开。两个条带的边界顶点错开，使切断被忽略时连接三角形有面积、判据能测出。
   - `draw_inst`：顶点着色器用本组自己的 `draw_inst_vs`（`POSITION` 逐顶点、`OFFSET` 逐实例，输出 `SV_Position` 与常量 `TEXCOORD`），像素着色器用 `gfx_interp_ps`。同一个四边形画两次，`StartInstanceLocation` 为 1：实例 1 的偏移是（-0.5、0），实例 2 是（0.5、0），两处分别在左半与右半；偏移缓冲的第一项不被索引到。
   - `draw_dyn`：`gfx_input_vs` 加 `gfx_color_ps`，画一个覆盖整张的四边形。视口只占右半（`TopLeftX` 为 32、宽 32、高 64），裁剪框只留上半（0、0、64、32），两者相交的右上象限着色。管线状态的混合打开，源因子与源 alpha 因子都是 `BLEND_FACTOR`，目的因子为 `ZERO`，`OMSetBlendFactor` 设（0.5、0.5、0.5、0.5），判右上象限是常量颜色的一半（0.125、0.25、0.375、0.5，即 32、64、96、128），其余是清除色。视口没生效时左上象限也被着色，裁剪框没生效时右下象限也被着色，混合系数没生效时颜色是满值，三种都能测出。
   - `draw_depth`：`gfx_input_vs` 加 `gfx_color_ps`，另建一张 64×64 的 `D32_FLOAT` 深度模板纹理、普通 DSV、只读 DSV 与深度回读缓冲。第一轮清深度 0.5，画左半 z=0.25（通过并写入）与全屏 z=0.75（全部失败），判只有左半着色；把深度拷进回读缓冲，判左半 0.25、右半 0.5。第二轮以只读 DSV 画全屏 z=0.25：左半与 0.25 相等而失败，右半通过并着色；再拷一次深度，判右半仍是 0.5（未被写），并判整张都已着色。深度测试没生效时第一轮全屏着色，只读 DSV 的写入没被挡住时第二轮右半深度变成 0.25。
   - `draw_stencil`：`gfx_input_vs` 加 `gfx_interp_ps`，另建一张 64×64 的 `D24_UNORM_S8_UINT` 深度模板纹理与普通 DSV。清深度 1.0、模板 0；第一份管线状态深度关、模板比较 `ALWAYS`、通过操作 `REPLACE`，模板参考值 3，画左半（常量 `TEXCOORD` 为 0.25、0.25，颜色 A 为 64、64、0、255）；第二份管线状态模板比较 `EQUAL`、通过操作 `KEEP`，模板参考值 3，画全屏（`TEXCOORD` 为 0.75、0.75，颜色 B 为 191、191、0、255）。判左半是颜色 B、右半是清除色。模板比较没生效时全屏是颜色 B，模板写入没生效时左半仍是颜色 A，两种都能测出。
   - `draw_root`：建一个带 4 个根常量（`b0`，4 个双字）与一张 SRV 描述符表（`t0`，1 个描述符）的图形根签名，带输入汇编标志；建一个着色器可见的 `CBV/SRV/UAV` 堆并写一个缓冲 SRV。设堆、设根常量与表之后画左上四分之一的四边形（`gfx_input_vs` 加 `gfx_color_ps`）；中间设空计算根签名与 `cs_empty` 的计算管线状态，派发一次 1×1×1；之后重设图形根签名、管线状态、根常量与表，把视口移到右下象限（32、32、32、32）再画同一份几何。判左上四分之一与右下象限的左上四分之一（NDC 的 x 0～0.5、y -0.5～0）都着色、其余是清除色。两次绘制的结果都要对；着色器不读根参数，本项核对派发前后两次绘制都正确，推常量的取值由后续补测覆盖。
   - `draw_tcopy`：三例纹理到足迹的拷贝，每例各建一个直接队列、分配器、列表、源纹理与回读堆缓冲。源纹理的写法：`D3D12_FEATURE_ARCHITECTURE` 的 `UMA` 为真时放在自定义 L0 `WRITE_BACK` 堆上，逐子资源 `WriteToSubresource` 写图样，再 `ReadFromSubresource` 读回核对（`fill_mismatch`），转到 `COPY_SOURCE`；不是 UMA 时放在默认堆上，经上传堆缓冲与 `CopyTextureRegion`（缓冲到纹理）写入，转到 `COPY_SOURCE`。图样按元素（纹素或压缩块）的子资源号、x、y、z 与字节号各取不同的步长，偏移差一个元素、一行或一片都能测出。三例的目的足迹由程序直接给出（起点 512 字节对齐、行距 256），回读缓冲按足迹末字节建：
     - `offset2d`：`R8G8B8A8_UNORM` 16×16，源方框 (2,3)-(14,11)，拷到 32×32 足迹的 (5,7,0)。
     - `bc1`：`BC1_UNORM` 16×16（4×4 个块），方框为空（整个子资源），拷到 20×20 足迹的 (4,4,0)，足迹起点 512；回读缓冲 1576 字节，恰好是 `512 + 4 × 256 + 5 × 8`，末字节按块行数算。
     - `tex3d`：`R8G8B8A8_UNORM` 16×16×4 三维纹理，方框为空，拷到 16×16×5 足迹的 (0,0,1)，片距是 `256 × 16`。
     执行并等待之后逐元素比对：方框内元素 (x, y, z) 应落在 `足迹起点 + (DstZ + z) × 片距 + (DstY ÷ 块高 + y) × 行距 + (DstX ÷ 块宽 + x) × 元素字节数`。
   - `draw_tcopy_bc`：原生 D3D12 的块压缩上传与读回，四种：`BC1_UNORM` 与 `BC7_UNORM` 各 64×64、62×62，单级 mip、默认堆上的提交纹理（从 `COMMON` 开始）。每种各建一个直接队列、分配器、列表、上传堆缓冲与回读堆缓冲。`GetCopyableFootprints` 取足迹并打印 `Width`、`Height`、`RowPitch`、块行数、每行有效字节与 `TotalBytes`；上传缓冲每行有效块字节的第 i 个字节（按块行连续计数）写 `(i × 31 + seed) & 0xFF`，行尾填充写 0；纹理转到 `COPY_DEST`，`CopyTextureRegion` 缓冲到纹理（方框为空），转到 `COPY_SOURCE`，再 `CopyTextureRegion` 纹理到同一足迹的回读缓冲；执行并等待之后逐块比对，记第一处不同的块行、块列与字节。62×62 时足迹的 `Width` 是 62 还是 64 只打印、不判。这一项测的是驱动对运行时交来的足迹的换算：运行时把足迹的 `PhysicalWidth`、`PhysicalHeight` 按块对齐后的纹素数交给驱动，驱动按块数解释时块压缩拷贝会被当作行距不足跳过，读回为 0。
   - `draw_rcopy`：`R8G8B8A8_UNORM` 16×16、2 层、2 级 mip 的源纹理（4 个子资源，写法同 `draw_tcopy`）经 `CopyResource` 整拷到默认堆上同形状的纹理（`COPY_DEST`），转到 `COPY_SOURCE` 后按 `GetCopyableFootprints` 的布局逐子资源 `CopyTextureRegion` 拷进回读堆缓冲，逐元素比对四个子资源。
   - `draw_bundle_create`：建一个 Bundle 类型的命令分配器与一张 Bundle 命令列表，录设管线状态、拓扑、顶点缓冲与一次绘制，关闭，逐步打印每一步的 `hr`。WARP 上分配器、列表与关闭三步都须为 `S_OK`；不是 WARP 的适配器上只打印、不打印 `TEST`、不计入 `pass` 与 `fail`，供开发板上取回运行时对 Bundle 的调用次序与返回值。
   - `draw_loop`：`draw_tri` 的一份录制与执行做 200 次。循环前先执行两次预热，吸收驱动在第一次与第二次执行时建立的资源；循环前后各取一次进程的句柄数与私有字节数。200 次都执行成功且句柄数不增长为通过；私有字节数只打印。循环后再拷回读一次，核对最后一次绘制的结果。
   - `draw_resolve`：多重采样的整张解析。源是 4 采样的 64×64 `R8G8B8A8_UNORM` 渲染目标，清黑后画覆盖左下半边的三角形为红，整张以 `ResolveSubresource` 解析到单采样纹理再回读：距对角线 2 个像素以上的像素，三角形内侧为红、外侧为黑（每通道容差 1）；对角线上至少一个像素的红通道在 1～254 之间，即 4 个样本取了平均。输出 `stage=setup` 与 `stage=color` 两行。本项不调用 `ResolveSubresourceRegion`，在任何可编程采样位置层级的设备上都运行。建对象失败时，本驱动上打 `SKIP` 并写出失败的一步与 `hr`（`reason=color_ms`、`reason=pso_color` 等），WARP 上同一情况判 `FAIL`。
   - `draw_resolve_region`：经 `ResolveSubresourceRegion` 的解析。先查 `D3D12_FEATURE_D3D12_OPTIONS2`，打一行 `stage=tier`（`options2_hr` 与 `ProgrammableSamplePositionsTier`）。层级低于 1 时，运行时在应用调用 `ResolveSubresourceRegion` 之后移除设备 [参考: ext-src/DirectX-Specs/d3d/ProgrammableSamplePositions.md:595-598]，本项不建任何对象，打 `TEST draw_resolve_region SKIP a<序号> hr=0x<查询的 hr> reason=ProgrammableSamplePositionsTier=<值>`；查询失败时原因写 `reason=options2 hr=0x<hr>`。给了 `-warp` 时这两种情况判 `FAIL`（WARP 报层级 1 以上）。层级不低于 1 时做三段：第一段与 `draw_resolve` 相同，回读作第二段的期望值；第二段把同一张源的矩形 (8,40)-(24,56) 以 `AVERAGE` 解析到单采样 16×16 的 (0,0)，与第一段回读的同一块逐像素相等（容差 1）；第三段用 4 采样 `D24_UNORM_S8_UINT` 清 0.25，以深度函数 `ALWAYS`、写深度的管线画同一个三角形（深度 0.75），分别以 `MIN` 与 `MAX` 解析到两张单采样 `D24_UNORM_S8_UINT`，拷出深度平面取每个字的低 24 位：每个像素都在 4194303～12582912 之间，最小的一张不大于最大的一张，三角形内侧两张都是 12582911±1、外侧都是 4194304±1。建对象或取 `ID3D12GraphicsCommandList1` 失败时，本驱动上打 `SKIP` 并写出失败的一步与 `hr`（`reason=color_region`、`reason=pso_depth`、`reason=list1` 等），WARP 上同一情况判 `FAIL`。
   - `draw_discard`：混放堆上的丢弃。`D3D12_FEATURE_D3D12_OPTIONS` 的资源堆层级不低于 2 时，建一个 64 KiB 的默认堆：偏移 0 先放一个缓冲，经上传堆拷满 `0xA5`；再用别名屏障把同一偏移换成 64×64 `R8G8B8A8_UNORM` 的渲染目标纹理。转到 `RENDER_TARGET` 后 `DiscardResource` 丢掉整张纹理，把左半清成蓝、画覆盖右半的四边形为绿，回读判左半蓝、右半绿（每通道容差 1），中间两列不判。层级低于 2 时缓冲与渲染目标不能混放，不建堆，打 `SKIP reason=heap_tier1`（层级查询失败时为 `reason=heap_tier_hr`），不计入 `pass` 与 `fail`；其余建对象失败在本驱动上打 `SKIP` 并写失败的一步与 `hr`。
   - `draw_uavclr`：UAV 清除。`R32_UINT` 64×64 纹理整张清 `0xcafebabe`，插一个 UAV 屏障之后把矩形 (16,16)-(48,48) 清 `0xfeedface`；`R8G8B8A8_UNORM` 64×64 纹理以浮点值 64/255、128/255、191/255、1 整张清一次。两张纹理的 UAV 各写两个描述符：GPU 句柄取着色器可见堆（清除之前设上），CPU 句柄取 CPU 侧堆。清除时纹理在 `UNORDERED_ACCESS`，拷进回读缓冲后按位比对：整数纹理矩形内是 `0xfeedface`、矩形外是 `0xcafebabe`，浮点纹理每个像素的四个字节是 64、128、191、255。建对象失败在本驱动上打 `SKIP` 并写失败的一步与 `hr`。
   - `draw_bundle`：Bundle 的执行。Bundle 里录管线状态、拓扑、顶点缓冲与一次绘制（几何是覆盖整张渲染目标的四边形）；直接列表设渲染目标、清除、根签名与左上四分之一的视口之后执行这个 Bundle，再把视口换到右下四分之一执行第二次。Bundle 除管线状态与拓扑之外继承父列表的状态，Bundle 里设的状态在 `ExecuteBundle` 之后留在父列表上。判左上四分之一与右下四分之一着色、其余是清除色。Bundle 的分配器或列表建不成时打 `SKIP reason=bundle_create hr=…`（WARP 上判 `FAIL`）；关闭 Bundle 列表失败说明运行时拒绝了录制的内容，与驱动是否支持 Bundle 无关，这一种情况判 `FAIL` 并写 `reason=bundle_close hr=…`。
   - `draw_wire`：线框填充。大三角形的顶点在 NDC 的 (-0.95,-0.95)、(0.95,-0.95)、(0,0.95)，剔除关。判两点：三角形中心的像素 (32,32) 是清除色，实心填充时它是三角形颜色；三条边中点周围的 3×3 小块（中心像素 (32,62)、(17,32)、(47,32)）里各至少有一个像素是三角形颜色，不画线时没有。线上的其余像素不判，线落在哪些像素上由线光栅化规则决定。建对象失败在本驱动上打 `SKIP` 并写失败的一步与 `hr`（管线状态一条写 `reason=pso fill=wireframe`）。
   - `draw_sysval`：索引与实例的系统值。顶点缓冲 8 个顶点，前 4 个落在渲染目标之外；索引是 16 位的 {0,1,2,2,1,3}，以 `DrawIndexedInstanced(6, 2, 0, 4, 1)` 画，`BaseVertexLocation` 为 4 只取后 4 个顶点。顶点着色器按 `SV_InstanceID` 把覆盖左半的四边形右移半个渲染目标宽，两个实例因此落在左右两半；它把 `SV_VertexID` 与 `SV_InstanceID` 按常量插值输出，像素着色器写进 `R32G32_UINT` 渲染目标。判左半每个像素的 y 是 0、右半是 1（`StartInstanceLocation` 不加到 `SV_InstanceID`），每个像素的 x 是 0 或 2，即每个三角形首个顶点的索引值（`BaseVertexLocation` 不加到 `SV_VertexID`）。几何覆盖整张渲染目标，不预先清除，4096 个像素都判。建对象失败在本驱动上打 `SKIP` 并写失败的一步与 `hr`（渲染目标建不成时 `reason=target fmt=R32G32_UINT`）。
6. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-DRAW`。行格式：
  - `draw_clear` 的建立行：`a<序号> test=draw_clear stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> dsv_hr=0x<8 位> row_pitch=<字节> rows=<行数> total=<字节>`。
  - `draw_tri`、`draw_dyn` 与 `draw_loop` 的建立行：`a<序号> test=<子测试名> stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> rs_hr=0x<8 位> pso_hr=0x<8 位> row_pitch=<字节> rows=<行数> total=<字节>`。
  - `draw_index` 的建立行：与上一行相同，`vb_hr` 之后另有 `ib_hr=0x<8 位>`。
  - `draw_slots` 的建立行：`a<序号> test=draw_slots stage=setup slots=30,31 target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> rs_hr=0x<8 位> pso_hr=0x<8 位>`。
  - `draw_inst` 的建立行：与上一行相同，`vb_hr` 之后另有 `inst_hr=0x<8 位>`。
  - `draw_depth` 的建立行：`a<序号> test=draw_depth stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> rs_hr=0x<8 位> pso_hr=0x<8 位> depth_hr=0x<8 位> row_pitch=<字节> rows=<行数> total=<字节> depth_row_pitch=<字节> depth_total=<字节>`。
  - `draw_stencil` 的建立行：`a<序号> test=draw_stencil stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> rs_hr=0x<8 位> pso_a_hr=0x<8 位> pso_b_hr=0x<8 位> depth_hr=0x<8 位> row_pitch=<字节> rows=<行数> total=<字节>`。
  - `draw_root` 的建立行：`a<序号> test=draw_root stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> rs_hr=0x<8 位> pso_hr=0x<8 位> heap_hr=0x<8 位> srv_hr=0x<8 位> cs_rs_hr=0x<8 位> cs_pso_hr=0x<8 位> row_pitch=<字节> rows=<行数> total=<字节>`。
  - 收尾行（`draw_clear`、`draw_tri`、`draw_slots`、`draw_index`、`draw_inst`、`draw_dyn`、`draw_stencil` 与 `draw_root`）：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数> removed=0x<8 位>`。`removed` 是执行之后 `GetDeviceRemovedReason` 的返回值。
  - `draw_depth` 的运行行（两轮各一行）：`a<序号> test=draw_depth stage=run phase=<1|2> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> color_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数> depth_hr=0x<8 位> depth_mismatch=<不符的像素数> depth_l=<左半首个像素的深度> depth_r=<右半首个像素的深度> removed=0x<8 位>`。
  - `draw_bundle_create` 的行：`a<序号> test=draw_bundle_create stage=setup vb_hr=0x<8 位> rs_hr=0x<8 位> pso_hr=0x<8 位> judge=<0 或 1>`；`stage=alloc hr=0x<8 位>`；`stage=list hr=0x<8 位>`（分配器失败时为 `stage=list hr=- alloc_failed`）；`stage=record set_pso=1 topo=1 vb=1 draw=1`（没有列表时为 `stage=record skipped`）；`stage=close hr=0x<8 位>`（没有列表时为 `stage=close hr=-`）。`judge` 为 1 表示在 WARP 上判定。
  - `draw_tcopy` 的行（每例一行）：`a<序号> test=draw_tcopy case=<offset2d|bc1|tex3d> uma=<0|1> fill_mismatch=<字节数> dst=<x>,<y>,<z> fp=<起点>+<宽>x<高>x<深> pitch=<行距> rb=<回读字节数> close_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<判过的元素数> mismatch=<不符的元素数> removed=0x<8 位>`。
  - `draw_tcopy_bc` 的行（每种两行）：足迹行 `a<序号> test=draw_tcopy_bc case=<bc1_64|bc1_62|bc7_64|bc7_62> format=<DXGI 格式号> texels=<宽>x<高> footprint Width=<n> Height=<n> RowPitch=<n> rows=<块行数> row_bytes=<每行有效字节> TotalBytes=<n>`；结果行 `a<序号> test=draw_tcopy_bc case=<名> close_hr=0x<8 位> wait=<等待结果> judged=<判过的块数> mismatch=<不符的块数> first_row=<块行或 -1> first_col=<块列或 -1> first_byte=<块内字节或 -1> removed=0x<8 位> result=<match|mismatch>`。
  - `draw_rcopy` 的行：`a<序号> test=draw_rcopy uma=<0|1> fill_mismatch=<字节数> total=<回读字节数> close_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<判过的元素数> mismatch=<不符的元素数> removed=0x<8 位>`。
  - `draw_loop` 的运行行：`a<序号> test=draw_loop n=<次数> ok=<执行成功的次数> handles=<前>-><后> private_bytes=<前>-><后> read_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数> removed=0x<8 位>`。
- 判定用像素中心的 NDC 坐标：完全落在四边形内、或完全落在四边形外的像素才判，落在边缘余量带（NDC 0.03，约一个像素）里的像素不判。原因：边缘像素的光栅化规则由运行时决定。清除的矩形按整像素边界判，全部 4096 个像素都判。`draw_depth` 的深度按左半与右半各 32 列判，容差 0.01。
- 每通道容差 1：`R8G8B8A8_UNORM` 的清除值与像素着色器的输出要经浮点到 8 位无符号归一化的换算，不同实现的舍入可能差 1。
- 建不成设备、适配器最高只到核心级或给了 `-core` 时，二十一项各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`（核心级时行末写 `reason=core_level`），不计入 `pass` 与 `fail`。

## `-qry` 的步骤

`-qry` 与 `-gfx`、`-draw` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）；明细行的前缀是 `D12P-QRY`。整组离屏运行，不建窗口。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时四项各打一行 `SKIP` 并写 `reason=core_level`，否则各打一行 `SKIP` 与建设备的返回值。
3. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时四项各打一行 `SKIP` 并写 `reason=core_level`，释放设备，不建任何对象。
4. 依次运行四项子测试，各打印明细行与一行 `TEST`。每项自己建一套对象并整组拆掉；开始前查 `GetDeviceRemovedReason`，换设备的规则与 `-gfx` 相同。
   - 前三项共用的几何：64×64 单采样的 `R8G8B8A8_UNORM` 提交纹理作渲染目标，加 64×64 的 `D32_FLOAT` 深度模板。每一段先清彩色与深度 1.0，画深度 0.5 的背景四边形（写深度），再在查询里画深度 0.75 的测试四边形（深度函数 `LESS`、不写深度）：测试四边形只在背景没有覆盖的地方通过测试。四边形的横向边落在像素中心之间，覆盖的行数确定，因此计数没有取整余地。
   - `qry_occ`：两次 `OCCLUSION` 查询。第一次背景整张，`occ_full` 须为 0；第二次背景只覆盖下半（第 32～63 行），露出上面 32 行，`occ_half` 须在 1～2048 之间，WARP 上须恰为 2048（2048 就是露出的 64×32 个像素）；本驱动上 1～2048 都算通过，WARP 按像素判深度测试，没有取整的余地。遮挡查询的计数是通过深度与模板测试的样本数，渲染目标不是多重采样时按可见的整像素增加 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:18106]。
   - `qry_binary`：同两次查询，类型改为 `BINARY_OCCLUSION`：至少一个样本会画出时写 1，否则写 0。`bin_full` 须为 0，`bin_half` 须为 1。
   - `qry_span`：一次 `OCCLUSION` 查询里画两段：背景只覆盖中间（第 16～47 行），查询内先画上面一条 64×16，再在两张与查询无关的 16 字节缓冲之间拷一次（使驱动结束渲染通道、另起一段），再画下面一条 64×16。`occ_span` 须恰为 2048，即两段各 1024；WARP 与本驱动都要求这个值。查询堆给四个槽、只写槽 0，槽数多于用到的个数时解析仍然执行。
   - `qry_stats`：一次 `PIPELINE_STATISTICS` 查询里先画一个三角形（三角列表、3 个顶点），再派发 2 组 64×1×1 的计算着色器：计算着色器执行 128 个线程，第 i 个线程把 i + 1 写进输出缓冲的第 i 个元素。判 `IAVertices` 为 3、`IAPrimitives` 为 1、`VSInvocations` 不小于 3（WARP 上恰为 3）、`CSInvocations` 为 128，另核对着色器写出的 128 个元素；其余七个计数只打印。WARP 上这四项计数是 `IAVertices=3`、`IAPrimitives=1`、`VSInvocations=3`、`CSInvocations=128`。统计结构的 11 个字段与各自含义见 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:18137]。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-QRY`。行格式：
  - 建立行：`a<序号> test=<子测试名> stage=setup target_hr=0x<8 位> depth_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> rs_hr=0x<8 位> pso_bg_hr=0x<8 位> pso_test_hr=0x<8 位> qheap_hr=0x<8 位> qbuf_hr=0x<8 位> slots=<槽数> row_pitch=<字节>`。`qry_stats` 的建立行改写成它自己的对象：`target_hr`、`pass_hr`、`vb_hr`、`rs_hr`、`pso_hr`、`cs_rs_hr`、`cs_pso_hr`、`uav_hr`、`cs_rb_hr`、`qheap_hr`、`qbuf_hr` 与 `row_pitch`。
  - 运行行：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> <计数名>=<计数> … removed=0x<8 位>`。计数名是 `occ_full`、`occ_half`、`bin_full`、`bin_half` 与 `occ_span`。
  - `qry_span` 另有一行 `a<序号> test=qry_span stage=copy src_hr=0x<8 位> dst_hr=0x<8 位> bytes=<字节>`。
  - `qry_stats` 有自己的一套行：`stage=run` 行写 `close_hr`、`fence_hr`、`wait`、`read_hr`、`cs_read_hr`、`first_cs_bad` 与 `removed`（全部 128 个元素都对时 `first_cs_bad=128`）；另一行写 11 个计数 `IAVertices=IAPrimitives=VSInvocations=GSInvocations=GSPrimitives=CInvocations=CPrimitives=PSInvocations=HSInvocations=DSInvocations=CSInvocations=`。
- 查询堆建不成时打 `TEST <子测试名> SKIP reason=query_heap hr=0x<8 位>`，不计入 `pass` 与 `fail`。其余建对象失败同样打 `SKIP` 并写失败的一步与 `hr`（`reason=target`、`reason=pass`、`reason=pso bg=… test=…`、`reason=query_buffer` 等）；WARP 上这些情况都判 `FAIL`。建不成设备、适配器最高只到核心级或给了 `-core` 时四项各打一行 `TEST <子测试名> SKIP a<序号> hr=<建设备的返回值>`，核心级时行末写 `reason=core_level`。
- 计数解析的目的缓冲须在 `COPY_DEST` 状态、目的偏移须为 8 的字节倍数；回读堆的缓冲初始状态就是 `COPY_DEST`，本组不再转换。绘制只落在本程序自建的离屏纹理上，计数只落在本程序自建的回读缓冲上。

## `-indir` 的步骤

`-indir` 与 `-gfx`、`-draw`、`-qry` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）；明细行的前缀是 `D12P-INDIR`。整组离屏运行，不建窗口。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时七项各打一行 `SKIP` 并写 `reason=core_level`，否则各打一行 `SKIP` 与建设备的返回值。
3. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时七项各打一行 `SKIP` 并写 `reason=core_level`，释放设备，不建任何对象。
4. 依次运行七项子测试，各打印建立行、运行行与一行 `TEST`。每项自己建一套对象并整组拆掉；开始前查 `GetDeviceRemovedReason`，换设备的规则与 `-gfx` 相同。
   - 每一对渲染目标：64×64 单采样 `R8G8B8A8_UNORM` 提交纹理两张（参考一遍与间接一遍各一张），各自带一份按 `GetCopyableFootprints` 建出的回读缓冲；两遍用同一份管线状态与同一个清除色（不透明黑）。
   - 公共几何：四个四边形（每顶点 `POSITION` 的 x、y、z，12 字节），每个四边形六个顶点、三角列表；逐实例偏移缓冲四份（8 字节一份），首实例号决定从哪一份开始取；`draw_inst_vs` 按实例偏移摆放四边形，`gfx_interp_ps` 把常量 TEXCOORD 与深度写进颜色，画出的像素是 (255, 0, 128, 255)。参数按 DirectX 规范 `IndirectDrawing.md`：一条命令 `DRAW` 16 字节、`DRAW_INDEXED` 20 字节、`DISPATCH` 12 字节，步长是 4 的倍数且装得下全部参数 [参考: ext-src/DirectX-Specs/d3d/IndirectDrawing.md:407]。
   - `indir_draw`：`DRAW` 签名、步长 16、三条命令。顶点数 6、6、12，实例数 1、2、1，首顶点 0、6、12，首实例 0、1、3。
   - `indir_indexed`：`DRAW_INDEXED` 签名、步长 36。参数缓冲是 100 字节的上传缓冲，从偏移 8 起共 92 字节，最后一条的末尾正好落在 100 字节缓冲的末尾。`BaseVertexLocation` 取 0、-6、+6，`StartInstanceLocation` 取 0、1、2；索引缓冲是 16 位的 12 个索引。
   - `indir_count`：`DRAW` 签名、`MaxCommandCount` 为 4，计数缓冲的值为 0、2、9 各执行一次，参考一遍分别直接画 0、2、4 条。计数为 0 的一对两遍都是整张清除色，`drawn` 须为 0；计数 9 的一次按上限 4 条。
   - `indir_gpu`：参数缓冲在默认堆上、带 `ALLOW_UNORDERED_ACCESS`；计算着色器 `indir_args_cs` 用四个根常量写出一个 `DRAW` 参数（6、1、12、0），屏障 `UNORDERED_ACCESS → INDIRECT_ARGUMENT` 之后执行。
   - `indir_sysval`：`indir_sysval_vs` 读 `SV_VertexID` 与 `SV_InstanceID` 并按实例偏移摆放几何，像素着色器把两个值除以 64 写进颜色。`DrawInstanced` 的首顶点为 5、首实例为 3；顶点缓冲第 5～10 个是从左下四分之一的四边形，第三份实例偏移把四边形向上平移 0.6。`VertexID` 与 `InstanceID` 本身都从 0 起 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:10643] [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:10684]，首顶点与首实例只经取到的顶点与实例数据体现。
   - `indir_bundle`：Bundle 里录三条 `DRAW` 命令的 `ExecuteIndirect`（不带计数缓冲、单个参数，规范允许的三条限制都满足），父列表设渲染目标、清除、视口与裁剪框之后 `ExecuteBundle` 一次；Bundle 自己设管线状态、拓扑、顶点缓冲与根签名。
   - `indir_dispatch_range`：`DISPATCH` 签名、步长 16、`MaxCommandCount` 为 2，参数缓冲正好 28 字节（第一条从 0 起 12 字节，第二条从 16 起 12 字节，末尾落在 28）。两条命令依次派发 1 组与 2 组 `qry_stats_cs`（64×1×1），写同一个输出缓冲的前 64 与 128 个元素；两块输出预先填 `0xCD`，参考一遍直接派发两次，间接一遍一次 `ExecuteIndirect`。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-INDIR`。行格式：
  - 建立行（`indir_dispatch_range` 除外）：`a<序号> test=<子测试名> stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=…`，其后是这一项用到的对象：`indir_draw` 与 `indir_sysval` 写 `vb_hr`、`inst_hr`、`rs_hr`、`pso_hr`、`sig_hr`、`args_hr`；`indir_indexed` 另写 `ib_hr`；`indir_count` 另写 `count_hr`；`indir_gpu` 另写 `cs_rs_hr` 与 `cs_pso_hr`；`indir_bundle` 另写 `bundle_alloc_hr`、`bundle_list_hr` 与 `bundle_close_hr`。各行末尾写这一项的步长、一条命令的字节数、缓冲宽度、命令条数与 `row_pitch`。`indir_dispatch_range` 的建立行写 `pass_hr`、`cs_container`、`cs_rs_hr`、`cs_pso_hr`、`sig_hr`、`args_hr`、`uav_hr`、`rb_hr`、`prefill_hr`、`max`、`stride`、`arg_bytes`、`width` 与 `bytes`。
  - 运行行（前六项）：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数> drawn=<各对间接一遍的非清除色像素数，逗号分隔> first_pair=<第一处不符的对> first=<x>,<y> removed=0x<8 位>`。`indir_dispatch_range` 的运行行把最后四项换成 `judged=<判过的双字数> mismatch=<不符的双字数> first=<第一个不符的下标>` 与 `removed`。
- `mismatch` 为 0 即两遍逐像素相同，这一项是判据。`drawn` 标出间接一遍实际画出的像素数：`indir_count` 计数为 0 的一对须为 0，其余各对须大于 0；`indir_dispatch_range` 判 128 个双字里不符的个数为 0。参数一条也没有被采用时两遍都是空图，`drawn` 把这种情况查出来。
- 建对象失败时打 `TEST <子测试名> SKIP <失败的一步与 hr>`，不计入 `pass` 与 `fail`；WARP 上同一情况判 `FAIL`。`indir_bundle` 关闭列表失败（录制被运行时校验拒绝）判 `FAIL` 并写 `reason=bundle_close`，不用 `SKIP` 掩盖。建不成设备、适配器最高只到核心级或给了 `-core` 时七项各打一行 `TEST <子测试名> SKIP a<序号> hr=<建设备的返回值>`，核心级时行末写 `reason=core_level`。
- 绘制与派发只落在本程序自建的离屏纹理与缓冲上，两遍的回读缓冲也是本程序自建的。

## `-pred` 的步骤

`-pred` 与 `-gfx`、`-draw`、`-qry`、`-indir` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）；明细行的前缀是 `D12P-PRED`。整组离屏运行，不建窗口。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时十三项各打一行 `SKIP` 并写 `reason=core_level`，否则各打一行 `SKIP` 与建设备的返回值。
3. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时十三项各打一行 `SKIP` 并写 `reason=core_level`，释放设备，不建任何对象。
4. 依次运行十三项子测试，各打印建立行、运行行与一行 `TEST`。每项自己建一套对象并整组拆掉；开始前查 `GetDeviceRemovedReason`，换设备的规则与 `-gfx` 相同。
   - 每一份判定的四份目的（下称"图样、无谓词、槽 A、槽 B"）：图样一份只填已知图样；无谓词一份填同样的图样后录一遍命令；槽 A、槽 B 各填同样的图样，再在 `SetPredication` 之后录同样的一遍。渲染目标是 64×64 单采样 `R8G8B8A8_UNORM` 提交纹理（每份各带一份按 `GetCopyableFootprints` 建出的回读缓冲），缓冲是默认堆的缓冲（每份各带一份回读缓冲）。图样是不透明黑（缓冲里是 `0xcdcdcdcd`），清除用的第二种颜色是 (64, 0, 128, 255)。
   - 公共绘制几何与 `-indir` 相同：四个四边形（每顶点 `POSITION` 的 x、y、z，12 字节）与逐实例偏移，`draw_inst_vs` 加 `gfx_interp_ps` 画出 (255, 0, 128, 255)，一个四边形 169 个像素。
   - 谓词的值：`EQUAL_ZERO` 配值 0 跳过，配值 1 与 `0x0000000100000000` 执行；`NOT_EQUAL_ZERO` 配值 0 执行，配值 1 与 `0x0000000100000000` 跳过。`SetPredication` 之后清谓词时一律给 `EQUAL_ZERO`：核心运行时在缓冲为空时对 `NOT_EQUAL_ZERO` 报非法调用并移除设备（电脑上 WARP 实测）。
   - `pred_draw`：一条 `DrawInstanced` 六种"值×操作"组合各画一次，每种的期望按上一条的 `executes` 列。
   - `pred_dispatch`：一组 `qry_stats_cs`（64 个线程各写 i + 1），值 0 跳过、值 1 执行。
   - `pred_indirect`：绘制签名与派发签名各一次 `ExecuteIndirect`（步长 16、一条命令），值 0 跳过、值 1 执行。
   - `pred_copy`：`CopyBufferRegion`（64 字节）、`CopyTextureRegion`（整子资源）与 `CopyResource` 三种拷贝各一次。源缓冲是 `0xa5a5a5a5`，源纹理是黑底加一个四边形；目的先清成第二种颜色再拷，跳过的一份仍是第二种颜色、执行的与源逐像素相同。
   - `pred_clear`：`ClearRenderTargetView` 整张与带矩形（左、上、右、下为 8、8、24、24，即 16×16 的矩形）、`ClearDepthStencilView`（清成 0.25，图样是 1.0）、`ClearUnorderedAccessViewUint`（清成 `0xa5a5a5a5`）与 `…Float`（清成 1.0）各一次。
   - `pred_resolve`：4 采样源整张清成第二种颜色，`ResolveSubresource` 到单采样目的各一次。
   - `pred_snap`：两种操作各一遍，次序是：缓冲填"执行值"并读回、设谓词后画一次（须执行）；谓词仍开着，用 `CopyBufferRegion` 把缓冲改成"跳过值"（中间经 `PREDICATION` → `COPY_DEST` → `COPY_SOURCE` → `PREDICATION`），读回确认；再画一次（仍须执行，快照保留旧值）；清谓词后再以同一操作设到已改写的缓冲，画一次（须跳过，证明缓冲已是新值）。`NOT_EQUAL_ZERO` 的执行值是 0、跳过值是 1，`EQUAL_ZERO` 反之。运行行按操作各一行，写 `exec_value`、`skip_value`、缓冲三次读回值 `buffer=<初始>,<改写后>,<重设前>`、三次绘制的 `exec`/`skip` 与四处像素分歧数。
   - `pred_occ`：二值遮挡查询 → `ResolveQueryData` → 转换 `COPY_DEST` → `PREDICATION` → `SetPredication(EQUAL_ZERO)`。第一段画深度 0.5 的背景四边形，查询里的深度 0.75 测试四边形被挡住（计数 0，跳过）；第二段不画背景，测试四边形通过（计数 1，执行）。
   - `pred_uav`：计算着色器 `pred_value_cs` 用两个根常量把一个 64 位谓词写进 UAV，UAV 屏障与转换 `UNORDERED_ACCESS` → `PREDICATION` 之后设 `NOT_EQUAL_ZERO`：值 0（槽 A）执行、值 1（槽 B）跳过。两个值都读回打印。
   - `pred_so`：流输出统计查询（点列表四个点、每点 8 字节）→ 解析 → `pred_so_cs` 比较 `NumPrimitivesWritten` 与 `PrimitivesStorageNeeded`，另与应用维护的 `BufferFilledSize` 交叉核对，写 64 位布尔 → `SetPredication(NOT_EQUAL_ZERO)`。第一段的流输出缓冲只装得下一个点（8 字节），四个点溢出（跳过）；第二段装得下四个点（64 字节，执行）。流输出缓冲在 `SOSetTargets` 之前清零（`BufferFilledSize` 从 0 起算），流输出缓冲与它的 `BufferFilledSize` 在 `STREAM_OUT` 状态；流输出管线状态的根签名带 `ALLOW_STREAM_OUTPUT`，不带时建立回 `E_INVALIDARG`（电脑上 WARP 实测）。运行行里的统计两项与 `BufferFilledSize` 来自统计查询与流输出缓冲的回读；另从谓词缓冲读回着色器写在偏移 8、12 处的 `filled` 与 `needed_bytes`，用来核对它读到的输入。
   - `pred_bundle`：Bundle 里一条绘制；谓词设成"跳过"时 `ExecuteBundle`（绘制被跳过），`SetPredication(NULL)` 之后执行同一 Bundle（绘制执行）。
   - `pred_query`：遮挡查询包住被跳过的绘制（谓词只包住绘制，查询的 `BeginQuery`、`EndQuery` 与 `ResolveQueryData` 在谓词之外），`ResolveQueryData` 仍然写出 0；解析目的预填 `0xcdcdcdcd`，读回须为 0。电脑上的 WARP 在谓词开着时连 `ResolveQueryData` 也不写出（本项最初把解析也放进谓词区间，读回仍是预填值）。
   - `pred_lists`：计算列表上的派发按谓词跳过一次（值 0 跳过、值 1 执行）；复制列表上三段 `CopyBufferRegion` 都执行。核心运行时在复制列表上不接受 `SetPredication`（关闭列表回 `0x80004005` 并移除设备，电脑上 WARP 实测；`recording-command-lists-and-bundles.md` 的方法表里复制一列为空），因此复制列表一项不设谓词（行末 `copy_predicated=0`），谓词下的 `CopyBufferRegion` 由 `pred_copy`（直接列表）覆盖，计算列表那半只覆盖 `Dispatch`。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-PRED`。行格式：
  - 建立行：`a<序号> test=<子测试名> stage=setup`，其后是这一项建出的对象与 `hr`，末尾写这一项的参数（`pred_draw` 的 `cases=6 targets=18 stride=16`、`pred_copy` 的 `targets=9 buffer_bytes=64 texture_bytes=<字节>`、`pred_clear` 的 `targets=8 depth=4 buffers=8 rect=… increment=<字节>`、`pred_so` 的 `points=4 vertex_bytes=8 payload=8,64` 等）。
  - 运行行：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> … removed=0x<8 位>`。中间是这一项的比对结果：`pred_draw` 写 `judged`、`cases=6` 与 `first_bad`；`pred_copy` 写缓冲与两份纹理各五处分歧（`…/…/…/…/…`）；`pred_clear` 写五组各五处分歧与 `judged`；其余写 `judged` 与五处分歧（无谓词与图样、槽 A 与图样、槽 A 与无谓词、槽 B 与图样、槽 B 与无谓词），为零即相符。`pred_occ` 另写 `occ_occluded` 与 `occ_visible`，`pred_uav` 另写 `uav_zero` 与 `uav_one`，`pred_so` 另写四段统计与 `so_filled`、`pred`、`seen_filled`、`seen_needed_bytes`。`pred_snap` 按操作各一行（`item=not_equal_zero` 与 `item=equal_zero`），写 `op`、`exec_value`、`skip_value`、缓冲三次读回值 `buffer`、三次绘制的 `draw1`/`draw2`/`draw3` 与 `ref_pat`、`g1_ref`、`g2_ref`、`g3_pat`。
- 判据：无谓词的一份必须与图样不同（否则这一项没有测到东西），槽按它该执行还是该跳过分别与无谓词的一份或图样相同；`pred_draw` 逐组合判，`pred_occ` 另判两次查询计数为 0 与 1，`pred_uav` 另判写出的谓词为 0 与 1，`pred_so` 另判溢出段写入 1 个图元、所需 4 个，`pred_snap` 另判缓冲三次读回值依次是执行值、跳过值、跳过值，且第二次绘制在执行后仍与无谓词的一份相同。
- 建对象失败、无法创建查询堆、流输出根签名或流输出管线状态时打 `TEST <子测试名> SKIP <失败的一步与 hr>`，不计入 `pass` 与 `fail`；WARP 上同一情况判 `FAIL`。`pred_so` 的查询堆、流输出根签名或流输出图形管线状态无法创建时行末写 `reason=so_statistics_heap` 与失败对象（`object=query_heap`、`root_signature`、`pipeline_state`）、`hr`。建不成设备、适配器最高只到核心级或给了 `-core` 时十三项各打一行 `TEST <子测试名> SKIP a<序号> hr=<建设备的返回值>`，核心级时行末写 `reason=core_level`。
- 绘制、派发、拷贝与清除只落在本程序自建的离屏纹理与缓冲上，四份目的的回读缓冲也是本程序自建的。

## `-istat` 的步骤

`-istat` 与 `-gfx`、`-draw`、`-qry`、`-indir` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）；明细行的前缀是 `D12P-ISTAT`。整组离屏运行，不建窗口。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时十一项各打一行 `SKIP` 并写 `reason=core_level`，否则各打一行 `SKIP` 与建设备的返回值。
3. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时十一项各打一行 `SKIP` 并写 `reason=core_level`，释放设备，不建任何对象。
4. 依次运行十一项子测试，各打印建立行、运行行与一行 `TEST`。每项自己建一套对象并整组拆掉；开始前查 `GetDeviceRemovedReason`，换设备的规则与 `-gfx` 相同。
   - 每一项把同一组命令做两遍：一遍逐个直接调 `DrawInstanced` 或 `DrawIndexedInstanced`，另一遍把命令按命令签名装进参数缓冲、用一次 `ExecuteIndirect` 执行。两遍录进同一张命令列表的两张 64×64 单采样 `R8G8B8A8_UNORM` 离屏目标（各带一份按 `GetCopyableFootprints` 建出的回读缓冲），清除色是不透明黑，执行之后逐像素比对。
   - 参数按 DirectX 规范的紧密排布：根常量 4 字节一个，根视图 8 字节，顶点缓冲视图 16 字节（地址、大小、步长），索引缓冲视图 16 字节（地址、大小、格式），绘制 16 字节，带索引绘制 20 字节，派发 12 字节；步长是 4 的倍数且装得下一条命令的全部参数。递增常量不占参数缓冲的任何字节。
   - `istat_const`：`[CONSTANT(rp0, dest0, num2), DRAW]`，步长 24、四条命令。几何是一个四边形，每条命令的两个根常量是这个四边形的位移（0,0）、(-0.45,0)、(0.45,0)、(0,0.45)。
   - `istat_views`：`[CBV(rp1), SRV(rp2), DRAW_INDEXED]`，步长 36、四条命令。每条命令的常量缓冲地址是同一块上传缓冲加不同的 256 字节偏移（四个位移），SRV 指向 256 字节一段里的不同颜色（红、绿、蓝、黄）；rp0 是一份不读取的根常量。SRV 用结构化缓冲（`StructuredBuffer<float4>`）：根 SRV 描述符只给出地址，类型缓冲的元素格式要由着色器给出，建管线状态时被拒绝（电脑上 WARP 实测 `E_INVALIDARG`）。
   - `istat_vb`：`[VB(slot0), VB(slot1), DRAW]`，步长 48、三条命令。槽 0 的步长在两条命令间不同（12 与 20，后者每顶点带 8 字节填充），第三条命令槽 1 的地址为 0、大小 0、步长 0（空视图），直接一遍用同一个空视图。WARP 的间接执行把地址 0 当普通地址读、设备被移除（电脑上实测 `0x887a0005`），因此 `-warp` 时改用一块全零的上传缓冲（大小 64、步长 0），建立行的 `null_vb` 写 `zero_buffer`，其余适配器写 `address0`。
   - `istat_ib`：`[IB, DRAW_INDEXED]`，步长 36、两条命令，交替用 `R16_UINT` 与 `R32_UINT` 的索引缓冲，第二条命令的基顶点为 6。
   - `istat_count`：`[CONSTANT, DRAW]`，步长 24、`MaxCommandCount` 为 4，计数缓冲取 0、2、9 各执行一次，参考一遍分别直接画 0、2、4 条；计数为 0 的一对两遍都是清除色。
   - `istat_gpu`：参数缓冲在默认堆上、带 `ALLOW_UNORDERED_ACCESS`；计算着色器 `istat_args_cs` 用六个根常量写出一条命令的两个根常量与 `DRAW` 的四个字段，屏障 `UNORDERED_ACCESS → INDIRECT_ARGUMENT` 之后执行。
   - `istat_incr`：`[INCREMENTING_CONSTANT(rp0, dest2), DRAW]`，步长 16（递增常量不占参数缓冲），四条命令的递增常量依次是 0、1、2、3；`istat_incr_vs` 按它选位移。`D3D12_FEATURE_D3D12_OPTIONS21` 的 `ExecuteIndirectTier` 低于 1_1 时整项打 `SKIP` 并写 `reason=tier_1_1` 与 `options21_hr`、`tier`，不计入 `pass` 与 `fail`（WARP 与硬件适配器相同）。
   - `istat_compute`：计算签名 `[UAV(rp0), CONSTANT(rp1, dest0, num2), DISPATCH]`，步长 28、四条命令，每条把自己的两个常量写进自己的根 UAV（各是一块 256 字节的缓冲）。两遍的目的各四块，预填 `0xcdcdcdcd`；读回与按参数计算出的期望逐双字比对：每块的头两个双字是这条命令的常量（`i*10+1` 与 `i*100+2`），其余是预填值。
   - `istat_reset`：执行一次 `[CONSTANT, DRAW]` 之后不设常量直接画一次，参考一遍是"常量设为 0 的直接绘制"。执行的那条命令把四边形移出裁剪空间（位移 2.0），因此只有运行时在执行之后把根常量复位成 0 时，后一次绘制才落在目标里。
   - `istat_gs`：带直通几何着色器（`istat_gs_gs`）的管线状态与线框管线状态各一遍，签名 `[CONSTANT, IB, DRAW_INDEXED]`，步长 44、两条命令（位移与基顶点不同）。
   - `istat_instance`：槽 1 是逐实例数据，签名 `[VB(slot1), DRAW]`，步长 32、两条命令，`StartInstanceLocation` 为 1 与 2，槽 1 的步长为 8 与 16（后者带 8 字节填充）。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-ISTAT`。行格式：
  - 建立行：`a<序号> test=<子测试名> stage=setup`，其后是这一项建出的对象与 `hr`，末尾写这一项的步长、一条命令的字节数、命令条数与 `row_pitch`；`istat_vb` 另写 `strides=…` 与 `null_vb=…`，`istat_ib` 写两种索引格式的编号，`istat_incr` 另有一行 `stage=tier`，`istat_compute` 写 `cs_container`、`slot_bytes` 与 `words`。
  - 运行行：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数> drawn=<各对间接一遍的非清除色像素数，逗号分隔> first_pair=<第一处不符的对> first=<x>,<y> removed=0x<8 位>`；`istat_compute` 的运行行把 `judged` 换成判过的双字数，并有 `mismatch`、`bad`（与期望不符的双字数）与 `first`。
- 判据：图形的各项两遍逐像素相同（`mismatch=0`）且间接一遍画出的像素不是整张的清除色（`drawn>0`；`istat_count` 计数为 0 的一对为 0）；`istat_compute` 的两遍逐双字相同且与期望相符（`mismatch=0`、`bad=0`）。
- 建对象失败时打 `TEST <子测试名> SKIP <失败的一步与 hr>`，不计入 `pass` 与 `fail`；WARP 上同一情况判 `FAIL`。建不成设备、适配器最高只到核心级或给了 `-core` 时十一项各打一行 `TEST <子测试名> SKIP a<序号> hr=<建设备的返回值>`，核心级时行末写 `reason=core_level`。
- 绘制与派发只落在本程序自建的离屏纹理与缓冲上，两遍的回读缓冲也是本程序自建的。

## `-input` 的步骤

`-input` 与 `-gfx`、`-draw` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同；明细行的前缀是 `D12P-INPUT`。整组离屏运行，不建窗口。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时十项各打一行 `SKIP` 并写 `reason=core_level`，否则各打一行 `SKIP` 与建设备的返回值。
3. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时十项各打一行 `SKIP` 并写 `reason=core_level`，释放设备，不建任何对象。
4. 依次运行十项子测试，各打印明细行与一行 `TEST`。每项建一套渲染目标、顶点与索引缓冲、根签名与管线状态并整组拆掉：渲染目标是 16×16 单采样的 `R32G32B32A32_UINT` 提交纹理（`input_step` 与 `input_gs` 的第二份管线另有一张 16×16 的 `R32G32_UINT` 作第二个渲染目标；`input_missing` 的第二个渲染目标也是 16×16 的 `R32G32B32A32_UINT`；`input_formats` 另有三张 16×8 的 `R32G32B32A32_FLOAT`、`_UINT`、`_SINT`），每段清为 0；根签名带 `ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT`，剔除关、深度关、点拓扑；一个点图元覆盖一个像素，像素中心在 NDC 的 ((x + 0.5) / 8 − 1, 1 − (y + 0.5) / 8)。像素着色器把顶点着色器以 `nointerpolation` 输出的值原样写进整数渲染目标。前四项的期望值按下面的规则算：`SV_VertexID` 不含 `StartVertexLocation` 与 `BaseVertexLocation`、`SV_InstanceID` 不含 `StartInstanceLocation`（D3D11.3 功能规范 8.16 与 8.18）；按实例的元素号是 `StartInstanceLocation + (步进率 == 0 ? 0 : 实例号 / 步进率)`（8.4.1 的伪代码：步进率 0 永不前进，步进率 r 每 r 个实例前进一项）。后六项的期望值与按偏移从顶点缓冲取出的字节一致，规则是：缺的分量取 0、A 取 1（D3D11.3 功能规范 19.1.3.3）；越界的顶点取数非缺分量回 0、缺分量回缺省（8.19.2）；未绑定的槽读出的每个分量都是 0、不取缺省值（8.20，WARP 的偏差见下文的判据表）。开始前查 `GetDeviceRemovedReason`，换设备的规则与 `-gfx` 相同。
   - `input_ids`：输入布局两个元素——`COL` 在输入槽 0、按顶点、`R32_FLOAT`，第 k 项是 k；`ROW` 在输入槽 1、按实例、步进率 1、`R32_FLOAT`，第 k 项是 k。顶点着色器把点放在第 `COL` 列、第 `ROW` 行，输出 `uint4(SV_VertexID, SV_InstanceID, 1, 0)`。点列表录两次绘制：`DrawInstanced(4, 3, 5, 7)` 的 12 个点落在第 5～8 列与第 7～9 行（起点的 5 与 7 只进取数地址），值 (列−5, 行−7, 1, 0)；`DrawIndexedInstanced(3, 2, 2, 3, 1)` 的 6 个点用 16 位索引缓冲 {9, 9, 0, 4, 2, 9, 9, 9} 从第 2 个索引起取的 3 个索引（0、4、2，索引值就是 `SV_VertexID`；`BaseVertexLocation` 的 3 只进取数地址，列取第 3、7、5 项），行取第 1、2 项。判 256 个像素：18 个写过的像素与 `ids_expect.out` 相同，其余 238 个像素为 0。
   - `input_ids_dxbc`：与 `input_ids` 同一份 HLSL（`hlsl\input_ids_vs.hlsl`、`hlsl\input_ids_ps.hlsl`）由 fxc 按 `vs_5_0` 与 `ps_5_0` 编成 DXBC，按同一条流程运行：布局、缓冲与两次绘制相同，判法相同。DXIL 与 DXBC 两种着色器采用同一条翻译路径，两条都要对。
   - `input_step`：输入布局七个元素——`COL` 在输入槽 0、按顶点、`R32_FLOAT`、一项 0（顶点段取一次，位置只乘 1e-6 加进 z，使布局的第 0 个元素是顶点段读取的按顶点元素）；槽 1～6 都是按实例的 `R32_UINT`，第 k 项存 k，步进率依次 0、1、2、3、7、`0xffffffff`。六个元素的语义都是 `STEP` 加下标 1～6：语义名的末尾数字是语义下标，HLSL 里的 `STEP1`～`STEP6` 编译成名字 `STEP`、下标 1～6，布局元素写 `STEP1`～`STEP6` 配下标 0 时签名对不上，运行时以 `E_INVALIDARG` 拒绝建管线状态（电脑上 WARP 实测）。`DrawInstanced(1, 7, 0, 5)`：第 i 个实例的元素号是 `5 + (步进率 == 0 ? 0 : i / 步进率)`。第 i 个实例的点画在第 i 列（`SV_InstanceID` 从 0 起）、第 0 行；槽 1～4 的值写进第一个渲染目标的 `uint4`，槽 5～6 的写进第二个渲染目标（16×16 `R32G32_UINT`）的 `uint2`。判两个渲染目标各 256 个像素：7 个写过的像素与 `ids_expect.out` 的 `input_step` 一段相同，其余全 0。
   - `input_gs`：两份带几何段的管线状态，各录一次绘制：第一份的布局、顶点着色器与绘制取 `input_ids` 的第一次绘制（`DrawInstanced(4, 3, 5, 7)`），第二份取 `input_step` 的全部；两份都多一个把点原样输出的几何着色器（`gs_6_0`，`maxvertexcount(1)`，透传 `SV_Position` 与 `nointerpolation` 的各一组值）。判法与那两项相同，期望值取 `ids_expect.out` 的同一段。本驱动建几何着色器或有几何段的管线状态失败时打 `SKIP` 并写 `reason=gs_pso hr=…`（同 `-gts` 的 `gts_gs` 与 `gts_vp`）；WARP 上同一情况判失败。用途：PanVK 在管线带几何段时改用软件顶点着色器（`panvk_instance_attrib_get` 的 `sw_vs` 一支），基值与步进率经过另一条路径。
   - `input_formats`：先对 47 个允许格式与 29、65、67 三个禁止格式查 `CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT)`，按必需、可选、禁止三档判定：44 个必需格式在全部适配器上 `Support1` 均须含 `D3D12_FORMAT_SUPPORT1_IA_VERTEX_BUFFER`；85 `B5G6R5_UNORM`、86 `B5G5R5A1_UNORM`、115 `B4G4R4A4_UNORM` 三个可选格式在非 WARP 适配器上查询成功即可，`ia_vertex` 为 1 或 0 均合法（WARP 上维持双口径判据）；29、65、67 三个禁止格式在非 WARP 适配器上须成功返回且 `ia_vertex=0`（WARP 上仅打印）。随后仅对 `ia_vertex=1` 的允许格式建立绘制管线并录制绘制（`ia_vertex=0` 的可选格式跳过建管线、跳过绘制、回读时不判定其所属渲染目标上的两个像素点，避免建管线拒绝导致设备移除）：一个元素 `V`（输入槽 0、按顶点、偏移 0、取数格式是被测格式本身），顶点与像素着色器按格式类别取 `float4`、`uint4`、`int4` 三份之一，像素写进 16×8 的 `R32G32B32A32_FLOAT`、`_UINT`、`_SINT` 三个渲染目标中对应的一个。每个支持格式两个顶点（模式 A 取中间值、模式 B 取全 1 位或最负值，`ia_expect_c.out` 的两行），点的列 = (格式序号 % 8) × 2 + `SV_VertexID`、行 = 格式序号 / 8（根常量传入格式序号）。判：整数格式逐位相同；浮点、UNORM、SNORM 的读数与期望位模式的差不超过 1 个 ULP（WARP 实测 `max_ulp` 为 1，来自 `R16G16B16A16_SNORM`；硬件的偏差记进明细行）；`B8G8R8X8_UNORM` 的第四分量为 `0x3f800000`；85、86、115 三个格式在 WARP 上判观察值（双口径判据表见下文）。
   - `input_offsets`：布局槽 0 五个元素——A `R8_UNORM` 追加 0、B `R32_FLOAT` 追加 4、C `R16G16_UINT` 显式 8、D `R8_UINT` 显式 2、E `R32_UINT` 追加 4（前一元素是 D：终点 3 按 min(4, 元素字节数) 对齐回 4，与 B 同一字节）。顶点缓冲每顶点 16 字节：A 在 0、D 在 2、B 在 4（E 以同一偏移读同四个字节）、C 在 8，其余字节是不被读取的填充。画两行：第一行是步长 16 视图的 4 个顶点（各取自己的记录），第二行是步长 0 视图的 4 个顶点（都取第 0 条记录）。判五个读数与按偏移从缓冲里取出的值相同（E 与 B 的位相同）。
   - `input_unused`：布局三个元素——`POS`（槽 0、`R32G32_FLOAT`、追加 0）、`EXTRA`（槽 0、`R32G32B32A32_FLOAT`、追加 8，顶点着色器不声明）与 `COLOR`（槽 0、`R32_UINT`、追加 24），每顶点 32 字节，`EXTRA` 的 16 个字节填 `0xC0`。布局里未被着色器声明的元素合法，管线状态须建成；判 `COLOR` 从偏移 24 读出（读到了 `EXTRA` 在偏移 8 的字节即失败）。开发板实测 D3D12 运行时在调用 `pfnCreateElementLayout` 之前剔除了未被读取的 `EXTRA`，向驱动传入 2 个元素并保留 `COLOR` 的显式偏移 24。
   - `input_missing`：顶点着色器声明 `MISSF`（`float4`）与 `MISSU`（`uint4`），布局仅有 `POS`。运行时对缺失输入的管线状态要么建成、要么拒绝：建成时两个输入读出全 0，判两个渲染目标各 256 个像素；拒绝时判返回值与 WARP 实测相同（`E_INVALIDARG`，`0x80070057`）且设备未移除，读数不判。拒绝是运行时的行为、与驱动无关，开发板上相同（运行时在调用驱动之前拒绝，驱动没有收到这份建管线调用）。
   - `input_unbound`：布局 `POS`（槽 0）与 `B`（槽 2、`R32G32B32_FLOAT`）；三次绘制各画到不同像素：槽 2 不绑（`IASetVertexBuffers` 传 `BufferLocation` 为 0 的视图）时 B 的读数按双口径判（判据表见下文），绑上 (1.5、2.5、3.5) 时读出 (1.5、2.5、3.5、1.0)，再解除又回到不绑的判法。
   - `input_oob`：槽 1 按顶点的 `R32G32B32_FLOAT`，视图 `SizeInBytes` 仅够 2 个顶点；`DrawInstanced(4, 1, 0, 0)` 时界内顶点 0、1 在全部适配器上读出缓冲内容（第四分量取缺省 1.0），越界顶点 2、3 按双口径判（判据表见下文）：WARP 上四分量判 `(0、0、0、1.0)`，非 WARP 硬件适配器上前三个非缺失分量判 `0`、第四个缺失分量不计入 `mismatch` 并在运行行以 `oob_a` 写出观察值。
5. 每项结束时核对设备未被移除。释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-INPUT`。行格式：
  - 建立行（每份管线状态一行；`input_gs` 有两行）：`a<序号> test=<子测试名> stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> ib_hr=0x<8 位> rs_hr=0x<8 位> pso_hr=0x<8 位> shader=<顶点>,<几何>,<像素> row_pitch=<字节> removed=0x<8 位>`。不带几何段的项几何一段写 `-`；没有索引缓冲的项 `ib_hr` 写 `0x00000000`；`removed` 是建完之后 `GetDeviceRemovedReason` 的返回值。
  - 运行行（每个渲染目标一行）：`a<序号> test=<子测试名> rt=<目标号> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数> first=<x>,<y> got=<各分量> want=<各分量> removed=0x<8 位>`（`input_oob` 的运行行在 `removed=` 之前另写 `oob_a=0x<8 位>`，当两个越界顶点的第四分量不同时写 `oob_a=0x<8 位>,0x<8 位>`）。`input_ids`、`input_ids_dxbc`、`input_unused`、`input_unbound` 与 `input_oob` 各一行（`rt=0`），`input_step`、`input_offsets` 与 `input_missing`（建成时）各两行（`rt=0` 与 `rt=1`），`input_formats` 三行、`input_gs` 三行（三个渲染目标各一行）；整数格式的读回逐位比对，16×16 渲染目标的 `judged` 都是 256，`input_formats` 的 16×8 渲染目标是 128。不符时 `first`、`got`、`want` 写第一个不符像素的坐标、读回值与期望值，全部符合时写 0。
  - `input_formats` 的行：先输出 50 行格式支持行 `a<序号> test=input_formats format=<格式号> name=<格式名，表外的三个写-> support_hr=0x<8 位> support1=0x<8 位> ia_vertex=<0 或 1> judged=<0 或 1>`；再按允许表顺序输出 `item=<格式名> stage=pso` 行（`ia_vertex=1` 的格式写 `hr=0x<8 位> removed=0x<8 位>`，建到失败的格式为止；`ia_vertex=0` 的格式不建管线，写 `skipped=1 ia_vertex=0 removed=0x<8 位>`）；汇总的建立行 `a<序号> test=input_formats stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> vb_hr=0x<8 位> rs_hr=0x<8 位> pso_ok=<建成份数>/<支持数> total=47 row_pitch=<字节> removed=0x<8 位>`（核对建成份数等于 `ia_vertex=1` 的允许格式数）；汇总行 `a<序号> test=input_formats stage=run formats=<支持数>/47 vectors=<支持向量数>/94 mismatch=<不符的向量数> max_ulp=<浮点类的最大 ULP 距离> max_ulp_fmt=<格式名> removed=0x<8 位>`，WARP 上 `removed=` 之前另写 `d3d9x_warp=3`（85、86、115 三个格式的 6 个向量按 WARP 观察值判定的个数，判定见下文的判据表）。`input_formats` 的 16×8 渲染目标每张 128 个像素，某个可选格式报告 `ia_vertex=0` 时跳过它所属渲染目标上的 2 个像素点（例如 `B4G4R4A4_UNORM` 报告 0 时 `rt=0` 的 `judged=126`，`rt=1` 与 `rt=2` 的 `judged=128`）。
  - `input_missing` 在运行时拒绝时另有一行 `a<序号> test=input_missing stage=judge pso_hr=0x<8 位> want_hr=0x<8 位> removed=0x<8 位> rejected=1`；建成时没有这一行，以两行运行行代替。
- 建对象失败在 WARP 上判 `FAIL`，本驱动上打 `TEST <子测试名> SKIP <原因>` 且不计入 `pass` 与 `fail`：`input_gs` 的管线状态建不成写 `reason=gs_pso hr=0x<8 位> removed=0x<8 位>`，其余写失败的一步（`reason=target`、`reason=pass`、`reason=vb`、`reason=index`、`reason=rs`、`reason=pso`）与 `hr`。`input_formats` 对 `ia_vertex=1` 的某个格式无法创建管线状态时汇总建立行写 `pso_ok=<n>/<支持数> total=47`，失败格式的 `item=` 行写出 `hr`，WARP 上判 `FAIL`（`reason=pso item=<格式名> hr=…`）、本驱动上打 `SKIP`。建不成设备、适配器最高只到核心级或给了 `-core` 时十项各打一行 `TEST <子测试名> SKIP a<序号> hr=<建设备的返回值>`，核心级时行末写 `reason=core_level`。
- 绘制只落在本程序自建的离屏纹理上，结果只落在本程序自建的回读缓冲上。

### `input_unbound`、`input_formats` 与 `input_oob` 的双口径判据

`-input` 的十项里有三处按适配器分流（判法按 `-warp` 的目标分流，与 `gfx_reject` 期望表、`input_missing` 的运行时判法同一取舍）：

| 判据点 | 电脑上的 WARP（实测） | 本驱动 `11_0` 与其它非 WARP 适配器 | 依据 |
|---|---|---|---|
| `input_unbound`：未绑定的槽 2（第 0、2 列的两次绘制，`BufferLocation` 为 0 的视图与从未绑定两种情形读数相同） | B 读 `0,0,0,0x3f800000`：前三分量 0，第四分量是缺省 1.0 | B 读 `0,0,0,0`，第四分量也是 0 | D3D11.3 功能规范 8.20：未绑定的槽每个分量读 0、缺省不适用。WARP 对未绑定的槽套用了缺分量的缺省（8.19.2），与规范不符，WARP 一行按观察值判 |
| `input_formats`：85 `B5G6R5_UNORM`、86 `B5G5R5A1_UNORM`、115 `B4G4R4A4_UNORM`（三个可选格式）与 29、65、67（三个禁止格式） | 三个可选格式读 `0,0,0,0x3f800000`、逐位比对（汇总行 `formats=47/47 vectors=94/94` 与 `d3d9x_warp=3`）；29、65、67 为 `judged=0` 仅打印 | 三个可选格式允许 `ia_vertex` 为 1 或 0：`ia_vertex=1` 时建管线、绘制并按 `ia_expect_c.out` 位模式判，`ia_vertex=0` 时跳过建管线、绘制与对应两像素判定（Mali Valhall v10 上 85、86 报告 1 并通过，115 `B4G4R4A4_UNORM` 因硬件无顶点取数报告 0，汇总行 `formats=46/47 vectors=92/94`）；29、65、67 为 `judged=1` 且须满足 `ia_vertex=0` | 微软格式支持表将 85、86、115 列为可选，将 29、65、67 列为不允许；Mali Valhall 硬件 `RGBA4_UNORM` 无顶点属性取数单元（开发板实测取数返回全 0，`pan_format.c` 不含顶点缓冲标志）。WARP 实际没有这三个格式的 IA 取数：全新 WARP 设备上无 `IA_VERTEX_BUFFER` 位且建管线返回 `E_INVALIDARG`，先执行过别的绘制后能力位又出现、管线建成，两种设备状态下读数都是 `0,0,0,缺省 1.0` |
| `input_oob`：越界的顶点 2、3（第 0 行第 2、3 列；界内第 0、1 列在全部适配器上均判缓冲值与缺省 `0x3f800000`） | 四分量逐位比对 `0,0,0,0x3f800000`（`oob_a=0x3f800000`） | 前三个非缺失分量逐位比对 `0,0,0`，第四个缺失分量不计入 `mismatch`，在运行行记录观察值（Mali Valhall v10 上开发板实测返回全 0，写出 `oob_a=0x00000000`） | D3D11.3 功能规范 8.19.2 规定越界取数非缺失分量返回 0、缺失分量返回缺省值；Vulkan 仅在启用 `robustBufferAccess2` 时保证越界顶点输入为缺失分量补 `(0,0,1)` [参考: ext-src\vulkan-docs\chapters\shaders.adoc:2310-2312]。PanVK 仅在 `PAN_ARCH >= 11` 报告 `robustBufferAccess2`，Mali Valhall v10 硬件属性加载超出 `Buffer.Size` 时直接返回 `(0,0,0,0)`（见[顶点输入的设计](../../gfx-shaders/input-layout/design.md)） |

- `input_missing` 的判据不按适配器分流：拒绝来自运行时（建成时判读数、拒绝时判 `pso_hr=0x80070057` 与 `removed=0x00000000`），WARP 与开发板相同，驱动没有收到这份建管线调用。
- 其余七项（`input_ids`、`input_ids_dxbc`、`input_step`、`input_gs`、`input_offsets`、`input_unused` 与 44 个必需格式、88 个向量的 `input_formats` 主体）及 `input_oob` 的界内顶点在 WARP 与本驱动上同一判据。

## `-gts` 的步骤

`-gts` 与 `-gfx`、`-draw` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同；明细行的前缀是 `D12P-GTS`。整组离屏运行，不建窗口。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时三十项各打一行 `SKIP` 并写 `reason=core_level`，否则各打一行 `SKIP` 与建设备的返回值。
3. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时三十项各打一行 `SKIP` 并写 `reason=core_level`，释放设备，不建任何对象。
4. 依次运行三十项子测试，各打印明细行与一行 `TEST`。每项自己建一套对象并整组拆掉：64×64 单采样的 `R8G8B8A8_UNORM` 提交纹理作渲染目标，每段清为黑，整张一个视口与裁剪框（`gts_vp`、`gts_vp_vs` 与 `gts_tess_vp` 两个；`gts_tess_winding` 在每次绘制前各设半张的视口与裁剪框），深度关，没有输入布局（`gts_tess_cp` 例外：一列 `VALUE` 的 `R32_FLOAT` 输入布局与一个顶点缓冲；`gts_adj` 例外：`POSITION` 的 `R32G32_FLOAT` 与 `COLOR` 的 `R32G32B32A32_FLOAT` 两列、步长 24 的一个顶点缓冲）；剔除关，`gts_tess_winding` 例外（剔除背面、`FrontCounterClockwise` 为假）。细分的十一项管线状态带外壳与域段、`PrimitiveTopologyType` 为补丁，绘制前按补丁的控制点数设补丁拓扑；域段声明与外壳段补丁常量输出逐项一致的补丁常量输入（运行时的外壳到域链接检查比其他阶段严格，缺了以 `E_FAIL` 拒绝）。`gts_tess_spacing`、`gts_tess_cull` 与 `gts_tess_cp` 三项的根签名另带一个域段可见的根 UAV（`u0`、space0；图形管线状态的根 UAV 只能落在这一个寄存器），读写默认堆上的一块缓冲：每次绘制前经上传堆的全 0 拷贝清零、绘制后把这段拷进回读堆的一次区间，判定都在主机侧做（渲染目标仍然绑定并清为黑，像素不判）。像素中心在 NDC 的 ((x + 0.5) / 32 - 1, 1 - (y + 0.5) / 32)，NDC 的 0.25 是 16 个像素。开始前查 `GetDeviceRemovedReason`，换设备的规则与 `-gfx` 相同。
   - `gts_gs`：顶点着色器输出 NDC 原点处的一个点，以点列表画一个点；几何着色器把它扩成以该点为中心、NDC 半宽 16/64 的三角带（4 个顶点），顶点色绿。几何着色器只能输出点、线段条与三角条 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:12391]。判第 24～39 列与第 24～39 行围出的 16×16 像素区全绿、其余全黑；四边形的边落在像素中心之间，4096 个像素都判。
   - `gts_vp`：设两个视口（左半、右半各 32×64）与两个一一对应的裁剪框，以点列表画两个点；几何着色器把每个点扩成覆盖整个视口的三角带，`SV_ViewportArrayIndex` 取 `SV_PrimitiveID`，顶点色按视口号取红与绿。视口与裁剪框由几何着色器输出的下标按图元选取，只有几何着色器能给出这个下标 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13481]。判左半全红、右半全绿；两个视口的边界在整像素上，4096 个像素都判。视口或裁剪框没生效、下标没传到光栅化时两半的颜色或位置会对不上。
   - `gts_vp_vs`：不带几何段，视口与裁剪框同 `gts_vp`。先查设备的 `D3D12_FEATURE_D3D12_OPTIONS`，打印 `stage=cap opt_hr=0x<8 位> vp_rt_index=<0 或 1>`；`VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation` 为假时打 `SKIP reason=vp_rt_index_cap`，不计入。为真时以三角形列表画 6 个顶点：顶点着色器按顶点号画两个各自覆盖整张 NDC 的大三角形（两个三角形的位置相同），前三个顶点的 `SV_ViewportArrayIndex` 为 0、后三个为 1；像素着色器读同一个系统值，视口号 0 输出红、1 输出绿。判左半全红、右半全绿，4096 个像素都判；视口号没有传到光栅化时两个三角形都画进视口 0，右半为黑。两段的签名：顶点着色器（`gts_vpidx_vs`）输出 `SV_Position`（寄存器 0）与 `SV_ViewportArrayIndex`（寄存器 1）；像素着色器（`gts_vpidx_ps`）的输入用同一个结构，`SV_ViewportArrayIndex` 同样在寄存器 1。运行时建管线状态时要求同一语义在前后两段的签名里落在同一个寄存器：像素段只声明视口号时它落在寄存器 0，运行时以 `E_INVALIDARG` 拒绝，调试层的原因是 `CREATEGRAPHICSPIPELINESTATE_SHADER_LINKAGE_REGISTERINDEX`。
   - `gts_clip`：不带几何段。顶点着色器按顶点号生成覆盖整张的两个三角形，`SV_ClipDistance0` 取位置的 x（NDC 的 x），插值之后小于 0 的部分不被光栅化 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:13349]，因此左半被裁掉。判左半（第 0～30 列）全黑、右半（第 33～63 列）为三角颜色；第 31 与 32 列夹着裁剪平面，这两个像素的取舍由运行时决定，不判，共判 3968 个像素。像素着色器用 `-gfx` 的 `gfx_color_ps`。
   - `gts_adj`：四种带邻接的拓扑（`LINELIST_ADJ`、`LINESTRIP_ADJ`、`TRIANGLELIST_ADJ`、`TRIANGLESTRIP_ADJ`）各画一个图元；线的两种用 `LINE` 类型的管线状态、三角形的两种用 `TRIANGLE` 类型的，顶点着色器 `gts_adj_vs` 把顶点缓冲里的像素坐标换成 NDC，像素段用 `gts_color_ps`。邻接顶点只供几何段读取 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:10615]。两种情形各画进一张目标，画面都是静止的色块。没有几何段一种：线段 (10,18.5)-(24,18.5) 红、(10,40.5)-(24,40.5) 蓝，三角形 (36,6)(58,6)(58,28) 绿、(36,36)(58,36)(58,58) 黄，邻接顶点（白色）放在图元外侧；判两条线第 12～21 列为线色（端点附近与上下相邻两行不判）、三角形内侧超过 1 个像素处为三角形色、外侧超过 1 个像素与其余像素为黑，共判 3700 个像素，邻接顶点被当作图元的顶点画出时多出的线段与三角形落在判黑的像素上。带几何段一种：`gts_adj_line_gs`（`lineadj`）把线段扩成上下各 3 个像素的矩形，`gts_adj_tri_gs`（`triangleadj`）画三个真顶点的三角形，颜色逐通道读邻接顶点（每个邻接顶点只有被读的通道是 0 或 1、其余是 0.5），期望红、黄、绿、青，邻接顶点没有交到几何段或次序错了时对应通道是 128；三角形带只有一个图元时几何段的输入次序是 0、1、2、5、4、3 [参考: ext-src/vulkan-docs/chapters/drawing.adoc:711-713]。矩形的边在像素边界上全部判，三角形同前，共判 3788 个像素。两种情形都通过才 `PASS`；本驱动上带几何段一种建不成管线状态时打 `SKIP reason=gs_pso`，原因末尾写 `case=plain:PASS`（没有几何段一种先运行，通过之后才运行带几何段一种，SKIP 不盖掉它的结论），WARP 上判 `FAIL`。
   - `gts_tess_quad`：带外壳与域段。4 控制点的补丁按 4 控制点补丁拓扑画 `DrawInstanced(4, 1, 0, 0)`；控制点在 NDC 四角，四边形域、整数划分、四条边与内部的因子都是 4、输出顺时针三角形；域段对四个控制点双线性插值出位置，颜色取 (u, v, 0.5, 1)。因子排列见 10.10 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:11616]。控制点在 NDC 四角时像素中心的 (u,v) 恰为 ((x + 0.5) / 64, (y + 0.5) / 64)，判全部 4096 个像素的各通道与该公式的 UNORM8 值相差不超过 1（插值的舍入由每通道容差 1 吸收）；划分方式、域点数或插值任一不对时渐变与公式对不上。
   - `gts_tess_points`：同一域与控制点，整数因子 2、输出点模式（输出拓扑为点），画 9 个域点各成一个点图元。域段把域点 (u,v) 放到像素中心 (8+24u+0.5, 8+24v+0.5)，点图元各盖住所在的那一个像素。判第 8、20、32 三行三列组合出的 9 个像素为绿色、其余为清除色，4096 个像素都判。
   - `gts_tess_lines`：等值线域、线密度 4、线细节按整数划分取 1，2 控制点的补丁画 `DrawInstanced(2, 1, 0, 0)`。等值线的两个因子都在 `SV_TessFactor` 里：第一个分量是线密度、第二个是线细节 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:11636]；域点的 x 是线上位置、y 是线的位置，都归一到 0～1，密度 4 的四条线在 v = 0、0.25、0.5、0.75，V=1 处不生成线 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:11816]。线 i 画在第 4 列左缘（x=4）到第 60 列左缘（x=60）、连续像素行 8+48v 的中心上。判四行（8、20、32、44）的第 6～57 列为红色、这四行以外全为清除色；端点附近与行内其余列不判，共判 4048 个像素。WARP 上等值线细分不产出图元，这一项整项打 `SKIP reason=warp_isoline`（见下文的平台缺陷）；其余适配器完整判定，Intel UHD Graphics 770 实测只画出第一条线（后三条缺失），照实判 `FAIL`。
   - `gts_tess_winding`：三角域、因子 1（一个三角形），域段位置取 u·A+v·B+w·C，A、B、C 围出一个盖住整张渲染目标的三角形（屏幕坐标里顺时针）。两份外壳只差输出拓扑（`triangle_cw` 与 `triangle_ccw`），共用其余各段，在同一张目标上各画进一个 32×64 的半区：左半用顺时针的一份、右半用逆时针的一份，剔除背面、`FrontCounterClockwise` 为假。输出拓扑定细分器生成三角形的绕向，D3D 的正面判法（正面为顺时针）下顺时针的一半画出、逆时针的一半被剔除 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:11811]。判左半全绿、右半全黑，4096 个像素都判；WARP 上的结果与这一分析期望不同时细分在这台设备上不可用。
   - `gts_tess_primid`：3 个 16×16 像素的四边形补丁 × 2 个实例，按 4 控制点补丁拓扑画 `DrawInstanced(12, 2, 0, 0)`（每实例 12 个顶点 = 3 个补丁 × 4 个控制点）；四边形域、整数因子 1，域段对控制点双线性插值（补丁 p 占第 16p～16p+15 列，实例经顶点段整体下移 16 行）。补丁拓扑时 `SV_PrimitiveID` 从外壳段起是补丁号 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:12164]，像素段按补丁号取 R = (pid % 3) * 0.25 + 0.25。判三个条带（第 0～47 列 × 第 0～31 行）的 R 为 64、128、191 且两个实例相同、其余为清除色，4096 个像素都判；图元号跨实例连续时不复位也不影响判据（pid % 3 不变）。
   - `gts_tess_gs`：三角域、因子 1、3 个补丁，几何段直通并按几何输入的 `SV_PrimitiveID` 取色，R 的期望值同 `gts_tess_primid`（64、128、191）；域段之后几何段读到的补丁号同一来源。每个补丁画出的三角形在它自己的 16×16 条带（第 16p～16p+15 列、第 0～15 行）之内：底边贴条带下缘、顶点在条带中线上方远处，不越出条带；判像素中心落在哪个补丁的三角形内（三角形的边都不穿过像素中心，判定是确定的），4096 个像素都判。带几何段与细分的管线状态建不成时打 `SKIP reason=tess_gs_pso`。
   - `gts_tess_vp`：两个视口（左半、右半各 32×64）与两个一一对应的裁剪框，2 个各自覆盖整张 NDC 的四边形补丁画 `DrawInstanced(8, 1, 0, 0)`；域段位置双线性插值、`SV_ViewportArrayIndex` 取 `SV_PrimitiveID`，像素段按视口号取红与绿，域段输出与像素段输入的签名里 `SV_Position` 与 `SV_ViewportArrayIndex` 在同一寄存器（0 与 1）。判左半全红、右半全绿，4096 个像素都判。设备的 1006 不报视口号一位时打 `SKIP reason=vp_rt_index_cap`（照 `gts_vp_vs`）。
   - `gts_tess_spacing`：等值线的划分与域点，判据是域段的 UAV 写入、不判光栅线（WARP 的等值线因子互换缺陷照判，见平台缺陷）。十次绘制各一个 2 控制点的补丁、`DrawInstanced(2, 1, 0, 0)`：前八次线密度 1、线细节按四种划分各取一档（整数 3、整数 2.5、2 的幂 3、分数奇 3.5、分数偶 4.5、整数 100、分数偶 1、分数奇 64），后两次整数划分、线密度 4 与 70（细节 1）。域段把每个域点的 `SV_DomainLocation` 的 (u,v) 原样写进根 UAV（原子计数器取下标，条目自字节 16 起每条 8 字节），每次绘制前清零、绘制后拷进回读堆的一次区间，主机判：域段调用数落在 [不同域点数, 2 × 段数 × 线条数] 之内（输出拓扑是线：D3D11.3 功能规范 20.4.7 规定调用数落在 "infinite cache & no cache" 两个数之间 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:18156-18157]，并写明线与三角输出时同一域点可以重复调用、每次重复都计一次调用，只有点输出才要求每个域点恰好一次 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:18215-18222]；下限是每点一次，上限是每条线段的两个端点各一次）、去重后不同 (u,v) 的个数（每条线段数 + 1 个点，线条数是线密度向上取整并钳到 [1, 64]，规范 11.6 与 11.7.11.2）、不同 u 的个数（前八次为段数 + 1，段数按 11.7.10 取整）、整数与 2 的幂的 u 逐位等于 i/段数 的 16 位定点浮点（16 位定点的分母 2^16，浮点恰能逐位表示）、线密度 4 的 v 逐位取 0、0.25、0.5、0.75 与线密度 70 的 64 个不同 v，以及每一次的规范 11.7.13 clean 要求（每个 u 的 1-u 也在集合里）。WARP 上十次的不同域点数全部不符（因子互换），整项打 `SKIP reason=warp_isoline`，实测的十次不同域点数与各自的期望写进 `stage=warp_isoline` 行，不计入；其余适配器完整判定。每次绘制打一行 `a<序号> test=gts_tess_spacing draw=<0～9> part=<划分> invocations=<域段调用数> distinct_points=<不同 (u,v) 个数> distinct_u=<个数> distinct_v=<个数>`（调用数越界时 `why` 另带前四个条目的原始位型）。
   - `gts_tess_cull`：剔除。三角域、整数划分的 5 个补丁一次绘制（`DrawInstanced(15, 1, 0, 0)`、3 控制点补丁拓扑），第一条边的因子依次 0、-1、NaN、4、4，第五个补丁的内因子是 NaN（其余内因子 4；因子经控制点从顶点段传给外壳段的补丁常量阶段）。域段按 `SV_PrimitiveID` 对根 UAV 的第 pid 个双字原子加一。补丁 p 的计数在回读的第 p 个双字（字节偏移 4 × p）。判前三个计数为 0（任一边因子 <= 0 或 NaN 时剔除补丁，规范 11.7.11.2）、第四个落在 [19, 72]（各因子 4：19 个不同域点、24 个三角形）、第五个落在 [13, 36]（内因子为 NaN 按下限 1 钳制、不剔除，规范 11.7.11.3；内区收成一个中心点，13 个不同域点、12 个三角形）；两个范围是规范 20.4.7 的 "infinite cache & no cache" 两界 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:18156-18157]：下限是不同域点数，上限是每个三角形的每个顶点各一次。所有适配器同样判定。像素不判，一次绘制打一行 `a<序号> test=gts_tess_cull patch0=<计数> … patch4=<计数>`。
   - `gts_tess_cp`：控制点与补丁常量。N=1、3、4、16、32 各一份外壳（输入与输出控制点同为 N；N=3 的一份在建立行，其余四份在 `stage=pso_extra` 行），每份画 2 个补丁（`DrawInstanced(2N, 1, 0, 0)`、N 控制点补丁拓扑）；顶点缓冲 64 个值，第 e 个元素是 e+1，经 `VALUE` 输入布局进顶点段，补丁常量阶段求 N 个输入控制点的和（四边形域因子全 1），域段把和按 `SV_PrimitiveID` 写进根 UAV。判两个补丁的和是 N*(p*N) + N*(N+1)/2 且第三补丁的计数仍为 0（补丁 p 的控制点值是 p*N+1～p*N+N，求和得此式；全是小整数，浮点逐位确定）。像素不判，每次绘制打一行 `a<序号> test=gts_tess_cp n=<N> patch0=<和> patch1=<和> patch2=<0>`。原计划的输出控制点 0 的一份外壳（输入 3 个控制点）dxc 以 control points 数不在 [1..32] 拒绝，这份去掉。
   - `gts_tess_stats`：管线统计。四边形域、整数划分、各因子 4、2 个 16×16 像素的补丁（顶点段同 `gts_tess_primid`、外壳与域同 `gts_tess_quad`，4 控制点补丁拓扑、`DrawInstanced(8, 1, 0, 0)`，两个补丁整块在视口内），`D3D12_QUERY_TYPE_PIPELINE_STATISTICS` 前后包住这一次绘制，解析进回读堆按 11 个 64 位计数读回。每补丁 25 个不同域点、32 个三角形（规范 11.7.2、11.7.6 的同心环三角化）。判（规范 20.4.7，调用数取 "infinite cache & no cache" 两界 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:18156-18157]）：`HSInvocations` 为 2（每补丁一次）；`DSInvocations` 落在 [50, 192]（下限是不同域点数，上限是每个三角形的每个顶点各一次）；`CInvocations` 为 64（细分之后送进裁剪的三角形）；`CPrimitives` 为 64（三角形都在视口内，不被切分或丢弃）。其余七项只打印（统计行同 `-qry` 的 `qry_stats`）。所有适配器同样判定。统计查询堆建不成时打 `SKIP reason=query_heap`，不计入。
   - `gts_tess_fxc`：fxc 编的管线。与 `gts_tess_quad` 同形的四边形域补丁，四个阶段都用 fxc 编的 SM 5.0（`vs_5_0`、`hs_5_0`、`ds_5_0`、`ps_5_0`；外壳带分叉与合并阶段）。顶点与像素也编 DXBC 是因为运行时拒绝 DXBC 与 DXIL 在同一份管线状态里混用（只把外壳与域两段换成 fxc 时 `CreateGraphicsPipelineState` 以 `E_INVALIDARG` 拒绝，WARP 实测）。判据与 `gts_tess_quad` 相同（全部 4096 个像素的渐变）。建立行之前另有一行 `a<序号> test=gts_tess_fxc stage=prog vs=<主.次> hs=<主.次> ds=<主.次> ps=<主.次>`：从容器的程序块（`SHEX`）读出的主次版本，开发板上由驱动日志取回运行时交给驱动的程序版本，与此行对照。
   - `gts_tess_indirect`：间接绘制。`D3D12_INDIRECT_ARGUMENT_TYPE_DRAW` 的命令签名（步长 16，一个 `D3D12_DRAW_ARGUMENTS`；签名不带根签名，原因见 `-indir` 组），两次 `ExecuteIndirect` 各画一份：`gts_tess_quad` 的补丁（4 顶点，判渐变）与 `gts_tess_gs` 的形状（9 顶点，判补丁号的三角形），各画进一张目标。判两张读回与直接绘制的期望逐像素相同。命令签名或参数缓冲建不成时打 `SKIP reason=indirect_draw`，不计入。
   - `gts_tess_queues`：双队列。两条直接队列各录一张命令列表，各画一次 `gts_tess_quad` 的补丁（渐变）与一次线框填充（`D3D12_FILL_MODE_WIREFRAME`）的细分三角（绿、画在渐变之上），画进各自的目标；两条一起提交（各自队列的 `ExecuteCommandLists` 都返回之后再等待）、各自等待，重复 20 遍。判每一遍两边读回的渐变不符像素数（线框覆盖的像素）都与第一遍相同且小于整张。每遍打一行 `a<序号> test=gts_tess_queues round=<0～19> a_mismatch=<个数> b_mismatch=<个数> judged=<判过的像素数>`。
   - `gts_so_vs`：没有几何段，一块 72 字节的流输出缓冲。顶点着色器（`gts_so_vs`）按顶点号输出 `SV_Position = (v == 1 ? 1 : -1, v == 2 ? 1 : -1, 0, 1)` 与 `TEXCOORD0 = (v, 2v, 3v, 7)`；流输出声明是 `SV_Position` 的第 0 分量起的两个分量、一个间隔条目（跳过一个双字、输出内存不变）与 `TEXCOORD0` 的第 1 分量起的三个分量，步长 24。以三角形列表画 3 个顶点，判 3 × 24 字节的每个双字（位置的 x 与 y、间隔占的 `0xCDCDCDCD`、`2v`、`3v`、`7`）与填充大小 72。
   - `gts_so_gs`：几何段、两条流各一块缓冲。几何段（`gts_so_gs`）有两个 `inout PointStream` 输出参数——dxc 交出的 DXIL 里 `OutputStreamMask=3`、两处 `dx.op.emitStream` 的流号是 0 与 1——每次调用只往一条流发点：pid 偶数走流 0、奇数走流 1。`TEXCOORD0 = (pid, 1, 2, 3)` 写进流 0 的缓冲 0（步长 16）、`TEXCOORD1 = (10·pid, 10·pid + 1)` 写进流 1 的缓冲 1（步长 8），`RasterizedStream` 为 0。以点列表画 4 个点：pid 0、2 走流 0，pid 1、3 走流 1，判缓冲 0 的两项（2 × 16 = 32 字节，`(0,1,2,3)` 与 `(2,1,2,3)`）与缓冲 1 的两项（2 × 8 = 16 字节，`(10,11)` 与 `(30,31)`），两个填充大小 32、16。一次调用只发一条流是保守写法：同一次调用里向两条流各发一个点的形状在电脑上也写出两条流（WARP、NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770 实测都是 `filled=64,32`、四个点；最小形状是两个 `inout PointStream` 参数、两处 `Append` 各一次、每条流各一个只带自己语义的输出结构）。分流之后每个点的归属只由 pid 决定，判定不依赖适配器对一次调用发多条流的处理。流 2 与流 3 的端到端覆盖缺失；这两个流号按同一段换算代码处理，几何段的行偏移在规则头的单测里以流 2 覆盖。
   - `gts_so_append`：续写与放不下。与 `gts_so_vs` 同一份着色器与声明，缓冲 360 字节（5 个三角形）。先画 2 个三角形（6 个顶点、144 字节），再在一条 `D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0` 查询里画 4 个三角形（12 个顶点）。判填充大小 360、第二次绘制的数据从偏移 144 续写、只写入 3 个整三角形（第 4 个放不下，该流的全部缓冲停止）、查询的数出来的图元数为 3 与需要的图元数为 4。查询的结果另行一行 `a<序号> test=gts_so_append stage=query type=so_statistics_stream0 read_hr=0x<8 位> written=<数> needed=<数> want_written=3 want_needed=4`。
   - `gts_so_stats`：跨渲染通道累加。与 `gts_so_gs` 同一份着色器、声明与两块缓冲；流 0、1、2 的三条流输出统计查询在第一次绘制之前开始，画 2 个点，插一次与查询无关的 16 字节缓冲拷贝（使驱动在这里结束渲染通道、另起一段），再画 2 个点，结束三条查询并一次解析三个槽。两次绘制各 2 个点、`SV_PrimitiveID` 按绘制从 0 起（电脑上 WARP 实测，第二次绘制交来的又是 0、1），每次绘制分别给流 0（pid 0）与流 1（pid 1）各发一个点：判流 0 与流 1 的数出来与需要的图元数都是 2、流 2 都是 0；缓冲 0 的两项都是 `(0,1,2,3)`、缓冲 1 的两项都是 `(10,11)`，填充大小 32、16（每流 2 × 步长）。查询的结果另行一行 `a<序号> test=gts_so_stats stage=query read_hr=0x<8 位> written0=<数> needed0=<数> written1=<数> needed1=<数> written2=<数> needed2=<数> want_written0=2 want_written1=2 want_written2=0`。
   - `gts_so_norast`：不光栅化。与 `gts_so_vs` 同一份着色器与声明，`RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM`、没有像素段。判流输出与 `gts_so_vs` 相同，另判渲染目标的 4096 个像素全是清除色；渲染目标的比对写在同一行的 `px_judged=` 与 `px_mismatch=` 两个字段。
   - `gts_so_ds`：域段直接带流输出。顶点段 `gts_tess_corner_vs`、外壳 `gts_tess_tricw_hs`（三角域、整数划分、因子全 1）、域段 `gts_so_ds_ds`（位置取 u·A + v·B + w·C，`TEXCOORD0 = (u, v, w, 1)`），声明是 `TEXCOORD0` 的四个分量、步长 16，按 3 控制点补丁拓扑画 `DrawInstanced(3, 1, 0, 0)`。判填充大小 48、三个域点的 `(u, v, w)` 作为集合等于 `(1,0,0)`、`(0,1,0)`、`(0,0,1)`（次序不判，三个点须两两不同）。这四个阶段都是 DXIL。本驱动建不成外壳、域着色器或带细分的管线状态时打 `SKIP reason=ds_pso hr=<返回码> removed=<移除码>`，不计入；WARP 上同一情况判失败。
   - `gts_patch_gs`：未细分的补丁送几何段。D3D11.3 功能规范 11.8.1.1 允许没有细分时以补丁作几何段的输入，几何段每块补丁调用一次、以补丁的全部控制点作输入顶点 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:12385-12386]。管线状态的拓扑类型为补丁、没有外壳与域段，按 3 控制点补丁拓扑画 7 个顶点（两个整补丁加一个不成补丁的控制点）；顶点段 `gts_adj_vs` 换坐标，几何段 `gts_patch_gs`（`InputPatch<…, 3>`）以三个控制点为顶点输出一个三角形，颜色的 R、G、B 依次取控制点 0、1、2 的同名通道（每个控制点只有被读的通道是 0 或 1，其余是 0.5）。运行时不接受补丁拓扑配几何段且打开光栅化的管线状态（`E_INVALIDARG`），因此几何段的输出经流输出取回：没有像素段、`RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM`，捕获位置的 xy 与颜色（步长 24，缓冲 168 字节）。判填充大小 144（两个三角形 6 个顶点，第 7 个控制点不成补丁、不输出）与 6 个顶点逐字相同。管线状态建不成时在所有适配器上判 `FAIL` 并写 `reason=patch_gs_pso`；不符时另打一行 `stage=dump`，列出读回的全部 42 个双字。
   - `gts_patch_gs_tri`：`gts_patch_gs` 的对照。几何段逻辑相同、输入为三角形（`gts_patch_tri_gs`），同一组 7 个顶点按三角形列表画，流输出、判据与期望值都与 `gts_patch_gs` 相同，建不成同样判 `FAIL`。两项一过一不过时，错误只在补丁输入一侧。
   - `gts_patch_so`：未细分的补丁直送流输出（规范 11.8.1.2：每个控制点作一个顶点写出，只写整补丁，放不下的补丁整体丢弃 [参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm:12399-12401]）。拓扑类型为补丁、没有外壳、域与几何段，与 `gts_so_vs` 同一份顶点段与声明（步长 24），`RasterizedStream` 为 `D3D12_SO_NO_RASTERIZED_STREAM`。按 3 控制点补丁拓扑画 7 个顶点，缓冲 168 字节（放得下 7 个顶点）：每个控制点作一个顶点写进缓冲，只写整补丁；判填充大小 144、前 6 个顶点逐字与 `gts_so_vs` 的公式相同。管线状态建不成时在所有适配器上判 `FAIL` 并写 `reason=pso`。
   - `gts_patch_so_full`：与 `gts_patch_so` 同一份管线状态，缓冲 120 字节（5 个顶点），在一条 `D3D12_QUERY_TYPE_SO_STATISTICS_STREAM0` 查询里画 7 个顶点（两个整补丁）。缓冲放不下第二块补丁时这块补丁整体不写：判填充大小 72、前 3 个顶点与公式相同、其后 2 个顶点保持填充值 `0xCDCDCDCD`、查询的数出来的图元数为 1 与需要的图元数为 2（电脑上 WARP 实测按补丁计；本驱动同样按整补丁写与计数）。查询的结果另行一行 `a<序号> test=gts_patch_so_full stage=query type=so_statistics_stream0 read_hr=0x<8 位> written=<数> needed=<数> want_written=1 want_needed=2`。建不成时同 `gts_patch_so` 判 `FAIL`。
   - `gts_patch_indirect`：`gts_patch_gs` 的间接绘制。管线状态、输入、流输出与判据都与 `gts_patch_gs` 相同，绘制改为一次 `ExecuteIndirect`（`DRAW` 命令签名、步长 16，参数缓冲里是 7、1、0、0，与直接绘制的参数相同）。驱动在 GPU 上按补丁的控制点数算图元数；判填充大小 144 与 6 个顶点逐字相同。命令签名或参数缓冲建不成时判 `FAIL` 并写 `reason=indirect_draw sig_hr=0x<8 位> args_hr=0x<8 位>`（不打 `SKIP`），建立行之前另有一行 `stage=sig hr=0x<8 位> args_hr=0x<8 位> stride=16 type=DRAW`；管线状态建不成同 `gts_patch_gs`。
   - 流输出六项的公共部分：流输出缓冲是默认堆上的提交缓冲，填充大小放在另一块默认堆缓冲的偏移 0（4 字节，GPU 递增、主机读回）；每项开始前经上传缓冲把数据缓冲填成 `0xCDCDCDCD`、填充大小写 0，两块缓冲经 `D3D12_RESOURCE_STATE_COPY_DEST` 转到 `D3D12_RESOURCE_STATE_STREAM_OUT`，画完转到 `D3D12_RESOURCE_STATE_COPY_SOURCE`，把数据缓冲的全部字节与填充大小拷进回读缓冲，按 32 位双字比对。四个缓冲槽只填声明用到的前几块，其余槽清零（大小 0 即不捕获）。带流输出声明的管线状态的根签名必须带 `D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT`：缺这一位时运行时以 `E_INVALIDARG` 拒绝建管线状态（电脑上 WARP 实测，调试层的校验信息为 `uses stream-output, but the root signature does not have the D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT flag set`），因此这六项的根签名比其余项多这一位；没有像素段的项（几何段与不光栅化两项、域段一项）也照建。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-GTS`。行格式：
  - 建立行：`a<序号> test=<子测试名> stage=setup target_hr=0x<8 位> pass_hr=0x<8 位> rs_hr=0x<8 位> pso_hr=0x<8 位> shader=<顶点>[,<外壳>,<域>][,<几何>],<像素> row_pitch=<字节> removed=0x<8 位>`。细分十一项写外壳与域两段，其余项这两段写 `-`（不带几何段的项在几何一段写 `-`）；`removed` 是建完之后 `GetDeviceRemovedReason` 的返回值。流输出六项的管线状态没有像素段的三项（`gts_so_vs`、`gts_so_append`、`gts_so_norast`）在顶点段之后结束（`shader=` 后面没有像素一段），`gts_so_gs` 与 `gts_so_stats` 写顶点与几何两段、也没有像素一段，`gts_so_ds` 写顶点、外壳与域三段。
  - `gts_vp`、`gts_vp_vs` 与 `gts_tess_vp` 各另有一行 `a<序号> test=<子测试名> stage=viewports count=2 vp0=<左上 x,y,宽,高> vp1=<左上 x,y,宽,高>`；`gts_vp_vs` 与 `gts_tess_vp` 在建立行之前还有一行 `stage=cap`（见上一节）。
  - `gts_tess_winding` 另有一行 `a<序号> test=gts_tess_winding stage=pso2 hr=0x<8 位> removed=0x<8 位>`：第二份管线状态（逆时针外壳）的建立，在建立行之后。`gts_tess_lines` 另有一行 `a<序号> test=gts_tess_lines stage=warp_isoline warp=<0 或 1>`：WARP 的等值线细分核对，在建立行之前。
  - 另建管线状态的项各有一行 `stage=pso_extra`：`gts_tess_spacing` 的九份（其余九次绘制的外壳）与 `gts_tess_cp` 的四份（N=1、4、16、32 的外壳与域），`a<序号> test=<子测试名> stage=pso_extra hr0=0x<8 位>,… removed=0x<8 位>`，在建立行之后；`gts_tess_queues` 的建立行是 `stage=setup target2_hr=… pass2_hr=… pso_quad2_hr=… pso_wire1_hr=… pso_wire2_hr=… removed=…`（第二条队列、目标与另三份管线状态）。
  - 根 UAV 的三项各有一行 `stage=uav hr=0x<8 位> bytes=<字节数> draws=<次数>`（`gts_tess_cp` 还有 `stage=vb` 与 `bytes=256` 一行，`gts_tess_stats` 的对应行是 `stage=qheap hr=… qbuf_hr=…`，`gts_tess_indirect` 的对应两行是 `stage=sig` 与 `stage=args`），在建立行之后。
  - `gts_tess_fxc` 在建立行之前另有一行 `stage=prog vs=<主.次> hs=<主.次> ds=<主.次> ps=<主.次>`（上一节）。
  - WARP 上的平台缺陷核对行（本驱动上没有）：`gts_tess_spacing` 在十行 `draw=` 之后一行 `a<序号> test=gts_tess_spacing stage=warp_isoline warp=1 distinct_points=<十次实测不同域点数> want=4,4,4,6,7,65,3,64,8,128`。
  - UAV 三项与统计的运行行把 `judged/mismatch` 换成各自的数据行：`gts_tess_spacing` 每次绘制一行 `draw=<0～9> part=<划分> invocations=… distinct_points=… distinct_u=… distinct_v=…`（十行），`gts_tess_cull` 一行 `patch0=… patch4=…`，`gts_tess_cp` 每次一行 `n=<N> patch0=… patch1=… patch2=…`（五行），`gts_tess_stats` 一行 11 个计数的统计行（同 `qry_stats`）；它们的 `stage=run` 行的读回字段是 `map_hr`（或 `read_hr`），不是逐像素的 `judged/mismatch`。
  - 运行行（逐像素的十五项）：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数> first=<x>,<y> got=<四个通道> want=<四个通道> removed=0x<8 位>`。不符时 `first`、`got`、`want` 写第一个不符像素的坐标、读回值与期望值，全部符合时写 0。
  - 流输出六项另有一行 `a<序号> test=<子测试名> stage=so hr=0x<8 位> bytes=<字节数>`（两块缓冲的项写成 `hr0=0x<8 位> hr1=0x<8 位> bytes=32,16`；`gts_so_append` 另带 `qheap_hr=` 与 `qbuf_hr=`，`gts_so_stats` 另带 `qheap_hr=`、`qbuf_hr=` 与 `copy_hr=<源>,<目的>`，`gts_so_norast` 另带 `rasterized_stream=0xffffffff`），在建立行之后；`gts_so_append` 与 `gts_so_stats` 的查询结果各有上面一节写的一行 `stage=query`。
  - 流输出六项的运行行：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> judged=<比对的字数> mismatch=<不符的字数> filled=<填充大小>[,<第二块>] [px_judged=<判过的像素数> px_mismatch=<不符的像素数>] removed=0x<8 位>`。这里的 `judged` 与 `mismatch` 是 32 位双字的个数，`filled` 是各块缓冲的填充大小（字节）；只有 `gts_so_norast` 写 `px_judged` 与 `px_mismatch` 两个像素比对的字段。不符时 `TEST` 行的原因写第几块缓冲、第几个双字、读回值与期望值，或填充大小与期望。
- 带几何段的两项在本驱动建不成几何着色器或带几何段的管线状态时打 `TEST gts_gs SKIP reason=gs_pso hr=0x<8 位> removed=0x<8 位>`（`gts_vp` 同形），不计入 `pass` 与 `fail`；这两个子测试的其余建对象失败在本驱动上也打 `SKIP` 并写失败的一步与 `hr`。`gts_vp_vs` 在不报视口号一位时打 `SKIP reason=vp_rt_index_cap`；报真而建不成管线状态时判 `FAIL` 并写 `reason=pso hr=<返回码> removed=<移除码>`（能力已报真，两段签名已对齐，建不成是驱动的问题），WARP 与硬件适配器相同。`gts_clip` 不依赖几何段，建对象失败在本驱动上也判 `FAIL` 并写 `reason=pso` 与 `hr`。细分十一项在本驱动上建外壳、域着色器或带细分的管线状态（含 `gts_tess_spacing` 与 `gts_tess_cp` 的 `pso_extra` 各份、`gts_tess_queues` 的另三份与第二条队列）失败时打 `SKIP reason=tess_pso hr=<返回码> removed=<移除码>`（`gts_tess_gs` 写 `reason=tess_gs_pso`），不计入 `pass` 与 `fail`；`gts_tess_vp` 在不报视口号一位时打 `SKIP reason=vp_rt_index_cap`，其余建对象失败在本驱动上也打 `SKIP`。`gts_tess_stats` 的统计查询堆建不成时打 `SKIP reason=query_heap`，`gts_tess_indirect` 的命令签名或参数缓冲建不成时打 `SKIP reason=indirect_draw`，均不计入。`gts_tess_lines` 在 WARP 上整项打 `TEST gts_tess_lines SKIP reason=warp_isoline`，不计入 `pass` 与 `fail`。`gts_tess_spacing` 在 WARP 上判据不符时整项打 `TEST gts_tess_spacing SKIP reason=warp_isoline`，不计入 `pass` 与 `fail`，实测值在 `stage=warp_isoline` 行；它在其余适配器上照判据完整判定（不符照实判 `FAIL`）。`gts_tess_cull` 与 `gts_tess_stats` 在所有适配器上同样判定。WARP 上带几何段的两项、`gts_clip` 与细分十一项建对象失败都判 `FAIL`。建不成设备、适配器最高只到核心级或给了 `-core` 时三十项各打一行 `TEST <子测试名> SKIP a<序号> hr=<建设备的返回值>`，核心级时行末写 `reason=core_level`。流输出六项里 `gts_so_gs` 与 `gts_so_stats` 在本驱动建不成几何着色器或带几何段的管线状态时打 `SKIP reason=gs_pso`，`gts_so_ds` 建不成带外壳与域段的管线状态时打 `SKIP reason=ds_pso`，其余三项建对象失败一律判 `FAIL`（六项在 WARP 上建对象失败都判 `FAIL`）。补丁五项建对象失败在所有适配器上都判 `FAIL`，不打 `SKIP`（`gts_patch_gs`、`gts_patch_gs_tri` 与 `gts_patch_indirect` 写 `reason=patch_gs_pso`，`gts_patch_so` 与 `gts_patch_so_full` 写 `reason=pso`；`gts_patch_indirect` 的命令签名或参数缓冲建不成时写 `reason=indirect_draw`）。
- 已知平台缺陷（WARP 的等值线细分）：D3D12 WARP 对等值线域的细分不产出图元，且逐次运行结果随机。现象：同一二进制在同一台电脑上连续运行，`gts_tess_lines` 十次里多数运行一条线都不画（4096 个判定像素全部缺失），少数运行画出 0～1 条线、行号与覆盖的列范围随机；把线密度与线细节降到最简（密度 1、细节 1，只有一条线）同样不画；用 fxc 编的 SM 5.0 外壳与域与 dxc 编的 SM 6.0 表现相同。对照：同一份着色器容器在同一台电脑的 NVIDIA GeForce 适配器上逐像素全部正确（四条线的行号、起止列与颜色全对）。因此 `gts_tess_lines` 在 WARP 上整项打 `SKIP reason=warp_isoline`，其余适配器完整判定；Intel UHD Graphics 770 的等值线只画出第一条线（密度疑似被读成 1），照实判定，不特判。
- 已知平台缺陷（WARP 的等值线因子互换）：判定按规范。D3D11.3 功能规范 10.10.4 规定等值线 `SV_TessFactor` 的第一个分量是线密度、第二个是线细节 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:11637-11638]；Microsoft 的 DXBC 解析把语义下标 0 定为线密度、1 定为线细节 [参考: ext-src\D3D12TranslationLayer\DxbcParser\src\DXBCUtils.cpp:443-455]，dxbc-spirv 同样把线密度放在第 0 个、线细节放在第 1 个 [参考: ext-src\dxbc-spirv\dxbc\dxbc_io_map.cpp:1071-1072]。WARP 按互换的次序读两个因子：线密度取自第二个分量、线细节取自第一个分量。十次绘制实测的域段调用数依次是 6、6、6、8、20、128、4、128、8、128，不同域点数依次是 6、6、6、8、15、128、3、128、5、65（期望的不同域点数 4、4、4、6、7、65、3、64、8、128）；线密度 1、线细节 3 一次的原始域点是 (u,v) = (0,0)、(1,0)、(0,1/3)、(1,1/3)、(0,2/3)、(1,2/3)：3 条线（v 取 0、1/3、2/3）× 每条 2 点（u 取 0、1），正是互换后"线密度 3、线细节 1"的结果；线密度 4、线细节 1 的一次画出 1 条线、5 个不同的 u（互换后线密度 1、线细节 4），而期望是 4 条线 × 2 点。上一条的"WARP 画出 0～1 条线"与"Intel UHD 的等值线只画出第一条线"同出此因（线密度 4 被读成线细节、线密度成了 1）。Intel UHD Graphics 770 的 `gts_tess_spacing` 十次不同域点数与 WARP 相同；NVIDIA GeForce 与规范相同。风险：WARP 是 Microsoft 的实现，它与另一家硬件一致而与规范相反；若规范的这一句不是运行时的实际约定，`gts_tess_lines` 与 `gts_tess_spacing` 的期望要按 WARP 改。`gts_tess_spacing` 在 WARP 上整项打 `SKIP reason=warp_isoline`（十次不同域点数的实测与各自的期望写在 `stage=warp_isoline` 行），不计入；其余适配器按规范完整判定。
- 判定按像素中心取 NDC 坐标，逐像素比对每通道容差 1。绘制只落在本程序自建的离屏纹理上，结果只落在本程序自建的回读缓冲上。

## `-gsh` 的步骤

> 第 3 套：静态采样器是描述符集的第 3 套（前 3 套依次是 CBV/SRV/UAV 堆、采样器堆、辅助数组）。命令列表上传根参数时第 3 套取当前根签名的静态采样器集合，集合指针与最近一次绑定的不同时重绑四套。`cs_tex_static` 在计算段、`gsh_ps_static` 在像素段用到静态采样器，开发板判据中两项都判 `PASS`。WARP 自带静态采样器支持，电脑上两项仍然判定。

`-gsh` 与 `-gfx`、`-draw` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）；每个子测试建自己的一套对象并整组拆掉：

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 建第一台设备之前打印一行 `test=debug_layer`，在 `-warp` 进程里尽力经 `D3D12GetDebugInterface` 打开 D3D12 调试层；SDK 层组件缺失时写 `state=unavailable` 与 `hr`，不影响后续步骤。非 `-warp` 时写 `state=off` 并跳过。
3. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建 `1_0_CORE` 设备查最高等级：最高只到核心级时十三个子测试各打一行 `SKIP` 并写 `reason=core_level`，否则各打一行 `SKIP` 与建设备的返回值。
4. 建出设备时查 `feature_levels`：`core=1`（适配器最高只到核心级，或给了 `-core`）时十三项各打一行 `SKIP` 并写 `reason=core_level`。否则由本组的入口检查查 `architecture`：`UMA=0` 或架构查询失败时十三项各打一行 `SKIP` 并写 `reason=no_uma`。两种情况都释放设备，不建任何纹理与管线状态。只建管线状态的五项（`gsh_res`、`gsh_pssv`、`gsh_uav`、`gsh_reject`、`gsh_dxbc`）与只建缓冲并派发的 `cs_dxbc` 也不分路：仍与本组其余各项同一口径跳过，因为本组整组只在 UMA 的 `11_0` 设备上运行。
5. UMA 时依次运行十三个子测试，各打印明细行与一行 `TEST`。换设备的规则与 `-gfx` 相同：每一项开始前查 `GetDeviceRemovedReason`，设备被移除时写一行 `D12P-DEV` 原因、释放旧设备、按同一适配器重建 `11_0` 设备并重查能力；换不出设备时本项记 `FAIL`。
   - `cs_tex_load`：在自定义 L0 `WRITE_BACK` 堆上建 4×4 `R8G8B8A8_UNORM` 纹理，用 `WriteToSubresource` 写 16 个不同值；计算着色器用 `Load` 读 16 个点，结果写进 `RWByteAddressBuffer`（原始 UAV），经回读堆读回 16 个双字逐点比对。
   - `cs_tex_sample`：同一纹理，采样器堆里的点采样采样器在四个纹素中心（`(0,0)`、`(3,0)`、`(0,3)`、`(3,3)`）作 `SampleLevel(0)`，读回 4 个双字。
   - `cs_tex_static`：与 `cs_tex_sample` 同形，采样器换成根签名里的静态点采样器，不占描述符堆、不占表；读回 4 个双字。
   - `cs_tex_minlod`：3 级 mip 各一种颜色；两个 SRV 的 `ResourceMinLODClamp` 取 1.0 与 0.0，`SampleLevel(0)` 分别取第 1 级与第 0 级，读回 2 个双字。
   - `cs_null_desc`：描述符表里放空 SRV 与空 UAV。空 SRV 读得 0；空 UAV 的写被丢弃，不影响别处；着色器另把结论写进真实 UAV 的 0、4 字节，读回 2 个双字，并核对 `GetDeviceRemovedReason` 为 `S_OK`。
   - `cs_tex_uav`：`RWTexture2D<uint>` 写 4×4 图样（`0x1000` 起的递增值），用 `ReadFromSubresource` 读回 16 个双字。
   - `gsh_res`：只建一份图形管线状态。根签名 1.1 版、四个描述符表根参数加一个静态采样器：表 0 是 `b0` 的 CBV，可见性顶点；表 1 是 `t0` 的 SRV、表 2 是 `s0` 的 SAMPLER、表 3 是另一个 `b0` 的 CBV，三者可见性像素；静态采样器是 `s1`，可见性像素（描述符集第 3 套，与 `cs_tex_static` 同一套绑定约定）。顶点段与像素段各有一个 `b0`，同一空间与寄存器按可见性分成两个根参数。管线状态没有输入布局，一个 `R8G8B8A8_UNORM` 渲染目标，三角拓扑。
   - `gsh_ps_static`：像素段经静态采样器采样并读回，核对像素段的静态采样器绑定（`gsh_res` 只建管线状态，`cs_tex_static` 只走计算段）。
     - 纹理、输出缓冲与回读缓冲的建法同 `cs_tex_load`：4×4 `R8G8B8A8_UNORM` 纹理在自定义 L0 堆上，写同样的 16 个值；输出是默认堆上的原始 UAV 缓冲，经回读堆读回。视图堆两格，第 0 格是 `t0` 的 SRV，第 1 格是 `u1` 的 UAV。
     - 根签名 1.1 版：一张像素可见的描述符表（`t0` 的 SRV 与 `u1` 的 UAV 两个范围）、一个像素可见的静态采样器 `s0`（点采样，三个方向都是 `CLAMP`，边框色透明黑）。没有采样器堆，`s0` 只能来自静态采样器。顶点段没有输入，根签名不带 `ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT`。
     - 渲染目标是一张 4×4 `R8G8B8A8_UNORM` 提交纹理，建立时状态即为 `RENDER_TARGET`，本项自建它的 RTV 堆与 RTV，录制时直接 `OMSetRenderTargets`，不录状态转换；管线状态与直接队列照 `-draw` 的写法建：剔除关、深度关；顶点段是 `-ebar` 一套的 `ebar_quad_vs`（按 `SV_VertexID` 给出覆盖整张渲染目标的一个三角形，没有顶点缓冲），像素段是 `gsh_ps_static`。视口与裁剪框都是整张渲染目标 (0, 0, 4, 4)，像素 (x, y) 与纹素 (x, y) 一一对应。渲染目标只作光栅化的目标，不读回；画面在离屏纹理上，屏幕上没有可见画面。
     - 一次 `DrawInstanced(3, 1, 0, 0)`。像素段对每个像素（i = y × 4 + x）取三次 `SampleLevel(0)`，结果按通道打包成双字（与 `cs_tex_static` 相同，R 在最低位）写进输出缓冲：第 i 个在纹素中心 ((x + 0.5) / 4, (y + 0.5) / 4)，期望纹素 i；第 16 + i 个在纹素内偏右下 ((x + 0.8) / 4, (y + 0.8) / 4)，点采样期望纹素 i，线性过滤会混入相邻纹素；第 32 + i 个在纹素中心加 1.0（坐标落在 1～2 之间），`CLAMP` 期望纹素 15，`WRAP` 得纹素 i、`MIRROR` 得纹素 15 − i、`BORDER` 得 0。读回 48 个双字逐个比对。
     - 失败分诊（`cs_tex_static` 通过而本项不符时）：`diff=48` 且读回全是 0，说明像素段没有写 UAV，原因与静态采样器无关，记原文交回；不符只在第 16～31 个，说明像素段用的采样器不是点采样；不符只在第 32～47 个，说明寻址方式不是 `CLAMP`；三段都不符而值不为 0，说明采样器或纹理没有绑对。后两种都说明像素段取得的不是根签名给的这份静态采样器。
   - `gsh_pssv`：十一项，次序是 `depth`、`depth_ge`、`coverage`、`sampleindex`、`sampleindex_4x`、`stencilref`、`stencilref_nods`、`depth_d24s8`、`earlydepth`、`discard`、`dualsrc`。每一项在一台新设备上运行（每项一行 `D12P-DEV … device recreated for gsh_pssv/<项>`），在自己的设备上建一份 1.2 版空根签名与一份管线状态，写法同 `gsh_reject`：驱动拒绝管线状态时运行时移除设备，前一项的设备移除不影响后一项。深度模板状态都是缺省值（深度测试开、模板测试关）。
     - `depth`（写 `SV_Depth`）、`depth_ge`（写 `SV_DepthGreaterEqual`）与 `earlydepth`（`[earlydepthstencil]`）带 `D32_FLOAT` 深度；`coverage`（输出 `SV_Coverage`）、`discard` 与 `dualsrc`（两个 `SV_Target`）不带深度。
     - `sampleindex` 与 `sampleindex_4x` 用同一份读 `SV_SampleIndex` 的像素段：`sampleindex` 的 `SampleDesc.Count` 为 1（单采样渲染目标），`sampleindex_4x` 为 4（渲染目标也是 4 采样）。
     - `stencilref`：写 `SV_Target0` 与 `SV_StencilRef` 的像素段，带 `D24_UNORM_S8_UINT` 深度模板格式。这一项建根签名之前另写一行能力（`stage=caps`）：`CheckFeatureSupport` 查 `D3D12_FEATURE_D3D12_OPTIONS` 的 `PSSpecifiedStencilRefSupported` 与 `D3D12_FEATURE_FORMAT_SUPPORT` 对 `D24_UNORM_S8_UINT` 的两组支持位。能力行本身不判定，但决定 `stencilref` 一项的判法：`ps_stencil_ref=1` 时须建成；`ps_stencil_ref=0` 时按观察项处理。原因：运行时只在驱动报的最高等级不低于 `11_1` 时采用 1004 的 `ShaderSpecifiedStencilRef`，报告不支持时它在调用驱动之前就拒绝写 `SV_StencilRef` 的管线状态，结果与驱动无关（[运行时对能力的查询](../../loading/caps/platform.md)的"1004 的模板参考值与驱动等级"）。
     - `stencilref_nods`：与 `stencilref` 同一份像素段，不带深度模板格式，即与 `stencilref` 只差格式。
     - `depth_d24s8`：`depth` 的像素段（写 `SV_Depth`），带 `D24_UNORM_S8_UINT` 深度模板格式，即与 `stencilref` 只差像素段。
     - 观察项有三项：`sampleindex_4x`、`stencilref_nods` 与 `depth_d24s8`；能力行为 `ps_stencil_ref=0` 时 `stencilref` 也是观察项。观察项只打印 `hr` 与 `removed`，返回码按"`gsh_pssv` 各项的期望返回码"一表比对，不判失败。`stencilref` 被运行时拒绝时，`stage=caps` 行与后两项观察项用来区分原因（同一表下的说明）。
     - `dualsrc` 的混合状态打开 `BlendEnable`、源因子与目的因子取 `SRC1_COLOR` / `INV_SRC1_COLOR`（alpha 取 `SRC1_ALPHA` / `INV_SRC1_ALPHA`）。
   - `gsh_uav`：两份管线状态。`vs_uav` 的顶点段写 `RWByteAddressBuffer`、没有像素段、没有渲染目标；`ps_uav` 的顶点段与像素段都建，像素段写 `RWTexture2D`。根签名各是一张 UAV 表，可见性分别是顶点与像素。写内存的顶点段要内部设备启用 `vertexPipelineStoresAndAtomics`，未启用时这一份回 `E_NOTIMPL`（[所有阶段的 UAV](../../gfx-pipelines/uav-all-stages/design.md)）；片元段写内存照建。
   - `gsh_reject`：两项，每一项在一台新设备上运行（每项一行 `D12P-DEV … device recreated for gsh_reject/<项>`），只核对调用返回、打印 `hr` 与设备状态，返回码按本节末尾的期望表比对。`rta_array_index`：读 `SV_RenderTargetArrayIndex` 的像素段（与 `gfx_reject` 第二项同一份 `gfx_rta_ps`），1.2 版空根签名，一个渲染目标。`visibility`：像素段读 `b0`，根签名是 1.0 版、一个根 CBV `b0` 且可见性只给顶点，像素段没有覆盖它的根参数，资源映射失败按 `E_INVALIDARG`。驱动拒绝管线状态时运行时移除设备，不论驱动回 `E_INVALIDARG` 还是 `E_NOTIMPL`，因此两项不共用设备。
   - `gsh_dxbc`：三项各建一份图形管线状态，共用一份 1.2 版空根签名、一个 `R8G8B8A8_UNORM` 渲染目标与三角拓扑，不绘制。`both_dxbc` 两段都是 fxc 编的 DXBC（`dxbc_vs_5_0` 加 `dxbc_ps_5_0`）；`interp` 两段都是 DXBC 且带插值量（`dxbc_vs_5_1` 加 `dxbc_ps_5_1`）；`vs_dxbc_ps_dxil` 是 DXBC 顶点加 DXIL 像素（`dxbc_vs_5_0` 加 `gfx_color_ps`），这一项是观察项：运行时在驱动之前就可能拒绝，只打印 `hr` 与 `removed`，返回码按判定表比对，不判失败。
   - `cs_dxbc`：两个用例各派发一次计算并读回 4 个双字，都不建纹理，只建输出 UAV 缓冲与回读缓冲。`cs_5_0` 的 `dxbc_cs_5_0` 往原始 UAV 写 `0x1000` 起的递增值，根签名的 UAV 表在空间 0；`cs_5_1` 的 `dxbc_cs_5_1` 把 UAV 声明在空间 1，根签名的 UAV 表写 `RegisterSpace=1`，写 `0x2000` 起的递增值。
   - `gsh_dxbc` 与 `cs_dxbc` 的着色器由 fxc 编（`vs_5_0`、`ps_5_0`、`vs_5_1`、`ps_5_1`、`cs_5_0`、`cs_5_1`），容器全文在 `d3d12probe_dxbc.h`，源码在 `hlsl/dxbc_*.hlsl`。
6. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 纹理建在 UMA 架构的自定义堆（`D3D12_HEAP_TYPE_CUSTOM`、内存池 `L0`、页面属性 `WRITE_BACK`）上，用 `WriteToSubresource` 写入。本组不录纹理拷贝，也不录纹理屏障；`gsh_ps_static` 的渲染目标建立时即为 `RENDER_TARGET` 状态，不转换、不被读回。只读的纹理从 `COMMON` 按 D3D12 的隐式状态提升作着色器读（`GENERIC_READ` 含 `NON_PIXEL_SHADER_RESOURCE`）；要写的纹理带 `ALLOW_SIMULTANEOUS_ACCESS`，从 `COMMON` 直接作 UAV 写 `[推断]`。缓冲的两次转换（输出 UAV 缓冲 `COMMON`→`UNORDERED_ACCESS`→`COPY_SOURCE`）与回读拷贝是缓冲操作，不是纹理操作。
- 电脑上以 WARP 加调试层核对这条推断：WARP 的 `11_0` 设备报告 `12_0` 与 UMA，前六个子测试在无纹理屏障、无纹理拷贝的前提下读回值全部正确、`removed=0x00000000`。本机的 `D3D12GetDebugInterface` 因 SDK 层组件缺失返回 `0x887a002d`，调试层未打开；这条限制写进 [testing.md](testing.md) 的验证记录，调试层可用时应另核对一次。
- 每个 `SKIP`、`FAIL` 明细行都写清原因：核心级写 `reason=core_level`；非 UMA 写 `reason=no_uma object=D3D12_FEATURE_ARCHITECTURE field=UMA value=0`；计算子测试建立阶段失败写 `stage=… hr=0x… object=… field=HRESULT value=0x…`；管线子测试的根签名失败写 `stage=… hr=0x…`，管线状态失败写 `item=… stage=pso hr=0x… removed=0x…`。建视图一类没有返回值的入口，用 `GetDeviceRemovedReason` 核对并写进 `removed=` 字段。
- 本组不建窗口，屏幕上没有任何可见画面。前六项与 `cs_dxbc` 建计算管线状态、派发并回读；`gsh_ps_static` 只画进离屏渲染目标，读回的是 UAV 缓冲；其余五项只建图形管线状态：不建渲染目标资源、不建描述符、不建队列、不提交命令。描述符不建的原因：管线状态与描述符内容无关，资源到绑定的映射在翻译阶段按根签名做（[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)）。程序输出用英文。
- 本组自己的明细行前缀 `D12P-GSH`（运行器的建设备、能力与换设备行见上，与 `-gfx` 相同）。行格式：
  - `test=debug_layer`：三种状态的行不一样。`state=on` 写 `a0 test=debug_layer state=on hr=0x<8 位>`；`state=off`（非 `-warp`）没有 `hr`，写 `a0 test=debug_layer state=off reason=no_warp`；`state=unavailable` 写 `a0 test=debug_layer state=unavailable hr=0x<8 位> object=D3D12GetDebugInterface field=SDK_layers value=absent`。
  - `test=architecture`：`a<序号> test=architecture arch_hr=0x<8 位> uma=<0|1>`。
  - 建立行：`a<序号> test=<子测试名> shader=<着色器名> stage=setup hr=0x00000000`。
  - 运行行：`a<序号> test=<子测试名> dispatch=<x,y,z> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> got=0x<值> want=0x<值> diff=<不一致双字数> removed=0x<8 位>`。
  - `gsh_ps_static` 的建立行是 `a<序号> test=gsh_ps_static shader=ebar_quad_vs,gsh_ps_static stage=setup hr=0x00000000`；运行行是 `a<序号> test=gsh_ps_static draw=4x4 close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> first=<序号> got=0x<值> want=0x<值> diff=<不一致双字数> removed=0x<8 位>`：`first` 是第一处不符的双字序号（全对时为 0），`got` 与 `want` 是该处的实际值与期望值。建立阶段失败时改打 `a<序号> test=gsh_ps_static stage=<步骤> rs_stage=<serialize|create> hr=0x<8 位>`。
  - 管线子测试的根签名行：`a<序号> test=<子测试名> [item=<项>] stage=<serialize|create> hr=0x<8 位>`。`item` 只出现在 `gsh_pssv`、`gsh_uav` 与 `gsh_reject`。
  - 管线子测试的管线状态行：`a<序号> test=<子测试名> item=<项> shader=<顶点>[,<像素>] stage=pso hr=0x<8 位> removed=0x<8 位>`。`removed` 是建完之后 `GetDeviceRemovedReason` 的返回值；`item` 是 `gsh_pssv` 的十一项（`depth`、`depth_ge`、`coverage`、`sampleindex`、`sampleindex_4x`、`stencilref`、`stencilref_nods`、`depth_d24s8`、`earlydepth`、`discard`、`dualsrc`）、`gsh_uav` 的 `vs_uav`/`ps_uav`、`gsh_reject` 的两项与 `gsh_dxbc` 的 `both_dxbc`/`interp`/`vs_dxbc_ps_dxil`，`gsh_res` 的项名是 `vs_ps`。
  - `gsh_pssv` 的能力行，只在 `stencilref` 一项的根签名行之前写一次：`a<序号> test=gsh_pssv item=stencilref stage=caps opt_hr=0x<8 位> ps_stencil_ref=<0|1> fmt_hr=0x<8 位> format=d24_unorm_s8_uint support1=0x<8 位> support2=0x<8 位>`。`ps_stencil_ref` 是运行时报告的 `PSSpecifiedStencilRefSupported` [SDK: um/d3d12.h:2527]；`support1` 与 `support2` 是 `D3D12_FORMAT_SUPPORT1` 与 `D3D12_FORMAT_SUPPORT2` 的位，`support1` 的 `0x10000` 是 `D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL` [SDK: um/d3d12.h:2434]。`opt_hr` 与 `fmt_hr` 是两次查询的返回值；查询失败时对应的字段是 0。
  - `SKIP`：`TEST <子测试名> SKIP a<序号> hr=0x<8 位> [reason=core_level]`；非 UMA 时 `TEST <子测试名> SKIP a<序号> hr=0x<架构查询的返回值> reason=no_uma object=D3D12_FEATURE_ARCHITECTURE field=UMA value=0`。
- 建不成设备时不做子测试：十三个子测试各打一行 `TEST <子测试名> SKIP a<序号> hr=<建设备的返回值>`，另建的 `1_0_CORE` 设备只到核心级时行末写 `reason=core_level`。`reason=no_uma` 只在设备建成后的架构检查里写（见第 4 步）。都不计入 `pass` 与 `fail`。

### `-gsh` 判定表

| 测试名 | 通过的条件 |
|---|---|
| `cs_tex_load` | 16 个 `Load` 结果与写入的 16 个不同值逐点一致（`diff=0`），`close_hr`、`fence_hr`、`read_hr` 均为 0，`wait=0`，`removed=0x00000000` |
| `cs_tex_sample` | 四个纹素中心的 `SampleLevel(0)` 结果与对应写入值一致（`diff=0`），设备未移除 |
| `cs_tex_static` | 与 `cs_tex_sample` 同样的四个结果一致（`diff=0`），采样器由根签名的静态采样器给出，设备未移除；开发板判据见本节开头的"第 3 套" |
| `cs_tex_minlod` | `ResourceMinLODClamp=1.0` 的 SRV 得第 1 级颜色、`0.0` 的 SRV 得第 0 级颜色（`diff=0`），设备未移除 |
| `cs_null_desc` | 空 SRV 读得 0、真实 UAV 收到标记值（`diff=0`），空 UAV 的写未改动别处，`removed=0x00000000` |
| `cs_tex_uav` | `ReadFromSubresource` 读回 16 个值与 `RWTexture2D` 写入的图样一致（`diff=0`），设备未移除 |
| `gsh_res` | 1.1 版根签名建成（四个描述符表根参数加一个静态采样器），一份图形管线状态建成，`hr=0x00000000`、`removed=0x00000000` |
| `gsh_ps_static` | 48 个双字逐个等于期望值（`diff=0`）：纹素中心与纹素内偏右下各得纹素 i，坐标加 1.0 得纹素 15；`close_hr`、`fence_hr`、`read_hr` 均为 0，`wait=0`，`removed=0x00000000`。`FAIL` 行写第一处不符的序号（`field=dword[<序号>]`）、实际值与期望值；分诊见"`-gsh` 的步骤"里这一项 |
| `gsh_pssv` | 十一项各换出一台新设备，各自的 1.2 版空根签名建成；三项观察项（`sampleindex_4x`、`stencilref_nods`、`depth_d24s8`）以外的八项各建成一份（`hr=0x00000000`、`removed=0x00000000`），其中 `stencilref` 只在 `stage=caps` 行为 `ps_stencil_ref=1` 时须建成，为 `ps_stencil_ref=0` 时按观察项处理；观察项只打印 `hr` 与 `removed`，返回码按"`gsh_pssv` 各项的期望返回码"一表比对。`stencilref` 须建成时，本驱动按 1004 的回答（`ShaderSpecifiedStencilRef` 为真，[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)的"模板输出"）建成、片元段摘要写 `writes_stencil`；驱动等级为 `11_0` 时运行时报 `ps_stencil_ref=0`，这一份到不了驱动；`dualsrc` 只核对带双源混合的一份建成，双源本身由变体键与 SPIR-V 单测核对，内部设备要启用 `dualSrcBlend`（[设备模式](../../backend/device-mode/design.md)的启用特性） |
| `gsh_uav` | 顶点段写 `RWByteAddressBuffer` 与像素段写 `RWTexture2D` 两份都建成（`hr=0x00000000`、`removed=0x00000000`）。内部设备没有启用 `vertexPipelineStoresAndAtomics` 时 `vs_uav` 回 `E_NOTIMPL`，这一支按失败记（开发板上该特性随 `RK_VK_GS` 缺省打开） |
| `gsh_reject` | 两项各换出一台新设备，两项的根签名都建成，两项的管线状态创建都执行并打印 `hr` 与 `removed`。返回码不在本项判定：按"`gsh_reject` 各项的期望返回码"一表与适配器比对；拒绝之后的设备移除不算失败 |
| `gsh_dxbc` | 1.2 版空根签名建成；`both_dxbc` 与 `interp` 两份都建成（`hr=0x00000000`、`removed=0x00000000`）；`vs_dxbc_ps_dxil` 是观察项，只打印 `hr` 与 `removed`，不判失败。本驱动应能建两份全 DXBC 的管线（DXBC 翻译入口见[DXBC 与 SPIR-V](../../gfx-shaders/dxbc-spirv/design.md)）；开发板上运行时交来 DXIL 时，两份全 DXBC 的判据记「板上未走到」，不算失败（见"`gsh_dxbc` 各项的期望返回码"）；`vs_dxbc_ps_dxil` 的返回码按适配器比对 |
| `cs_dxbc` | 两个用例都 `PASS`：`cs_5_0` 与 `cs_5_1` 的 `setup`、`dispatch`、`close_hr`、`fence_hr`、`read_hr` 都是 0，`diff=0`、`removed=0x00000000`；`cs_5_0` 的 `got` 从 `0x1000` 起、`cs_5_1` 的 `got` 从 `0x2000` 起 |

### `gsh_pssv` 各项的期望返回码

三项观察项以外的八项在 WARP 上都须建成；本驱动 `11_0` 上，`stencilref` 以外的七项须建成。三项观察项、`stencilref` 与它之前的能力行按下表比对：

| 项 | 电脑上的 WARP 实测 | 本驱动 `11_0` 的期望 | 驱动日志的拒绝原因行（判据） | 依据 |
|---|---|---|---|---|
| `sampleindex_4x` | `S_OK`（建成） | 拒绝、设备被移除：`hr=0x887a0005 removed=0x887a0020` | `pfnCreatePipelineState: graphics pipeline state <地址> rejected: SampleDesc.Count=4 Quality=0 is not supported, only one sample (Count 1 or 0) is accepted, …, return 0x80070057; nothing is translated and no count changes`（开发板实测） | 图形管线状态现在只收单采样（[图形 PSO](../../gfx-pipelines/graphics-pso/reference.md)的拒绝表）。多重采样的管线状态做完之后，这一项的期望改为建成，并从观察项改为须建成 |
| `stencilref` 之前的能力行（`stage=caps`） | `opt_hr=0x00000000 ps_stencil_ref=1 fmt_hr=0x00000000 support1=0x003110b0 support2=0x00000000`；`support1` 含 `DEPTH_STENCIL`（`0x10000`） | `opt_hr=0x00000000 ps_stencil_ref=0 fmt_hr=0x00000000 support1=0x003110b0 support2=0x00000000`（开发板实测） | 只打印，没有拒绝行 | 运行时由驱动的最高等级与 1004 的 `ShaderSpecifiedStencilRef` 得出 `ps_stencil_ref`：等级低于 `11_1` 时为 0。驱动日志里 1004 的回答是 `StencilRef=TRUE`、1074 的回答是 `11_0`（开发板实测）；WARP 的最高等级在 `12_0` 以上，为 1 |
| `stencilref`（能力行为 `ps_stencil_ref=0` 时是观察项） | `S_OK`（建成） | 运行时拒绝、设备不移除：`hr=0x80070057 removed=0x00000000`（开发板实测） | 没有：运行时在调用驱动之前拒绝，驱动没有收到这一份的 `pfnCalcPrivatePipelineStateSize` 与 `pfnCreatePipelineState`（开发板实测） | 运行时的校验信息是 "Shader uses output Stencil Ref, but the device does not support this"（[运行时对能力的查询](../../loading/caps/platform.md)的"1004 的模板参考值与驱动等级"）。驱动等级报到 `11_1` 及以上之后，这一项的期望改为建成 |
| `stencilref_nods` | `S_OK`（建成） | 运行时拒绝、设备不移除：`hr=0x80070057 removed=0x00000000`（开发板实测） | 没有：同 `stencilref`，驱动没有收到这一份的建管线调用（开发板实测） | 与 `stencilref` 只差深度模板格式；同样被拒说明原因不在深度模板格式 |
| `depth_d24s8` | `S_OK`（建成） | `S_OK`（建成）：`hr=0x00000000 removed=0x00000000`（开发板实测） | 没有（建成） | 与 `stencilref` 只差像素段；建成说明 `D24_UNORM_S8_UINT` 作深度模板格式本身不被拒 |

- `sampleindex_4x` 排在 `sampleindex` 之后、`stencilref` 之前：它在本驱动上使设备被移除，后面的六项各在新设备上运行，结果不受影响。
- 本驱动 `11_0` 上三行结果合在一起是：`ps_stencil_ref=0`，`stencilref` 与 `stencilref_nods` 都被运行时拒绝，`depth_d24s8` 建成。原因是运行时在驱动等级 `11_0` 上不采用 1004 的 `ShaderSpecifiedStencilRef`，与深度模板格式无关；驱动对 1004 的回答（偏移 8 为真）无误。
- 能力行为 `ps_stencil_ref=1` 而 `stencilref` 仍被拒时，按失败记，再用两项观察项区分原因：`stencilref_nods` 也被拒、`depth_d24s8` 建成，原因在像素段写 `SV_StencilRef` 本身；`depth_d24s8` 也被拒、`stencilref_nods` 建成，原因在 `D24_UNORM_S8_UINT` 作深度模板格式，看 `support1` 是否含 `0x10000`；两项观察项都建成，原因在像素段写 `SV_StencilRef` 与带模板的深度模板格式两者同时出现。

### `gsh_reject` 各项的期望返回码

`gsh_reject` 只核对调用返回、打印 `hr` 与 `removed`：两项的拒绝来自运行时或驱动，上板时按下表比对。

| 项 | 电脑上的 WARP 实测 | 本驱动 `11_0` 的期望 | 驱动回给运行时的返回值 | 依据 |
|---|---|---|---|---|
| `rta_array_index` | `E_INVALIDARG`（`0x80070057`） | 运行时一侧拒绝、设备未移除：`hr=0x80070057 removed=0x00000000`（开发板实测，与 WARP 相同） | 没有：运行时没有调到驱动 | 运行时在交给驱动之前按渲染目标形状拒绝 [推断]；驱动一侧的像素系统值白名单同样把像素输入 `SV_RenderTargetArrayIndex` 列为拒绝项（[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)），这一项走不到 |
| `visibility` | `E_INVALIDARG`（`0x80070057`） | 运行时一侧拒绝、设备未移除：`hr=0x80070057 removed=0x00000000`（开发板实测，与 WARP 相同） | 没有：运行时没有调到驱动 | 运行时在交给驱动之前按根签名核对着色器用到的资源：像素段读 `b0`，根签名里没有像素可见的 `b0` [推断]。驱动一侧的资源映射同样会因没有覆盖它的根参数而回 `E_INVALIDARG`（[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)的可见性匹配），这一项走不到 |

- 两项的 `E_INVALIDARG` 在 WARP 与开发板上都来自运行时：`rta_array_index` 是像素段读 `SV_RenderTargetArrayIndex` 而管线只有一个非数组的渲染目标，`visibility` 是像素段用到的 `b0` 没有像素可见的根参数。开发板的驱动日志里没有这两项的 `pfnCreatePipelineState` 拒绝行与翻译失败行（开发板实测）。
- 驱动拒绝管线状态时运行时移除设备，不论驱动回 `E_INVALIDARG` 还是 `E_NOTIMPL`（开发板实测，见"`gfx_reject` 各项的期望返回码"）：探针得到的 `hr` 是 `0x887a0005`、`removed` 是 `0x887a0020`，驱动回的值看驱动日志的拒绝原因行。运行时自己拒绝时设备不移除，探针得到 `E_INVALIDARG`。两项各在一台新设备上运行，不论拒绝来自哪一侧，前一项的结果都不影响后一项。

### `gsh_dxbc` 各项的期望返回码

`gsh_dxbc` 的前两项在本驱动上建成；`vs_dxbc_ps_dxil` 是观察项，返回码按适配器比对。

| 项 | 电脑上的 WARP 实测 | 本驱动 `11_0` 的期望 | 依据 |
|---|---|---|---|
| `both_dxbc` | 建成（`hr=0x00000000`） | 建成（`hr=0x00000000`） | 两段都是 DXBC 令牌流，翻译入口先合成临时容器再与 DXIL 共用一份实现（[DXBC 与 SPIR-V](../../gfx-shaders/dxbc-spirv/design.md)） |
| `interp` | 建成（`hr=0x00000000`） | 建成（`hr=0x00000000`） | 同上；`vs_5_1` 与 `ps_5_1` 的插值量进签名元数据 |
| `vs_dxbc_ps_dxil` | `E_INVALIDARG`（`0x80070057`） | `E_INVALIDARG`（`0x80070057`） | 两段字节码形式不同，运行时在驱动之前拒绝；本驱动不改变这一判定 |

- 开发板上运行时可能先把 DXBC 翻成 DXIL 再交给驱动：`RK_D3D12_VERBOSE=1` 时 `pfnCalcPrivateShaderSize` 的参数行写出交来的程序头形式（DXBC 令牌流、DXBC 容器或 DXIL 程序头）。交来 DXIL 时 DXBC 路径没有走到，`both_dxbc` 与 `interp` 的板上判据记「板上未走到」，不算失败；交来 DXBC 时按上表判。

### 这一组为什么不用 `SV_InnerCoverage`

`SV_InnerCoverage` 在像素系统值表里也列为拒绝项（归属保守光栅化 `D12-ADV-CRAST`），但它做不成一条可判的拒绝：

- Windows Kits 的 dxc 实编 `ps_6_0` 后，DXBC 容器的字节里没有 `SV_InnerCoverage` 这个字符串，反汇编里只有 `dx.op.innerCoverage`（操作码 92）。白名单扫的是签名元数据里的名字，因此扫不到，不会回 `E_NOTIMPL`。
- 翻译库把该操作码发成内建 `FullyCoveredEXT` 与能力 `FragmentFullyCoveredEXT`；Mesa 的 SPIR-V 前端认这个内建，但 Mali 编译器不处理 `SYSTEM_VALUE_FULLY_COVERED`；这一份的结果与设计里的 `E_NOTIMPL` 不符，编译失败时为 `E_FAIL`。
- 在 WARP 上它另有一条与驱动无关的拒绝：读 `SV_InnerCoverage` 的像素段要求光栅器打开保守光栅化，缺省光栅化（`ConservativeRaster` 为 `OFF`）下 WARP 回 `E_INVALIDARG`；`ConservativeRaster` 为 `ON` 时同一份管线建成。

因此这一组用 `SV_RenderTargetArrayIndex`：同在拒绝表里、名字进元数据。开发板实测运行时在交给驱动之前就拒绝了这一份管线状态（`E_INVALIDARG`，设备未移除，见上表），驱动一侧按名字回 `E_NOTIMPL` 的路径由像素系统值的单测覆盖。`SV_InnerCoverage` 在驱动上的实际去向以[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)的"识别与表外的输入"为准。

## `-x12` 的步骤

`-x12` 与 `-gfx`、`-draw` 共用 `11_0` 的运行器，建设备、能力行与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）；明细行的前缀是 `D12P-X12`。整组离屏运行，渲染目标都是 64×64，不建窗口、不在屏幕上画任何内容。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时按核心级与其它原因两种打 `SKIP`，规则与 `-draw` 相同。
3. 建出设备时查 `D3D12_FEATURE_D3D12_OPTIONS3`、`OPTIONS5`、`OPTIONS14`、`OPTIONS15`、`OPTIONS16`、`OPTIONS18` 与 `OPTIONS2`，打一行 `test=caps`，写出六项能力、各查询的 `hr` 与可编程采样位置的层级。显式通道的八项只要 `render_passes_valid` 为 1 就运行：层级 0 时应用的调用照样成立，由运行时换算成设渲染目标与普通清除，`render_pass_tier` 只用来分辨这一遍走的是驱动的显式通道还是运行时的换算。
4. 依次运行二十项。每一项都给出一行判定：不运行的打一行 `TEST <测试名> SKIP a<序号> reason=<原因>`；其余路径恰好打一行 `TEST` 的 `PASS` 或 `FAIL`，建目标、建列表、建管线状态失败的也判 `FAIL`，原因写出对象与返回值。运行了的项另有建立行、运行行、读回行（或比较行）。子测试返回时一行判定都没有（提前返回），运行器打 `TEST <测试名> FAIL reason=no_result` 并计入 `fail`。
   - 公共做法：建 64×64 的目标（`R8G8B8A8_UNORM`；视图实例化里 `vinst_two`、`vinst_vp`、`vinst_mask` 与 `vinst_query` 四项用两层数组，其余各项（含 `rpass_suspend` 与 `vinst_sysval0`）用单层，解析两项用 4 采样）与按 `GetCopyableFootprints` 建的回读缓冲；建一个直接队列、一个直接命令分配器与一张直接命令列表，并从这张列表取 `ID3D12GraphicsCommandList1`、`4`、`8`、`9` 四个接口。录完把目标转到 `COPY_SOURCE`、逐层 `CopyTextureRegion` 拷进回读缓冲，关闭、执行、等完成之后逐像素比对，每通道容差 1。
   - `rpass_clear`：一个渲染目标 `CLEAR`（0.25、0.5、0.75、1）加结束 `PRESERVE`，通道里不画；4096 个像素都是清除色。
   - `rpass_clear_draw`：`CLEAR` 黑之后在通道里画左半的四边形（`gfx_input_vs` 加 `gfx_color_ps`）；左半是（64、128、191、255）、右半是清除色。
   - `rpass_preserve`：开通道之前 `ClearRenderTargetView` 填红，通道 `PRESERVE` 画左半；左半是四边形色、右半是红。清除在通道之前录，通道里不许清除。
   - `rpass_discard`：`DISCARD` 开始，通道里画一个覆盖整张、读这张目标自身（SRV）并按 0.5 混合的四边形；像素不判，只核关闭、执行与等待都成功、设备未移除。像素着色器读正在写的渲染目标是 D3D12 不允许的用法，这一项的结果不作为驱动合规与否的依据（见下面"`rpass_discard` 的用法"）。
   - `rpass_ds`：`D24_UNORM_S8_UINT`，开通道之前清深度 1.0 与模板 7；通道深度 `CLEAR` 0.5、模板 `NO_ACCESS`，`LESS` 画 z=0.25 的左半与 z=0.75 的右半。判左半着色、右半清除色，深度左半 0.25、右半 0.5（容差 4/16777215），模板平面 4096 个像素全为 7；深度与模板两个平面都读回，读法见下面一条。
   - `rpass_resolve`：4 采样目标 `CLEAR` 黑后画左半，结束 `RESOLVE` 整幅到单采样目的；与同一内容调 `ResolveSubresource` 的参照逐像素相同（容差 1），且目的里与黑色不同的像素数恰为 2048（左半 32 列 × 64 行）。画进 4 采样目标的管线状态按 4 采样建（两份的采样数要相同）。
   - `rpass_resolve_rect`：同一内容以 `SrcRect` (8,8)-(40,40) 解析到目的的 (4,4)；与 `ResolveSubresourceRegion` 的参照在目的矩形内逐像素相同，与黑色不同的像素数恰为 768（源矩形里左半的 24 列 × 32 行）。可编程采样位置层级低于 1 时运行时不允许这个调用，整项打 `SKIP` 并写 `reason=ProgrammableSamplePositionsTier=<值>`。
   - `rpass_suspend`：列表 A 带挂起位（清 + 左半）、列表 B 带恢复位（右半，第一项命令就是 `BeginRenderPass`），一次 `ExecuteCommandLists` 交 A、B 与不挂起的参照列表；两张目标逐像素相同且不全黑。
   - `opt_stencil_fb`：模板清 2、`EQUAL`、不剔除；左半是正面绕向的四边形、右半是背面绕向的四边形。`OMSetFrontAndBackStencilRef(1, 2)` 只画右半、`(2, 1)` 只画左半，两轮各进一张目标，两张都判。
   - `opt_depth_bias`：`D16_UNORM` 清 0.5，管线状态带 `DYNAMIC_DEPTH_BIAS`、`DepthBias` 为 0、`LESS` 画 z=0.5；第一轮不画、`RSSetDepthBias(-1000, 0, 0)` 之后画、再设同一个管线状态又不画，三轮各进一张目标。
   - `opt_strip_cut`：16 位索引、三角形条带中间夹 `0xFFFF`；动态一份的管线状态带 `DYNAMIC_INDEX_BUFFER_STRIP_CUT`、`IBStripCutValue` 为 `DISABLED`，设索引缓冲之后调 `IASetIndexBufferStripCutValue(0xFFFF)`；静态一份的 `IBStripCutValue` 为 `0xFFFF`，两份画进两张目标：形状是左上四分之一与右下角的 16×16，两份逐像素相同。
   - `vinst_two`：两层数组目标，`ViewInstanceCount` 为 2、位置 (0,0) 与 (0,1)；顶点着色器按 `SV_ViewID` 把四边形放在左半或右半，像素着色器按视图号取色。第 0 层左半是视图 0 的颜色（64、0、0）、第 1 层右半是视图 1 的颜色（0、128、0），其余是清除色。
   - `vinst_vp`：位置 (0,0) 与 (1,1)，两个视口（左半与右半）；顶点着色器画整张的四边形，视图 0 只覆盖左半、视图 1 只覆盖右半，判据同 `vinst_two`。
   - `vinst_mask`：管线状态带 `ENABLE_VIEW_INSTANCE_MASKING`；`SetViewInstanceMask(0)` 两层都不画、`0x2` 只画第 1 层、`0x3` 两层都画，三轮各进一张两层目标，六层都判。
   - `vinst_query`：一次遮挡查询包住两视图绘制；查询结果（解析进回读缓冲的 64 位）等于两层读回的着色像素数之和。
   - `vinst_sysval0`：`ViewInstanceCount` 为 0 的管线状态（按 `D3D12_GRAPHICS_PIPELINE_STATE_DESC` 建，不带视图实例化描述），像素着色器输出 `SV_ViewID`；整张读到视图号 0，即 R 为 0、G 与 B 为 128。
   - `opt_bundle`：Bundle 里设管线状态（带 `DYNAMIC_DEPTH_BIAS`）、三角形列表、顶点缓冲与 `RSSetDepthBias(-1000, 0, 0)`，并画整张 z=0.5 的四边形。调用方只设根签名、视口与裁剪框（Bundle 继承这三项），深度清 0.5、绑第一张目标之后执行这个 Bundle；随后重清深度、换第二张目标，不再设任何状态，直接再画一次。两张都整张着色即通过：第一张证明深度偏移在 Bundle 里能用，第二张证明 Bundle 里设的状态带出到调用方。这两项在 Bundle 里设：Bundle 不继承调用方的管线状态与图元拓扑。读回行先第一张、后第二张；不通过时原因行以 `in_bundle` 或 `after_bundle` 开头。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-X12`。行格式：
  - 能力行：`a<序号> test=caps opt3_hr=0x<8 位> view_instancing_tier=<0 或 1> opt5_hr=0x<8 位> render_pass_tier=<0 或 1> opt14_hr=0x<8 位> stencil_ref_mask=<0 或 1> opt15_hr=0x<8 位> dynamic_strip_cut=<0 或 1> opt16_hr=0x<8 位> dynamic_depth_bias=<0 或 1> opt18_hr=0x<8 位> render_passes_valid=<0 或 1> sample_positions_tier=<值>`。
  - 建立行：`a<序号> test=<子测试名> stage=setup` 之后是这一项建的对象的各个 `hr`（目标、深度模板、回读、根签名、管线状态、顶点与索引缓冲、Bundle 的分配器与列表等）与容量（行距、总字节数、`list4`、`list8`、`list9` 取没取到）。
  - 运行行：`a<序号> test=<子测试名> stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> removed=0x<8 位>`；一次提交多张列表的（挂起与恢复）行末另有 `lists=<张数>`。
  - 读回行：`a<序号> test=<子测试名> stage=read layer=<层号> read_hr=0x<8 位> judged=<判过的像素数> mismatch=<不符的像素数>`。
  - 比较行：`a<序号> test=<子测试名> stage=compare compare_hr=0x<8 位> judged=<判过的像素数> diff=<不符的像素数> drawn=<与黑色不同的像素数>`。
  - 深度模板行（`rpass_ds`）：`a<序号> test=rpass_ds stage=ds read_hr=0x<8 位> depth_l=<左半的深度> depth_r=<右半的深度> depth_bad=<不符的像素数> stencil_l=<左半一个像素的模板值> stencil_r=<右半一个像素的模板值> stencil_bad=<不符的像素数>`。
- 能力不报或接口取不到时各项打一行 `TEST <测试名> SKIP a<序号> reason=<原因>`，不计入 `pass` 与 `fail`。原因名：`render_passes_valid`（`RenderPassesValid` 为 0）、`ProgrammableSamplePositionsTier=<值>`、`independent_stencil_ref`、`dynamic_depth_bias`、`dynamic_strip_cut`、`view_instancing_tier`、`no_render_pass_list`、`no_list1`、`no_stencil_ref_list`、`no_depth_bias_list`、`no_strip_cut_list`、`bundle_create`、`warp_rt_self_read`（只在 WARP 上，`rpass_discard`）。
- 其余路径打一行 `TEST <测试名> PASS` 或 `TEST <测试名> FAIL <原因>`，计入 `pass` 或 `fail`。建对象失败的原因写出对象与返回值，例如 `target stage=tex hr=0x80070057`；子测试返回时一行判定都没有的，运行器打 `TEST <测试名> FAIL reason=no_result` 并计入 `fail`。
- 深度与模板两个平面的读回：`D24_UNORM_S8_UINT` 有两个子资源，0 是深度平面、1 是模板平面。回读缓冲按 `GetCopyableFootprints` 连取的两份足迹建，`rpass_ds` 对子资源 0 与 1 各录一次 `CopyTextureRegion`；深度取子资源 0 每纹素的低 24 位，模板取子资源 1 的每纹素 1 字节。两个平面都判：深度按上面一条的左右半取值，模板平面 4096 个像素全为 7，不符的像素数写 `stencil_bad`。
- 电脑上运行时有两处与判读有关的事实：
   - WARP 上图元拓扑未定义的绘制：`ExecuteCommandLists` 执行一张含有这种绘制的命令列表时设备被移除（`GetDeviceRemovedReason` 回 `0x887A0005`）。执行 Bundle 之后要重新设拓扑再画：Bundle 开始执行时拓扑置为未定义。本驱动对拓扑未设的绘制写原因、跳过，不移除设备（开发板实测）。
   - `rpass_discard`（见下面"`rpass_discard` 的用法"）：电脑上 WARP 与本机的 NVIDIA 适配器执行它时进程都崩溃。WARP 上这一项不录，打 `SKIP` 并写 `reason=warp_rt_self_read`；电脑上 `-x12` 只带 `-warp` 运行。
- 电脑上 WARP 实测（26100、x64、`-warp`）：二十项里十九行 `PASS`、`rpass_discard` 一行 `SKIP`，末行 `RESULT pass=19 fail=0 exit=0`；设 `RK_D3D12_RPASS=0` 再运行一遍，输出除 `D12P-PROC` 行的进程号与 `D12P-CREATE` 行的 `us=` 之外逐行相同（WARP 不读这个开关）。逐项的读回数值与输出全文所在见 [testing.md](testing.md) 的验证记录。

### `rpass_discard` 的用法

`rpass_discard` 在以 `DISCARD` 开始的通道里画一个覆盖整张的四边形：像素着色器经 SRV 读这张渲染目标的同一像素，再按 0.5 混合写回。D3D12 不允许这样使用同一张纹理：

- 这张纹理处于 `RENDER_TARGET`，这是只写状态；经 SRV 读它之前必须转到 `PIXEL_SHADER_RESOURCE` 或 `NON_PIXEL_SHADER_RESOURCE` [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_resource_states.md:70-74]。
- 读写同时进行只许在带 `ALLOW_SIMULTANEOUS_ACCESS` 的资源上，且写者不得改读者正在访问的纹素 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ne-d3d12-d3d12_resource_flags.md:113-115]；探针建这张纹理时只带了 `ALLOW_RENDER_TARGET`。
- 通道里不许把当前绑定的渲染目标从 `RENDER_TARGET` 屏障到任何读状态，调试层会报错 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:256-262、287-290]；应用读不到同一通道里写的内容。

规格对 `DISCARD` 的要求是读它不能引起 GPU 挂起，最多读到未定义的数据；读指 UAV、SRV、CBV、VBV、IBV、间接参数的绑定读与混合、深度测试引起的读 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:329-336]。HLK 的检查项说的也是依赖已有内容的混合或深度操作 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:932-934]。两者都不需要像素着色器采样正在写的目标。

电脑上 WARP 与本机的 NVIDIA GeForce RTX 4070 SUPER 执行这一绘制时进程都崩溃，崩溃不违反规格。开发板上这一项 `PASS` 只说明驱动容忍了这一用法，分不出驱动的对错：它的结果不作为驱动合规与否的依据。

## `-adv` 的步骤

`-adv` 与 `-gfx`、`-draw` 共用 `11_0` 的 checked 运行器，建设备、能力行、核心级整组跳过与换设备的规则都相同；明细行的前缀是 `D12P-ADV`。整组不开窗口、不画任何东西：只有能力查询、对象建立、缓冲拷贝与读回。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE`、`test=feature_levels` 与 `D12P-DEV … caps` 行。建不成设备时五项各打一行 `SKIP`；适配器最高只到核心级或给了 `-core` 时五行 `SKIP` 各写 `reason=core_level`。
3. `adv_caps` 依次查询 `D3D12_FEATURE_D3D12_OPTIONS`、`OPTIONS2`、`OPTIONS5`、`OPTIONS7`、`PROTECTED_RESOURCE_SESSION_SUPPORT` 与 `PROTECTED_RESOURCE_SESSION_TYPE_COUNT`。共打七行，字段依次是 `TiledResourcesTier`、`DepthBoundsTestSupported`、`SRVOnlyTiledResourceTier3`、`SamplerFeedbackTier`、`MeshShaderTier`、`Support` 与 `Count`，同时写各查询的 `hr` 与 `value`；`SamplerFeedbackTier` 与 `MeshShaderTier` 两行取自同一次 `OPTIONS7` 查询，`hr` 相同。`MeshShaderTier` 的取值是 `D3D12_MESH_SHADER_TIER`：0 为不支持，10 为层级 1 [SDK: um/d3d12.h:2779-2783]。PASS 只要求六个查询都成功，不判能力值的大小。
4. `adv_prot_caps` 重查 `PROTECTED_RESOURCE_SESSION_SUPPORT` 与 `PROTECTED_RESOURCE_SESSION_TYPE_COUNT`，再以 `NodeIndex=0`、`Count=0`、`pTypes=NULL` 查询 `PROTECTED_RESOURCE_SESSION_TYPES`。三行明细分别写 `stage=support`、`stage=type_count` 与 `stage=types`。PASS 要求三次查询都成功，`Support == D3D12_PROTECTED_RESOURCE_SESSION_SUPPORT_FLAG_NONE`，且 `TYPE_COUNT` 与 `TYPES` 返回的 `Count` 都为 0；任一条件不符都判 FAIL。
5. `adv_prot_create` 从设备 `QueryInterface` 取 `ID3D12Device4`，以 `NodeMask=0`、`Flags=D3D12_PROTECTED_RESOURCE_SESSION_FLAG_NONE` 调旧版 `CreateProtectedResourceSession`，明细写 `qi_hr`、`create_hr` 与 `created`。PASS 要求 QI 成功且建立返回失败；如果建出了对象，即使返回码失败也判 FAIL，并立即释放对象。`ID3D12Device4` 在项内释放。
6. `adv_prot_set_null` 建一个直接队列、一个直接命令分配器与一张直接命令列表，直接列表 `QueryInterface` 取 `ID3D12GraphicsCommandList3`；另建各 256 字节的上传堆、默认堆与回读堆缓冲，上传堆写公共命令图样。调用 `SetProtectedResourceSession(NULL)` 后录上传堆→默认堆→回读堆两次 `CopyBufferRegion`，关闭列表、提交、建栅栏并设完成事件，等待最多 5 秒，再逐字节比对。汇总明细写三件套、三块缓冲、QI、写图样、关闭、栅栏、信号、事件、等待与读回的各步结果，以及 `diff` 和 `removed`。PASS 要求上述对象与步骤都成功，`Close == S_OK`、`GetDeviceRemovedReason() == S_OK`、等待为 `WAIT_OBJECT_0`、读取成功且 `diff=0`；所有接口、资源、栅栏与事件都在项内释放。
7. `adv_til3d_reserved` 先查 `OPTIONS`，打一行 `INFO` 写明 64×64×32、`R8G8B8A8_UNORM`、单 mip、单采样与 `D3D12_TEXTURE_LAYOUT_64KB_UNDEFINED_SWIZZLE`，再按 `D3D12_RESOURCE_DIMENSION_TEXTURE3D` 建初始状态为 `COMMON` 的保留资源，打印 tier、建立 `hr`、`created` 与 `removed`。本项只记录，恒计 PASS；建出资源要释放。查询成功且 `TiledResourcesTier >= D3D12_TILED_RESOURCES_TIER_3` 时追加 `D12P-ADV a<序号> test=adv_til3d_reserved NOTE tier3_reported`。
8. 每项恰好打一行 `TEST adv_<名> PASS|FAIL`。子测试返回时没有任何判定行，checked 运行器补 `TEST <测试名> FAIL reason=no_result`。组末由 main 打 `RESULT`，不另写组内汇总。

## `-dbt` 的步骤

`-dbt` 与 `-gfx`、`-draw` 共用 `11_0` 的 checked 运行器，建设备、能力行、核心级整组跳过与换设备的规则都相同；明细行的前缀是 `D12P-DBT`。整组在 64×16 的离屏纹理上绘制并读回，不建窗口、不上屏。绘制的内容：64×16 的离屏纹理，不上屏。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 与 `test=feature_levels` 行。建不成设备时十二项各打一行 `SKIP`；适配器最高只到核心级或给了 `-core` 时十二行 `SKIP` 各写 `reason=core_level`。
3. 设备的 gate 查 `D3D12_FEATURE_D3D12_OPTIONS2`，打一行 `test=dbt_caps feature=OPTIONS2 field=DepthBoundsTestSupported hr=<…> value=<0 或 1>`。查询失败或 `DepthBoundsTestSupported` 为 0 时十二项各打一行 `TEST <名> SKIP a<序号> hr=… reason=caps object=OPTIONS2 field=DepthBoundsTestSupported value=0`，不建任何图形对象。
4. 每个子测试建 64×16 的 `R8G8B8A8_UNORM` 颜色与 `D32_FLOAT` 深度（多重采样一项的颜色是 4 采样，另建一张单采样的解析目的），按 `GetCopyableFootprints` 建回读缓冲，再建一张直接队列、一个直接命令分配器与一张直接命令列表；列表上取 `ID3D12GraphicsCommandList1` 用于 `OMSetDepthBounds`。
5. 除 `dbt_occlusion` 与 `dbt_early` 外，每项录两遍。第一遍清颜色黑、深度 1.0，然后画整张写深度（左缘 z=0、右缘 z=1，颜色写关闭）；第二遍深度测试 `ALWAYS`、深度写关闭、管线状态带 `DepthBoundsTestEnable`，`OMSetDepthBounds` 打开深度范围并画整张写不透明绿色 `(0, 1, 0, 1)`。像素中心第 x 列的深度是 `(x + 0.5) / 64`。关闭、执行、等完成之后把颜色拷进回读缓冲逐像素比对：界限内的列要整列 16 行都是绿色，界限外的像素要是清除后的黑色；一列里只有部分行绿判 `FAIL`。
   - `dbt_mid`：界限 (0.25, 0.75)，第 16～47 列共 32 列通过。
   - `dbt_full`：界限 (0, 1)，64 列通过。
   - `dbt_inverted`：界限 (0.75, 0.25)；下界大于上界时一律不通过，0 列通过。
   - `dbt_nan`：界限 (NaN, NaN)；运行时把 NaN 换成 0，等于 (0, 0)，0 列通过。
   - `dbt_left`：界限 (0, 0.5)，第 0～31 列通过。
   - `dbt_exact_edge`：界限 (16.5/64, 47.5/64)，恰好落在第 16 与第 47 列的像素中心，第 16～47 列通过。
   - `dbt_dynamic`：同一张列表上先设 (0, 0.5) 画进第一张颜色目标，再设 (0.25, 0.75) 画进第二张；第一张按 0～31 判、第二张按 16～47 判。
   - `dbt_bundle`：直接列表设 (0.25, 0.75) 之后执行第一张只含绘制的 Bundle；Bundle 不能设渲染目标、视口与根签名，这几项在执行时从直接列表继承，Bundle 只设自己的管线状态并绘制。第二张 Bundle 里先设 (0, 0.5) 再绘制。执行完两张 Bundle 之后，直接列表不再设界限、只重绑渲染目标与管线状态再画一次。三张目标依次按 16～47、0～31 与 0～31 判：第一张证明 Bundle 继承直接列表的界限，后两张证明 Bundle 里设的界限在执行完之后留在直接列表上。
   - `dbt_msaa4`：颜色为 4 采样，界限 (16.5/64, 47.5/64)，解析到单采样目的后读回：第 16 与第 47 列 4 个样本里过 2 个，绿色分量是 127 或 128；第 17～46 列 4 个样本全过，是 255；其余列是 0。每列的样本数按 D3D 的 4 采样标准位置 (-2,-6)、(6,-2)、(-6,2)、(2,6)（1/16 像素单位）计算。
6. `dbt_occlusion` 用一份没有像素段、只写深度目标的管线状态（深度测试 `ALWAYS`、深度写关闭）：先清颜色黑、深度 1.0 并画深度渐变，然后在一次遮挡查询里以界限 (0.25, 0.75) 画同一份几何。查询的样本数是 32 × 16 = 512；不通过的样本不计入查询。
7. `dbt_no_dsv` 的管线状态 `DSVFormat` 为 `DXGI_FORMAT_UNKNOWN`、`DepthBoundsTestEnable` 为真，绘制时不绑深度模板视图。没有深度缓冲时深度范围一律通过，64 列全绿。
8. `dbt_early` 的像素段带 `[earlydepthstencil]`，对一个 UAV 计数器做原子加；深度测试 `LESS`、深度写打开，界限 (0.4, 0.6)。先把颜色清黑、深度清 0.5，再用视口深度范围 0.25/0.25 画整张（顶点段写出的 z 一律映射到 0.25）。本项只打印三项读数：颜色通过的列数、深度读回的平均值与计数器值，执行与读回都返回 `S_OK` 即计 `PASS`；读数是观察结果，供判读"深度范围测试在像素着色器之前完成"时对照。
9. 每项恰好打一行 `TEST dbt_<名> PASS|FAIL`；建对象、关闭、等待、读回或像素比对任一步失败都判 `FAIL`，原因写出对象、字段与取值。子测试返回时没有任何判定行时，checked 运行器补 `TEST <测试名> FAIL reason=no_result`。每个子测试在判定之前释放它建的全部对象（纹理、描述符堆、缓冲、查询堆、管线状态、根签名、队列与列表）；`dbt_bundle` 另释放两张 Bundle 列表与两个分配器。组末由 main 打 `RESULT`。

- 明细行的前缀是 `D12P-DBT`。行格式：
  - 基本项：`a<序号> test=<名> bounds=<下界>,<上界> columns=<整列通过的列数> range=<按界限算出的通过列下界>..<上界> partial=<部分绿的列数> mismatch=<不符的像素数> first=<第一个不符像素的下标> close_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> removed=0x<8 位>`。
  - `dbt_dynamic`：`a<序号> test=dbt_dynamic left_columns=<…> mid_columns=<…> partial=<两个列数> mismatch=<两个像素数> close_hr=… wait=… read_hr=… removed=…`。
  - `dbt_bundle`：`a<序号> test=dbt_bundle inherited_columns=<…> bundle_columns=<…> persisted_columns=<…> partial=<…> mismatch=<三个像素数> close_hr=… wait=… read_hr=… removed=…`。
  - `dbt_msaa4`：`a<序号> test=dbt_msaa4 samples=4 bounds=<…> g16=<第 16 列的绿色分量> g47=<第 47 列的绿色分量> inner=17..46 mismatch=<…> first=<…> close_hr=… wait=… read_hr=… removed=…`。
  - `dbt_occlusion`：`a<序号> test=dbt_occlusion samples=<查询样本数> expected=512 close_hr=… wait=… read_hr=… removed=…`。
  - `dbt_no_dsv`：`a<序号> test=dbt_no_dsv dsv_format=UNKNOWN columns=<…> partial=<…> mismatch=<…> close_hr=… wait=… read_hr=… removed=…`。
  - `dbt_early`：`a<序号> test=dbt_early INFO columns=<…> depth_average=<平均值> counter=<计数器值> partial=<…> close_hr=… wait=… color_hr=… depth_hr=… counter_hr=… removed=…`。
- 电脑上 WARP 实测（26100、x64、`-warp`）：十二项全部 `PASS`，`dbt_caps` 报 `DepthBoundsTestSupported=1`，`dbt_early` 的读数是 `columns=64 depth_average=0.25 counter=1024`，末行 `RESULT pass=12 fail=0 exit=0`。

## `-sfb` 的步骤

`-sfb` 与 `-gfx`、`-draw` 共用 `11_0` 的 checked 运行器，建设备、能力行、核心级整组跳过与换设备的规则都相同；明细行的前缀是 `D12P-SFB`。整组只写离屏资源，不开窗口。绘制的内容：64×64 的离屏纹理，不上屏。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 与 `test=feature_levels` 行。建不成设备时十项各打一行 `SKIP`；适配器最高只到核心级或给了 `-core` 时十行 `SKIP` 各写 `reason=core_level`。
3. 设备的 gate 先后查 `D3D12_FEATURE_D3D12_OPTIONS7` 与 `D3D12_FEATURE_D3D12_OPTIONS2`，各打一行：`test=sfb_caps feature=OPTIONS7 field=SamplerFeedbackTier hr=<…> value=<0 或 90 或 100>` 与 `test=sfb_caps feature=OPTIONS2 field=ProgrammableSamplePositionsTier hr=<…> value=<0、1 或 2>`。查询失败时行里写出失败的 `hr`，取值按 0 处理。判定次序：`SamplerFeedbackTier` 为 `D3D12_SAMPLER_FEEDBACK_TIER_NOT_SUPPORTED`（0）时十项各打一行 `SKIP` 与 `reason=SamplerFeedbackTier=0`，不建任何反馈图；不为 0 而 `ProgrammableSamplePositionsTier` 低于 `D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_1` 时，除 `sfb_create` 外九项各打一行 `SKIP` 与 `reason=ProgrammableSamplePositionsTier=<值>`，`sfb_create` 只建图，仍然运行并判定。原因：这九项都用 `ResolveSubresourceRegion` 的编码或解码方式读写反馈图，反馈图只能经由该接口转码[参考: ext-src\DirectX-Specs\d3d\SamplerFeedback.md:500-503]；规范规定可编程采样位置层级低于 1 的设备上调用该接口会被移除设备[参考: ext-src\DirectX-Specs\d3d\ProgrammableSamplePositions.md:595-596]。两条判定只看设备的回答，与是否给 `-warp` 无关；`SKIP` 不计入 `pass` 与 `fail`。
4. 反馈图用 `ID3D12Device8::CreateCommittedResource2` 建：`TEXTURE2D`、`D3D12_RESOURCE_DESC1` 的宽高与 mip 数取自配对纹理、`Layout` 为 `UNKNOWN`、单采样、`Flags` 为 `ALLOW_UNORDERED_ACCESS | ALLOW_SIMULTANEOUS_ACCESS`，区域由 `SamplerFeedbackMipRegion` 给出。不透明格式是 `DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE`（189）与 `DXGI_FORMAT_SAMPLER_FEEDBACK_MIP_REGION_USED_OPAQUE`（190）。
5. 反馈 UAV 用 `ID3D12Device8::CreateSamplerFeedbackUnorderedAccessView` 写进一张着色器可见的堆（槽 0 是 UAV、槽 1 是配对纹理的 SRV）；同一份 UAV 另写进一张非着色器可见的堆，供 `ClearUnorderedAccessViewUint` 的 CPU 句柄与资源参数使用。转码用 `ID3D12GraphicsCommandList1::ResolveSubresourceRegion` 的方式 4（编码）与 5（解码），非不透明一侧是 `R8_UINT` 纹理或缓冲。资源状态的转换都显式录：反馈图在 `COMMON`、`UNORDERED_ACCESS`、`RESOLVE_SOURCE`、`RESOLVE_DEST`、`COPY_SOURCE` 与 `COPY_DEST` 之间，解码目的在 `RESOLVE_DEST` 与 `COPY_SOURCE` 之间。
6. `sfb_create` 建两种反馈图：MinMip 的配对 256×256、区域 8×8、9 级；MipRegionUsed 的配对 100×100、区域 8×8、7 级、数组 2。再按区域 2×4 建一次，只打印 `hr` 与 `created`（行里写 `INFO`，不计判定）；运行时以 `E_INVALIDARG` 拒绝。PASS 要求前两张都建成。
7. `sfb_clear_decode` 分三轮：提交的 MinMip 直接解码到 32×32 的 `R8_UINT`；`ClearUnorderedAccessViewUint` 之后再次解码；MipRegionUsed 的图配对 64×64、区域 4×4、7 级，以 `UINT_MAX` 的子资源号解码整张到 64×64、7 级的 `R8_UINT`（补足规则见本节末），逐级只读回有效区域（逐级 16×16、8×8、4×4、2×2、1×1、1×1、1×1）。前两轮要求 1024 个纹素都是 0xFF，第三轮要求每一级有效区域的纹素都是 0。
8. `sfb_minmip_roundtrip` 把十个值写进 32×32 的 `R8_UINT` 来源的第 0 行前十个纹素（其余 0xFF），编码进 MinMip 图再解码，逐纹素比对：0、1、2、7、13、14 保持原值，15、200、`0xFE`、`0xFF` 变 0xFF。
9. `sfb_mipused_roundtrip` 的图样是有效区域内 `(x*7 + y*3 + 级) % 5 == 0` 为 0xFF、否则 0，有效区域外一律 0；来源与解码目标都是补足后的 64×64、7 级 `R8_UINT`；编码进配对 64×64、区域 4×4、7 级的 MipRegionUsed 图再解码，逐级在有效区域内逐纹素比对（有效区域外不判定），每一级同时打印实测的 0xFF 纹素数。行里的 `size=` 是该级有效区域的宽高。
10. `sfb_write_level` 用计算着色器 `sfb_write_level_cs` 按四组（级、uv）各写一次：每组先清除、再派发一个线程、再解码。uv 与区域取自 `sfb_expect.txt`：级 0 在 uv (0.109375, 0.171875)、级 1 在 (0.156250, 0.156250)、级 2 在 (0.187500, 0.062500)、级 3 在 (0.125000, 0.125000)。判定：该组列出范围的左上角的解码值等于该级，其余纹素只能是该级或 0xFF，等于该级的纹素都落在列出的范围内。
11. `sfb_write_ps` 在 64×64 的离屏 `R8G8B8A8_UNORM` 上画覆盖整张的六顶点四边形，像素着色器 `sfb_write_ps` 用边缘钳位的点采样器对 256×256、9 级的配对纹理写 `WriteSamplerFeedback`（缩小 4 倍），解码后要求 32×32 个纹素都是 2；顶点着色器 `sfb_quad_vs` 按 `SV_VertexID` 取六个角。两项的着色器按 `cs_6_5` 与 `ps_6_5` 编：采样器反馈的写入操作只在着色器模型 6.5 及以上的档可用，`dxc` 在 `cs_6_0` 与 `ps_6_0` 下拒绝。
12. `sfb_copy` 用计算着色器写第一组之后 `CopyResource` 到另一张同描述的反馈图，两张各解码一次并逐字节比对，同时要求两张图在写入区域的解码值是 0。`sfb_null` 的反馈 UAV 以空配对资源建，着色器按原样写，要求原图解码仍全 0xFF。`sfb_discard` 在 64 KiB 堆上放置一张 MinMip 图，先清除再写一组（要求解码有非 0xFF 的纹素），再 `DiscardResource`，要求解码全 0xFF。`sfb_buffer` 从 1024 字节的缓冲编码同一组十个值，再解码到 32×32 纹理与 1024 字节缓冲，两者逐字节相同且与十个值的期望相同。
13. MipRegionUsed 转码纹理的补足规则（`sfb_clear_decode` 第三轮与 `sfb_mipused_roundtrip` 用到）：转码纹理要有配对纹理的 mip 数，而解码尺寸（配对 / 区域，这里是 16×16）的完整 mip 链只有 5 级，D3D12 不收 mip 数超过完整 mip 链的纹理。规范允许补足："There may be a requirement of padding the transcode resource in order to have the necessary number of mips."[参考: ext-src\DirectX-Specs\d3d\SamplerFeedback.md:515-531]。转码纹理的宽、高各取 0 级解码尺寸与 `1 << (mip 数 - 1)` 两者中的大者（这里是 64×64）。第 L 级只有左上角的有效区域参与转码：宽 `ceil(max(1, 配对宽 >> L) / 区域宽)`，高同理；这与本驱动解码与编码着色器的派发范围相同。编码来源在有效区域外填 0。MinMip 的转码纹理是 1 级，不补足。
14. 每项恰好打一行 `TEST sfb_<名> PASS|FAIL|SKIP`；建对象、关闭、等待、读回或比对任一步失败都判 `FAIL`，原因写出对象、字段与取值。子测试返回时没有任何判定行时，checked 运行器补 `FAIL reason=no_result`。每个子测试在判定之前释放它建的全部对象（反馈图、配对纹理、解码目的与回读缓冲、描述符堆、根签名、管线状态、命令队列与命令列表）；组末由 main 打 `RESULT`。

- 明细行的前缀是 `D12P-SFB`。行格式：
  - `sfb_create`：`dev8_hr=<8 位> kind=min_mip paired=256x256 region=8x8 mips=9 layers=1 format=189 hr=<8 位> created=<0|1>`、`kind=mip_region_used paired=100x100 … format=190`、`kind=region_2x4 INFO paired=256x256 region=2x4 … hr=<8 位> created=<0|1>`。
  - `sfb_clear_decode`：每一轮 `stage=run close_hr=<8 位> fence_hr=<8 位> signal_hr=<8 位> wait=<等待结果> removed=<8 位>`；`stage=fresh size=32x32 ff=<…> diff=<…> first=<…>`；`stage=cleared ff=<…> diff=<…> first=<…>`；`stage=mip_region_used mip=<…> size=<宽>x<高> zero=<…> diff=<…> first=<…>`。
  - `sfb_minmip_roundtrip`：`decoded=<十个 编码:解码 的十六进制对> expected=<同样的十对>` 与 `ten=<…>/10 diff=<…> first=<…>`。
  - `sfb_mipused_roundtrip`：`mip=<…> size=<宽>x<高> ones=<…> diff=<…> first=<…>`。
  - `sfb_write_level`：`level=<…> uv=<u>,<v> rect=x<…>..<…> y<…>..<…> rep=<…> base=<…> inside=<…> outside=<…> other=<…> first_bad=<…> lvl_first=x<…>,y<…>`。
  - `sfb_write_ps`：`expected=2 size=32x32 diff=<…> first=<…>`。
  - `sfb_copy`：`stage=source rep=<…> expected=0` 与 `stage=copy rep=<…> bytes=1024 mismatch=<…> first=<…>`。
  - `sfb_null`：`paired=NULL ff=<…> diff=<…> first=<…>`。
  - `sfb_discard`：`stage=written size=32x32 non_ff=<…> first_ff=<…>` 与 `stage=discarded ff=<…> diff=<…> first=<…>`。
  - `sfb_buffer`：`size=32x32 tex_diff=<…> buf_diff=<…> tex_vs_buf=<…> first=<…>`。
- 行里的 `rep`、`base`、`inside`、`outside`、`other`、`lvl_first`、`ones`、`ff`、`zero`、`non_ff`、`first_ff`、`diff`、`first`、`first_bad`、`mismatch`、`tex_diff`、`buf_diff`、`tex_vs_buf`、`created`、`wait` 与各 `hr` 都是实测值（读回的纹素、实测的计数与运行时的返回值）。`expected=` 后面的字符串、`rect=`、`uv=`、`level=`、`paired=`、`region=`、`mips=`、`layers=`、`format=` 与各 `expected=` 是期望值（取自 `sfb_expect.txt` 或本文件写明的固定值）。`ones` 是实测的 0xFF 纹素数，`sfb_expect.txt` 里同一级的值是期望值。
- 电脑上 WARP 实测（26100、x64、`-warp`）：`sfb_caps` 报 `SamplerFeedbackTier=100`；五项 `PASS`（`sfb_create`、`sfb_clear_decode`、`sfb_write_level`、`sfb_write_ps`、`sfb_copy`），五项 `SKIP`，末行 `RESULT pass=5 fail=0 exit=0`。五项 SKIP 的原因与读数：
  - `sfb_mipused_roundtrip` 写 `reason=warp_padded_transcode`：WARP 实测，补足后的 64×64 转码纹理只写左上角的解码尺寸（0 级 16×16），但区域内的解码值成块重复（0 级 4×4 一块、1 级 2×2 一块），0 级 `ones=64 diff=84`、1 级 `ones=12 diff=12`，2～6 级 `diff=0`。本驱动与 vkd3d-proton 按反馈图的解码尺寸逐纹素转码，两者不同；硬件适配器上这一项正常判定。
  - `sfb_minmip_roundtrip` 与 `sfb_buffer` 写 `reason=warp_encoding`：WARP 的不透明布局与 vkd3d-proton 的不同，十个值编码再解码得到 `0f:0f`、`c8:08`、`fe:1e`（其余与原值相同），不是 0xFF。
  - `sfb_write_level` 的级 1～3 只把采样点所在的 0 级区域解码成该级（`lvl_first` 依次是 x5,y5、x6,y2、x4,y4），范围左上角的 `rep` 是 255；本项按规范允许的"只有一个纹素"表示接受并打一行 `NOTE representation=single_texel_at_sample_region`，判 `PASS`。
  - `sfb_null` 写 `reason=warp_null_write`：空配对资源的 UAV 仍然写进了图，采样点所在的纹素 (3,5) 解码成 0。
  - `sfb_discard` 写 `reason=warp_discard`：`DiscardResource` 之后那一处写入仍在。
- 这些读数只用于判读运行时一侧的行为；开发板上按本驱动自己的编码与规范语义判定，这五项不跳过。

## `-present` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-draw` 相同（硬件适配器；给 `-warp` 时只有 WARP 适配器）。打印 `D12P-ADAPTER` 行。
3. 开窗口（见"探针的画面"），打印 `D12P-PRESENT window` 行。
4. 对每个目标适配器按 `11_0` 建一次设备。本组与 `-gfx`、`-draw` 共用运行器，建设备、能力行、换设备与整组 `SKIP` 的规则都与 `-draw` 相同。设备建出、核心级判断之后过本组的 gate：按设备的 LUID 经 `EnumAdapterByLuid` 找到适配器，逐个输出比对 `DXGI_OUTPUT_DESC::Monitor` 与 `MonitorFromWindow` 的回答，回答与 `present_interval` 的显示器行同一格式，`test=` 写 `present_gate`。本组只测拥有探针窗口所在显示器的适配器：窗口不在该适配器的输出上时（例如虚拟显示器的间接显示适配器，没有输出，在它上面建交换链被系统以与驱动无关的错误拒绝），打一行 `test=present_gate window_on_adapter=0 reason=window_not_on_adapter`，九项各打一行 `SKIP` 与 `reason=window_not_on_adapter`，不建交换链。给了 `-warp` 时不查这条规则（电脑自测只用 WARP，WARP 没有输出）。gate 用的工厂建不成时按不跳过处理并写一行原因：不因探针自身的问题跳过被测适配器。
5. 依次运行九项子测试。前三项（建立类）只建交换链、不呈现；后六项（呈现类）每帧把底色与方块写进交换链的缓冲并 `Present`。建立类的三项各自用 `CreateDXGIFactory2` 建一个 `IDXGIFactory2`、在设备上建一个直接队列（普通优先级），并对窗口调用 `MakeWindowAssociation(DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER)`，使 DXGI 不改窗口。交换链一律经 `CreateSwapChainForHwnd` 建在直接队列上：256×256，`SampleDesc` 为 1/0，`BufferUsage` 为 `DXGI_USAGE_RENDER_TARGET_OUTPUT`，`Scaling` 为 `DXGI_SCALING_STRETCH`，`AlphaMode` 为 `UNSPECIFIED`，`Flags` 为 0。
   - `present_factory`：取设备所在适配器的 LUID，`CreateDXGIFactory2` 建 `IDXGIFactory4`，经 `EnumAdapterByLuid` 找到同一适配器；经 `IDXGIFactory5::CheckFeatureSupport` 查 `DXGI_FEATURE_PRESENT_ALLOW_TEARING`；枚举该适配器的输出（WARP 适配器没有输出），对每个输出与四种格式各调用 `IDXGIOutput3::CheckOverlaySupport` 与 `IDXGIOutput4::CheckOverlayColorSpaceSupport`（8 位与 10 位格式用 `DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709`，`R16G16B16A16_FLOAT` 用 `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709`），关心的设备先传 `ID3D12Device`、再传直接队列，两次都打印。只打印，不判定，不打印 `TEST`。
   - `present_create`：四种格式（`R8G8B8A8_UNORM`、`B8G8R8A8_UNORM`、`R10G10B10A2_UNORM`、`R16G16B16A16_FLOAT`）× 两种翻页模型（`FLIP_DISCARD`、`FLIP_SEQUENTIAL`）× 2 与 3 个缓冲，共 16 次建立。每次建出后对每个缓冲调用 `GetBuffer`（`ID3D12Resource`）、`GetDesc` 与 `GetHeapProperties`，打印资源描述与堆属性，再释放交换链。
   - `present_resize0`：建一个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、2 个缓冲的交换链，不呈现，`ResizeBuffers(0, 192, 192, DXGI_FORMAT_UNKNOWN, 0)`，再改回 256×256；每次之后打印缓冲 0。
   - 呈现类的六项共用一副骨架：建 `IDXGIFactory2`、直接队列、直接命令分配器与直接命令列表（列表建成即关闭，每帧先复位分配器与列表），再建交换链（`FLIP_DISCARD`、`DXGI_SCALING_STRETCH`）与按缓冲数建的 `RTV` 堆；每帧取当前缓冲（`IDXGISwapChain3::GetCurrentBackBufferIndex`），从它在上一帧之后的状态转到 `RENDER_TARGET`，整张清底色、在 y=112 清一个 32×32 的方块，再以同色在同一矩形画一次方块（铺满视口的四边形经裁剪框只留方块的矩形；`gfx_input_vs` 与 `gfx_interp_ps`，`TEXCOORD` 恒为方块色的红、绿两个分量，z 为 0，管线状态按缓冲格式建、一个子测试之内按格式缓存，每个子测试结束时放掉并打一行 `draw_released`，不留到运行器核对与重建设备的时候），转到 `PRESENT`，关闭并执行到完成（栅栏与事件，上限 5 s），再 `Present`。最后一帧之后取三次窗口消息、`DwmFlush` 三次、等 300 ms，再按缓冲坐标取屏幕上的颜色（缓冲比窗口小时按客户区宽高比例换算，见"探针的画面"）。每个子测试开始前都打印一行建立行 `fmt=<格式名> buffers=<缓冲数> size=<宽>x<高> flags=0x<标志> sc_hr=… rtv_hr=…`。
   - `present_frames`：`B8G8R8A8_UNORM`、2 个缓冲、`Present(1, 0)` 120 帧；最后一帧之后取窗口中心与方块中心两点，与这两点按方块位置应有的颜色比较，每通道的差不超过 4。
   - `present_formats`：四种格式各一个 2 个缓冲的交换链，各 60 帧、`Present(1, 0)`；每种各取窗口中心与方块中心两点，`R16G16B16A16_FLOAT` 的容差 8，其余 4。10 位缓冲的底色清 `257/1023`、方块清 `642/1023`；FP16 缓冲按线性（scRGB）清 0.0513 与 0.3515，使屏上的亮度与 8 位相同。
   - `present_interval`：一张 `B8G8R8A8_UNORM`、3 个缓冲的交换链上，同步间隔 0、1、2 各 60 帧，打印每种的平均帧间隔 `avg_us`、主显示器的刷新周期 `refresh_us`（`EnumDisplaySettingsW` 的 `dmDisplayFrequency`）与两者之比的千分数 `ratio_per_mille`。间隔 0 只打印。
   - `present_tearing`：经 `IDXGIFactory5::CheckFeatureSupport` 查 `DXGI_FEATURE_PRESENT_ALLOW_TEARING`；支持时建 2 个缓冲、带 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` 的交换链，`Present(0, DXGI_PRESENT_ALLOW_TEARING)` 60 帧；不支持时打 `SKIP` 与 `reason=no_tearing`。
   - `present_resize`：`B8G8R8A8_UNORM`、2 个缓冲，先呈现 10 帧，再 `ResizeBuffers(0, 192, 192, DXGI_FORMAT_UNKNOWN, 0)` 呈现 10 帧，再改回 256×256 呈现 10 帧；改尺寸之前放掉 `RTV` 堆（描述符持有缓冲的引用），之后按新缓冲重建。每一段之后取窗口中心与方块中心两点。
   - `present_loop`：先建拆并呈现 4 次预热（前几次呈现时 DXGI 与合成器建立一次性对象），记下进程句柄数、私有字节数与按类型统计的句柄表，再建拆交换链 50 次、每次呈现 1 帧；打印前后的句柄数、私有字节数、两份类型表与两表之差。类型表的统计见下面输出行的 `handle_types` 一行。
6. 每个子测试结束时（包括子测试自己打 `SKIP` 与无法创建窗口、工厂或队列的路径）写一行 after 行：当时进程的句柄数与私有字节数。口径与 `present_loop` 汇总行的 `handles`、`private_bytes` 相同；整组被 gate 跳过时子测试没有运行，不写这一行。
7. 关窗口，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-PRESENT`。`screen=0x<6 位>` 是建立或改尺寸之后（经 `DwmFlush` 等合成上屏）屏幕上窗口中心一点的颜色（`RRGGBB`），取不到时为 `0xffffffff`；只打印，不判定，用于核对画面没有变化。行格式：
  - 窗口行：`window x=64 y=64 w=256 h=256 bg=0x404040 screen=0x<6 位>`；建不成窗口时为 `window class=d3d12probe_present register failed err=<GetLastError>` 或 `window create failed err=<GetLastError>`。
  - `present_factory` 的输出行：`a<序号> test=present_factory output=<序号> name="<DeviceName>" attached=<0|1> desktop=<左>,<上>,<右>,<下> rotation=<DXGI_MODE_ROTATION>`；接口行 `output=<序号> output3_hr=0x<8 位> output4_hr=0x<8 位>`；回答行 `output=<序号> fmt=<格式名> concerned=<device|queue> overlay_hr=0x<8 位> overlay_flags=0x<标志> cs=<G22_P709|G10_P709> cs_hr=0x<8 位> cs_flags=0x<标志>`（取不到接口时 `hr` 写 `0x80004002`，与接口行对照区分）。
  - `present_factory` 的汇总行：`a<序号> test=present_factory factory_hr=0x<8 位> luid=<高>:<低> adapter_hr=0x<8 位> tearing_hr=0x<8 位> allow_tearing=<0|1> queue_hr=0x<8 位> outputs=<个数> enum_end_hr=0x<8 位>`。`enum_end_hr` 是结束枚举的那次 `EnumOutputs` 的返回值，正常为 `0x887a0002`（`DXGI_ERROR_NOT_FOUND`）。
  - 准备行（`present_create` 与 `present_resize0`）：`a<序号> test=<子测试名> factory_hr=0x<8 位> queue_hr=0x<8 位>`。
  - `present_create` 的建立行：`a<序号> test=present_create fmt=<格式名> effect=<flip_discard|flip_sequential> buffers=<2|3> hr=0x<8 位> screen=0x<6 位>`；汇总行 `a<序号> test=present_create ok=<建成的组合数> total=16 removed=0x<8 位>`。
  - `present_resize0` 的建立行：`a<序号> test=present_resize0 fmt=B8G8R8A8_UNORM effect=flip_discard buffers=2 hr=0x<8 位>`；改尺寸行 `a<序号> test=present_resize0 resize=<192|256> hr=0x<8 位> screen=0x<6 位>`。
  - 缓冲行（两项共用）：`a<序号> test=<子测试名> buf=<下标> hr=0x<8 位> dim=<D3D12_RESOURCE_DIMENSION> w=<宽> h=<高> depth=<DepthOrArraySize> mips=<MipLevels> fmt=<DXGI_FORMAT 数值> samples=<采样数> layout=<D3D12_TEXTURE_LAYOUT> flags=0x<D3D12_RESOURCE_FLAGS> align=<Alignment> heap_hr=0x<8 位> heap_type=<D3D12_HEAP_TYPE> cpu_page=<CPUPageProperty> pool=<MemoryPoolPreference> heap_flags=0x<D3D12_HEAP_FLAGS>`。`hr` 是 `GetBuffer` 的返回值，`heap_hr` 是 `GetHeapProperties` 的返回值。电脑上 WARP 实测：四种格式的缓冲都是 `dim=3 layout=0 flags=0x1 align=65536 heap_type=1 heap_flags=0x8d`（`ALLOW_RENDER_TARGET`；默认堆；`SHARED | DENY_BUFFERS | ALLOW_DISPLAY | DENY_NON_RT_DS_TEXTURES`）。
  - 呈现类的建立行：`a<序号> test=<子测试名> fmt=<格式名> buffers=<缓冲数> size=<宽>x<高> flags=0x<DXGI_SWAP_CHAIN_FLAGS> sc_hr=0x<8 位> rtv_hr=0x<8 位>`；`sc_hr` 是 `CreateSwapChainForHwnd` 的返回值，`rtv_hr` 是 `RTV` 堆与各缓冲视图的建立结果。`Flags` 只有 `present_tearing` 是 `0x800`（`ALLOW_TEARING`）。
  - 取样行（窗口中心与方块中心各一行）：`a<序号> test=<子测试名> point=<window|square> bx=<缓冲 x> by=<缓冲 y> screen=<屏幕 x>,<屏幕 y> expect=0x<6 位> got=0x<6 位> diff=<每通道最大差> tol=<容差>`。`bx`、`by` 是点在该子测试当前缓冲里的坐标（窗口中心取宽高的一半，方块中心取方块的中点），`screen` 是按客户区比例换算到屏幕上的位置，`got` 是那里读到的颜色，读不到时 `0xffffffff`（`diff=256`）。
  - `present_frames` 的汇总行：`a<序号> test=present_frames frames=<帧数> present_hr=0x<8 位> last_x=<最后一帧方块的左边> removed=0x<8 位>`。
  - `present_formats` 的汇总行：`a<序号> test=present_formats ok=<两点都符的格式数> total=4 frames=60 removed=0x<8 位>`。
  - `present_interval` 的显示器行（三种间隔之前一行）：`a<序号> test=present_interval window_monitor=<HMONITOR> luid=<高>:<低> factory4_hr=0x<8 位> adapter_hr=0x<8 位> outputs_checked=<比对过的输出数> window_on_adapter=<0|1>`。gate 与 `present_interval` 共用这份格式，`test=` 写 `present_gate`。`window_on_adapter` 为 1 表示窗口所在的显示器（`MonitorFromWindow`）是设备所在适配器（按设备的 LUID 经 `EnumAdapterByLuid` 取）的一个输出（`DXGI_OUTPUT_DESC` 的 `Monitor` 相同）；WARP 没有输出，恒为 0。
  - gate 的原因行：窗口不在适配器的输出上时为 `a<序号> test=present_gate window_on_adapter=0 reason=window_not_on_adapter`，九项的 `SKIP` 行随后；gate 用的工厂建不成时为 `a<序号> test=present_gate factory_hr=0x<8 位> reason=factory_failed keep_adapter=1`，本适配器不跳过。
  - `present_interval` 的间隔行：`a<序号> test=present_interval sync=<0|1|2> frames=<帧数> avg_us=<平均帧间隔> refresh_us=<刷新周期> ratio_per_mille=<千分数> present_hr=0x<8 位> treated_as_1=<0|1>`。`treated_as_1` 为 1 表示 `window_on_adapter=0` 且间隔 2 的比值落在 0.8～1.6 倍之间（运行时按 1 帧处理）。
  - `present_tearing` 的汇总行：`a<序号> test=present_tearing frames=<帧数> present_hr=0x<8 位> tearing=1`；不支持撕裂时打 `TEST present_tearing SKIP a<序号> reason=no_tearing tearing_hr=0x<8 位> allow_tearing=<0|1>`。
  - `present_resize` 的改尺寸行：`a<序号> test=present_resize resize=<192x192|256x256> hr=0x<8 位> buf_hr=0x<8 位> w=<宽> h=<高>`。
  - `present_loop` 的汇总行：`a<序号> test=present_loop n=50 ok=<呈现成功的次数> handles=<前>-><后> private_bytes=<前>-><后> present_hr=0x<8 位>`。
  - 每项的 after 行：`a<序号> test=<子测试名> after handles=<当时进程的句柄数> private_bytes=<当时进程的私有字节数>`。子测试运行到的路径都写：子测试自己打 `SKIP` 与无法创建窗口、工厂或队列时也写；整组被 gate 跳过时子测试没有运行，不写 after 行。口径与 `present_loop` 汇总行的两个字段相同。
  - `present_loop` 的类型表与差表：`a<序号> test=present_loop handle_types point=<start|end> <类型>=<个数> …`，按类型名的字典序排列，各字段以空格分隔；`a<序号> test=present_loop handle_types diff <类型>=<+n|-n> …`，只列两份类型表之间计数不同的类型（只有一边有的类型按 0 计），没有差时写 `none`。统计与 `-handletypes` 相同：`GetProcessHandleCount` 取个数，句柄值从 4 起按 4 递增用 `GetHandleInformation` 判有效，有效的用 `NtQueryObject` 的 `ObjectTypeInformation` 取类型名（`ntdll.dll` 的导出经 `GetProcAddress` 取）；类型名里的空格写成下划线，最多记 48 种，更多的并入 `other`。
  - `-handletypes` 的类型表：`D12P-HANDLES <类型>=<个数> …`，一行、按与 `present_loop` 相同的做法统计，不建设备、不开窗口。
- 建立类三项不调用 `Present`，交换链的缓冲不上屏；呈现类六项调用 `Present`，判屏上两点的颜色。
- 建不成设备、适配器最高只到核心级或给了 `-core` 时，九项各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`（核心级时行末写 `reason=core_level`），不计入 `pass` 与 `fail`。窗口不在适配器的输出上时同样九行 `SKIP`，行末写 `reason=window_not_on_adapter`（gate 的约定，见步骤 4）。
- 没给 `-warp` 且没有任何适配器拥有探针窗口所在的显示器（九项全被 gate 跳过）时，关窗口之后补一行 `TEST present_gate FAIL no target adapter owns the monitor of the probe window`，计入 `fail`。

## `-dflip` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-draw` 相同（硬件适配器；给 `-warp` 时只有 WARP 适配器）。打印 `D12P-ADAPTER` 行。
3. 开窗口（见"探针的画面"第 3 条），打印 `D12P-DFLIP window` 行。不给 `-size` 时窗口铺满主显示器：左上角在屏幕 (0,0)，宽高取 `GetSystemMetrics(SM_CXSCREEN)` 与 `SM_CYSCREEN`；给 `-size <n>` 时是主显示器正中 n×n 的窗口。窗口建出后 `DwmFlush` 一次，取屏幕中心一点的颜色打印，用 `screen` 字段核对底色。
4. 只对第一个目标适配器按 `11_0` 建一次设备（全屏窗口只进入一次、退出一次，运行时长就是 `-seconds` 的时长）。建不成设备时另建一台 `1_0_CORE` 设备查最高功能等级，按 `-gfx` 的规则区分核心级：`dflip_run` 一行 `SKIP`，核心级时行末写 `reason=core_level`。建出设备时打印 `test=feature_levels`、`D12P-DEV … caps` 两行；适配器最高只到核心级或给了 `-core` 时同样整组打 `SKIP`。
5. 运行 `dflip_run` 这一个子测试：
   - `CreateDXGIFactory2` 建 `IDXGIFactory2`，在设备上建一个直接队列，并对窗口调用 `MakeWindowAssociation(DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER)`；建一个直接命令分配器与一张直接命令列表（列表建成即关闭，每帧先复位）。
   - 经 `CreateSwapChainForHwnd` 建交换链：宽高取窗口的宽高，`Format` 为 `B8G8R8A8_UNORM`，`BufferCount` 为 3，`SwapEffect` 为 `FLIP_DISCARD`，`Scaling` 为 `DXGI_SCALING_STRETCH`，`AlphaMode` 为 `UNSPECIFIED`，`Flags` 为 0；取 `IDXGISwapChain3` 与 `IDXGISwapChainMedia`；按 3 个缓冲建 `RTV` 堆。取不到媒体接口时不判失败，统计行的 `stats_hr` 写 `QueryInterface` 的返回值。
   - 每帧取当前缓冲（`IDXGISwapChain3::GetCurrentBackBufferIndex`），从它在上一帧之后的状态转到 `RENDER_TARGET`，整张清 `RGB(64,64,64)`，再在屏幕中线上清一个 48×48 的方块 `RGB(0,160,0)`（方块的上边为 `(高 - 48) / 2`），转到 `PRESENT`，关闭并执行到完成（栅栏与事件，上限 5 s），再 `Present(1, 0)`；方块每帧右移 4 像素，越过缓冲宽度减 48 时回到 16。
   - 每跨过一个整秒取一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia`，打印 `CompositionMode` 与 `PresentCount` 连同这一秒里 `Present` 的 `hr`；接口取不到或调用失败时只写 `stats_hr`。运行满 `-seconds` 秒（缺省 20）为止。
6. 打印收尾行（时长、帧数、实际耗时、最后一帧方块的左边、`Present` 与媒体接口的返回值、设备的移除原因），释放交换链、`RTV` 堆、列表、分配器、队列与工厂，打印 `TEST dflip_run`，再关窗口。
7. 列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-DFLIP`。行格式：
  - 窗口行：`window x=<左> y=<上> w=<宽> h=<高> bg=0x<6 位> fullscreen=<0|1> screen=0x<6 位>`。`screen` 是 `DwmFlush` 之后屏幕中心一点的颜色，取不到时为 `0xffffffff`；只打印。建不成窗口时为 `window class=d3d12probe_dflip register failed err=<GetLastError>` 或 `window create failed err=<GetLastError>`。
  - 能力行：`a1 test=feature_levels hr=0x<8 位> max=0x<等级>`。
  - 准备行：`a<序号> test=dflip_run seconds=<时长> factory_hr=0x<8 位> queue_hr=0x<8 位>`。
  - 交换链行：`a<序号> test=dflip_run fmt=B8G8R8A8_UNORM effect=flip_discard buffers=3 size=<宽>x<高> flags=0x0 sc_hr=0x<8 位> media_hr=0x<8 位> rtv_hr=0x<8 位>`。`media_hr` 是 `QueryInterface(IID_IDXGISwapChainMedia)` 的返回值。
  - 每秒的统计行：`a<序号> test=dflip_run second=<第几秒> elapsed_us=<自开始起的微秒数> frames=<帧数> present_hr=0x<8 位> stats_hr=0x<8 位> mode=<composed|overlay|none|composition_failure|unknown> present_count=<计数>`。接口取不到或调用失败时 `mode=- present_count=-`。
  - 收尾行：`a<序号> test=dflip_run seconds=<时长> frames=<帧数> elapsed_us=<微秒数> last_x=<最后一帧方块的左边> present_hr=0x<8 位> media_hr=0x<8 位> removed=0x<8 位>`。`removed` 是执行之后 `GetDeviceRemovedReason` 的返回值。
- 判定只有一项：窗口与交换链建出，`RTV` 堆、队列、分配器与列表都建出，每一帧的 `Present(1, 0)` 都返回 `S_OK`，实际耗时达到 `-seconds` 的时长。媒体帧统计的返回值与内容只打印，不判定。
- 本子测试不判直接翻转。应用缓冲能不能进直接翻转由 dwm 的询问、内核的段选择与翻页核对决定，探针这一侧只把画面送屏；判读按[直接翻转的测试](../../../display/present/independent-flip/testing.md)与下面的开发板用法。

### 开发板上配合直接翻转的采集

1. 在管理员 pwsh 7 里运行采集脚本，把探针放进桌面会话：`pwsh -NoProfile -File C:\rock5t\gpu\tools\board\dflip-trace.ps1 -ProbePath <ARM64 的 d3d12probe.exe>`。脚本的 `-ProbeArgs` 缺省是 `-dflip`，与本节相同；进程环境要带 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`。
2. 板上那一份脚本不支持 `-ProbeArgs` 时，不传 `-ProbePath`，按[直接翻转的测试](../../../display/present/independent-flip/testing.md)的做法传 `-Seconds 28`，在桌面会话里另起探针 `d3d12probe.exe -dflip`。探针缺省运行 20 秒，落在 28 秒的采集窗口内。
3. 脚本一次录两个会话（wpr 录 dwm 一侧，logman 单开 DxgKrnl），出 `.etl`、合并的 `.csv`、事件挑选与摘要。摘要里 Dwm-Core 与 DxgKrnl 的计数都不为 0 才算采到；`.csv` 拷回电脑后用 `tools\board\dflip-decode.ps1` 解出事件名。
4. 判据：dwm 的用户态驱动日志有 `CheckDirectFlipSupport11_1 … pSupported=TRUE`；停 GPU 设备时的 `disp present counts` 行 `flip_displayable` 增长、`flip_downgraded` 为 0；转变表有 `dwm primary surface -> displayable allocation`；Linkr 截图是深灰底与移动的绿色方块（"探针的画面"第 3 条）。
5. 采集开关与内核一侧的计数打开、关闭的做法见[直接翻转的测试](../../../display/present/independent-flip/testing.md)的"诊断开关与采集"一节。不设开关时 `-dflip` 照样运行，只是没有内核的转变表可看。

## `-cache` 的步骤

`-cache` 与 `-gfx`、`-draw` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同（`D12P-GFX a<序号> test=feature_levels …` 与 `D12P-DEV a<序号> caps …`）；明细行的前缀是 `D12P-CACHE`。整组离屏运行，不建窗口。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备，打印 `D12P-CREATE` 行；建不成时另建一台 `1_0_CORE` 设备查适配器的最高功能等级：最高只到核心级时打 `TEST cache SKIP a<序号> hr=<建设备的返回值> reason=core_level`，否则打同形的一行并写建设备的返回值。
3. 建出设备时查一次能力。`core=1`（适配器最高只到核心级，或给了 `-core`）时打同样一行 `SKIP` 并写 `reason=core_level`，释放设备，不建任何对象。
4. `-cache -second` 且 `%TEMP%` 下的库文件不在时：打印 `D12P-CACHE file path="<路径>" missing reason=no_library`，再打一行 `TEST cache SKIP a<序号> hr=0x80070002 reason=no_library`，不判定、不计数。
5. 第一半（`-cache`，`-second` 不做）：
   - 查 `ID3D12Device1`，用空内容建一个空库（`CreatePipelineLibrary(NULL, 0)`）。
   - 建两份根签名：计算用一张 UAV 描述符表（1.1 版，与 `-compute` 的 `compute_table` 相同）；图形用带输入汇编标志的空根签名（1.2 版，与 `-draw` 的 `draw_tri` 相同）。
   - 建两份管线状态：计算取 `cs_table_typed`（派发 64 组，着色器写 `buf[id.x] = id.x + 1`）；图形取 `gfx_input_vs` 与 `gfx_color_ps`、一个 64×64 `R8G8B8A8_UNORM` 渲染目标与两元素输入布局，描述与 `draw_tri` 逐字段相同。
   - 用 `StorePipeline` 把两份存进库，名字是 `cache_compute` 与 `cache_graphics`；`GetSerializedSize` 取大小，`Serialize` 写进 `%TEMP%` 下的固定文件 `d3d12probe_cache.pso`（上限 16 MiB）。
   - 两份直接建的管线状态各运行一轮，读回字节留作第二半的参考：计算派发 64 组后读回 64 个双字，图形画左上四分之一的四边形后读回整张 64×64。
   - 放完第一半的全部对象，再用 `d12p_gfx_renew_device` 换一台新设备（同一适配器上旧设备的引用没放完时 `D3D12CreateDevice` 会取回旧设备）。
6. 第二半（两种模式都做）：读回该文件；用 `CreatePipelineLibrary(blob, size)` 建库；用同样的名字与同样的描述 `LoadComputePipeline`、`LoadGraphicsPipeline` 取回两份管线状态；各运行一轮：`-cache` 与第一半的参考字节逐字节比对，`-second` 没有同一进程的参考，按确定输出判（计算每个双字等于 `i + 1`，图形按 `draw_tri` 的逐像素期望、每通道容差 1）。打印一行耗时。
7. `cache_lib_stage_mismatch`（`-cache` 运行，`-second` 打 `TEST cache_lib_stage_mismatch SKIP a<序号> reason=second_mode_loads_file_only`）：
   - 查 `ID3D12Device1`，建一个空库；建图形根签名与描述（与 `cache_graphics` 相同）。
   - 带几何段的描述：在上述描述上加几何段 `gfx_geom_gs`（三角输入、原样传出）。直接建出这份管线状态，以名字 `gs` 存进库。
   - 参考：去掉几何段的描述（即 `cache_graphics` 的描述）直接建一份管线状态，画一轮，须满足 `draw_tri` 的逐像素期望。
   - 以名字 `gs`、去掉几何段的描述 `LoadGraphicsPipeline`：两种适配器都收 `E_INVALIDARG` 与 `S_OK`，其它返回码判失败。返回 `E_INVALIDARG`（对象为空）时记为按文档拒绝，打印 `outcome=rejected_as_documented`；返回 `S_OK` 时，取回的管线状态画一轮，读回须满足同一期望，且与参考逐字节相同（`ref=0`），即库里与几何段一起编出的段不得被换用。依据：文档写明返回码"can include E_INVALIDARG if the name doesn't exist, or if the input description doesn't match the data in the library" [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-id3d12pipelinelibrary-loadgraphicspipeline.md:85]。名字表与描述的核对在 D3D12 运行时一侧（[管线库的平台规则](../../cache/pipeline-library/platform.md)）：开发板实测，本驱动的硬件适配器上这一步返回 `0x80070057`，驱动日志在存入之后没有带库引用的建管线调用，即运行时按描述不符拒绝，驱动没有收到这次载入。
   - 以名字 `gs`、原描述再载入一次：不论上一步返回哪一种，都要求 `S_OK`。
   - 每一步一行 `D12P-CACHE a<序号> test=cache_lib_stage_mismatch step=<library|pso_gs|store_gs|pso_direct|draw_direct|load_without_gs|draw_loaded|load_with_gs> hr=0x<8 位> …`，结束时一行 `software=<0|1> load_without_gs=0x<8 位> load_with_gs=0x<8 位> outcome=<compiled_without_gs|rejected_as_documented|fail>`，判定行是 `TEST cache_lib_stage_mismatch PASS|FAIL`。
8. `cache_lib_gts`（`-cache` 运行，`-second` 打 `TEST cache_lib_gts SKIP a<序号> reason=second_mode_loads_file_only`）：
   - 查 `ID3D12Device1`，建一个空库；按 `-gts` 的同名项建五份图形管线状态，名字依次是 `patch_gs`（`gts_patch_gs`，补丁拓扑、几何段输入 3 控制点、没有像素段）、`tess`（`gts_tess_quad`）、`tess_gs`（`gts_tess_gs`）、`so`（`gts_so_vs`）、`gs_so`（`gts_so_gs`）；描述、根签名与流输出声明都取自同名项，带流输出的三份根签名带 `D3D12_ROOT_SIGNATURE_FLAG_ALLOW_STREAM_OUTPUT`。
   - 五份各以库名存进这一个空库，`GetSerializedSize` 取大小后 `Serialize` 到内存；放掉库与五份直接建的管线状态。
   - 在同一台设备上用这份数据建新库，按同名同描述 `LoadGraphicsPipeline` 取回五份；各画一轮，按 `-gts` 同名子测试的期望判（`patch_gs` 判流输出的 36 个双字与填充大小 144，`tess` 判 4096 个像素的渐变，`tess_gs` 判 4096 个像素的补丁号条带，`so` 判 18 个双字与填充大小 72，`gs_so` 判 12 个双字与填充大小 32、16）。
   - 每种形状一行 `D12P-CACHE a<序号> test=cache_lib_gts shape=<名字> store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>`；`store` 是存入的一步，`load` 是 `LoadGraphicsPipeline` 的返回码。五种都通过才 `TEST cache_lib_gts PASS|FAIL`。
9. `cache_lib_vinst`（`-cache` 运行，`-second` 打 `TEST cache_lib_vinst SKIP a<序号> reason=second_mode_loads_file_only`）：
   - 查 `D3D12_FEATURE_D3D12_OPTIONS3` 的 `ViewInstancingTier`；为 0 时四个形状各打一行 `D12P-CACHE a<序号> test=cache_lib_vinst shape=<名字> skip=view_instancing_tier`，再打一行 `TEST cache_lib_vinst SKIP a<序号> reason=view_instancing_tier`，不判定。
   - 查 `ID3D12Device1`，建一个空库；建一张图形根签名（与 `-x12` 同名项的根签名相同，带输入汇编标志的空根签名）。
   - 按 `-x12` 的四个同名项（`vinst_two`、`vinst_mask`、`vinst_gs`、`vinst_samelayer`）建四份带视图实例化的管线状态：子对象流的类型、次序与字段同 `-x12` 建同类管线状态时用的那一份，视图段是两项视图位置与标志（`vinst_mask` 带 `ENABLE_VIEW_INSTANCE_MASKING`），描述与同名项逐字段相同。四份各以库名 `cache_vinst_two`、`cache_vinst_mask`、`cache_vinst_gs`、`cache_vinst_samelayer` 存进这一个空库，序列化到内存后放掉库与四份直接建的管线状态。
   - 在同一台设备上用这份数据建新库，取 `ID3D12PipelineLibrary1`，按同名同流描述 `LoadPipeline` 取回四份。
   - 四份各画一轮（`vinst_mask` 以 `SetViewInstanceMask` 的 0、0x2、0x3 各画一轮，共三张两层目标），两层数组目标清黑，按同名项的视图位置与视口数画 6 个顶点，逐层判左右两半的颜色；判法与期望同 `-x12` 的同名项。
   - 每种形状一行 `D12P-CACHE a<序号> test=cache_lib_vinst shape=<名字> store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>`；`store` 是存入的一步，`load` 是 `LoadPipeline` 的返回码。四种都通过才 `TEST cache_lib_vinst PASS|FAIL`。
10. `cache_cpso_tess_so`（`-cache` 运行，`-second` 打 `TEST cache_cpso_tess_so SKIP a<序号> reason=second_mode_loads_file_only`）：
   - 用 `gts_so_ds`（三角补丁、外壳与域段、域段直接带流输出、没有像素段）的描述与根签名建一份管线状态，`GetCachedBlob` 取缓存数据（记返回码与字节数）。
   - 以同一描述加 `CachedPSO` 建第二份管线状态；画一轮，按 `gts_so_ds` 的期望判（三个域点的 (u,v,w,1) 作为集合等于三个角、填充大小 48）。
   - 一行 `D12P-CACHE a<序号> test=cache_cpso_tess_so blob=0x<8 位> bytes=<n> create=0x<8 位> judged=<n> mismatch=<m>`。三步都 `S_OK`、字节数大于 0、读回符合才 `TEST cache_cpso_tess_so PASS|FAIL`。运行时是否经管线库把这份数据交给驱动不由探针判（[缓存的管线状态的平台规则](../../cache/cached-pso/platform.md) 的推断），上板时由判据记成读数。
11. `cache_lib_mdb`（`-cache` 运行，`-second` 打 `TEST cache_lib_mdb SKIP a<序号> reason=second_mode_loads_file_only`）：
   - 查 `D3D12_FEATURE_D3D12_OPTIONS7` 的 `MeshShaderTier` 与 `D3D12_FEATURE_D3D12_OPTIONS2` 的 `DepthBoundsTestSupported`；前者为 0 时两个网格形状各打一行 `D12P-CACHE a<序号> test=cache_lib_mdb shape=<名字> skip=mesh_tier_0`，后者为 0 时补空片元段打一行 `skip=depth_bounds_unsupported`。
   - 查 `ID3D12Device1`，建一个空库；建一张空根签名（网格与补空片元段都用它）。
   - 存三份形状：`ms_tri`（网格 `mesh_tri_ms` 加像素 `mesh_color_ps`）、`as_ms`（放大 `mesh_payload_as`、网格 `mesh_payload_ms`、像素 `mesh_color_ps`）与 `dbt_occlusion`（顶点 `dbt_depth_vs`、没有像素段与渲染目标、深度范围打开、`D32_FLOAT` 深度）。网格的两份用自建的流描述（子对象的集合同 `d12p_mesh_pso_create`，次序按子对象类型从小到大；带网格段的管线状态在 `-mesh` 的次序下也建得成，但载入时被运行时拒收），补空片元段的流与 `d12p_dbt_pso` 对同一组参数的字段完全相同。三份各以库名存入，序列化到内存后放掉库与直接建的管线状态。
   - 在同一台设备上用这份数据建新库，取 `ID3D12PipelineLibrary1`，按同名同流描述 `LoadPipeline` 取回。带放大或网格段的两份在本机的运行时上返回 `E_INVALIDARG`（`0x80070057`，见[缓存的管线状态的测试](../../cache/cached-pso/testing.md)的"带网格段的管线状态的运行时限制"），各打一行 `D12P-CACHE a<序号> test=cache_lib_mdb shape=<名字> skip=runtime_refuses_mesh_psos load=0x80070057`，不判失败；换到支持这两段的运行时上正常判定。
   - 补空片元段画一轮：清深度、直接建的 prep 管线状态画一遍、深度范围 `[0.25, 0.75]` 内再画一遍并数遮挡采样，期望 512（与 `-dbt` 的 `dbt_occlusion` 相同）。
   - 每种形状一行 `D12P-CACHE a<序号> test=cache_lib_mdb shape=<名字> store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>`（被运行时拒收的两份只有上面那行 `skip`）；另一行 `D12P-CACHE a<序号> test=cache_lib_mdb stage=occlusion samples=<n> expected=512 …`。能判的形状都通过才 `TEST cache_lib_mdb PASS|FAIL`。
12. `cache_cpso_vmesh`（`-cache` 运行，`-second` 打 `TEST cache_cpso_vmesh SKIP a<序号> reason=second_mode_loads_file_only`）：
   - 查 `MeshShaderTier` 与 `ViewInstancingTier`，任一为 0 时整项 `SKIP` 并写 `reason=mesh_tier_0` 或 `reason=view_instancing_tier`。
   - 用 `vi_mesh` 的流描述（网格 `mesh_vi_ms`、像素 `mesh_color_ps`、两个视图位置 (0,0) 与 (0,1)）建一份管线状态，`GetCachedBlob` 取缓存数据；再以同一份流加 `CACHED_PSO` 建第二份，画一轮按 `vi_mesh` 的期望判（第 0 层红、第 1 层蓝，方块 x[8,56) y[8,56)）。
   - 带网格段的这份加 `CACHED_PSO` 在本机的运行时上返回 `E_INVALIDARG`；这一种记 `SKIP a<序号> reason=runtime_refuses_cached_mesh_psos`，不判失败（同一份带视图实例化的图形流加 `CACHED_PSO` 建得成，见[缓存的管线状态的测试](../../cache/cached-pso/testing.md)）。
   - 一行 `D12P-CACHE a<序号> test=cache_cpso_vmesh blob=0x<8 位> bytes=<n> create=0x<8 位> judged=<n> mismatch=<m>`。三步都 `S_OK`、字节数大于 0、读回符合才 `TEST cache_cpso_vmesh PASS|FAIL`。运行时是否经管线库把这份数据交给驱动不由探针判，上板时由判据记成读数。
13. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-CACHE`。行格式：
  - 文件行：`file path="<路径>" mode=<store+load|second>`；文件不在时为 `file path="<路径>" missing reason=no_library`。
  - 项行：`D12P-CACHE <项> PASS<尾>` 或 `D12P-CACHE <项> FAIL hr=0x<8 位><尾>`。共 11 项：`library-create`、`pso-compute`、`pso-graphics`、`store-compute`、`store-graphics`、`serialize`、`library-load`、`load-compute`、`load-graphics`、`dispatch-readback`、`draw-readback`。尾字段按项给：`us=<微秒>`（建管线、取回、建库）、`bytes=<字节>`（序列化与载入的文件大小）、`diff=<不符的双字数> ref=<不符的字节数|->`（计算读回）、`judged=<判过的像素数> mismatch=<不符的像素数> ref=<不符的字节数|->`（图形读回）。
  - 耗时行：`D12P-CACHE timing direct_compute_us=<微秒> direct_graphics_us=<微秒> library_us=<微秒> load_compute_us=<微秒> load_graphics_us=<微秒>`。`direct_us` 是直接建两份管线状态的耗时，`load` 是建库与两份取回的耗时。
  - 多段条目行：`D12P-CACHE a<序号> test=cache_lib_gts shape=<名字> store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>`，每种形状一行；`D12P-CACHE a<序号> test=cache_lib_vinst shape=<名字> store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>`，每种形状一行；`D12P-CACHE a<序号> test=cache_lib_mdb shape=<名字> store=0x<8 位> load=0x<8 位> judged=<n> mismatch=<m>`，能判的形状各一行；`cache_cpso_tess_so` 一行 `D12P-CACHE a<序号> test=cache_cpso_tess_so blob=0x<8 位> bytes=<n> create=0x<8 位> judged=<n> mismatch=<m>`；`cache_cpso_vmesh` 一行同形。
  - 做不了的一项：`TEST <项> SKIP a<序号> hr=0x<8 位> reason=<原因>`，原因取 `no_library`、`no_pso`、`no_shader`、`no_file`、`no_device`、`no_rs`、`view_instancing_tier`、`mesh_tier_0`、`runtime_refuses_cached_mesh_psos`；不判定、不计数。`cache_lib_gts`、`cache_lib_vinst`、`cache_lib_mdb`、`cache_cpso_tess_so` 与 `cache_cpso_vmesh` 在 `-second` 时各写一行 `reason=second_mode_loads_file_only`；`cache_lib_vinst` 在 `ViewInstancingTier` 为 0 时另有四个形状各一行 `skip=view_instancing_tier`；`cache_lib_mdb` 在网格或深度范围不支持时另有形状各一行 `skip=mesh_tier_0`、`skip=depth_bounds_unsupported`，带网格段的形状被运行时拒收时各有 `skip=runtime_refuses_mesh_psos`。
- 判定：`-cache` 判 11 项 `D12P-CACHE`、`cache_lib_stage_mismatch`、`cache_lib_gts`、`cache_lib_vinst`、`cache_lib_mdb` 与 `cache_cpso_tess_so` 六项，都 `PASS`；`dispatch-readback` 的 `diff=0` 并另要求 `ref=0`，`draw-readback` 的 `judged` 大于 0、`mismatch=0` 并另要求 `ref=0`；`cache_lib_gts` 的五种形状、`cache_lib_vinst` 的四种形状与 `cache_lib_mdb` 能判的形状各 `judged` 大于 0、`mismatch=0`（`cache_lib_mdb` 的补空片元段另要求 `samples=512`），`cache_cpso_tess_so` 的三个返回码都 `0`、`bytes` 大于 0、`judged` 大于 0、`mismatch=0`；`cache_cpso_vmesh` 在本机的运行时上记 `SKIP`。`FAIL` 直接计入 `RESULT` 的 `fail`，每项 `PASS` 计入 `pass`，因此一个目标适配器上全部通过时是 `RESULT pass=16 fail=0 exit=0`，多个适配器按 16 的倍数累计。
- `-cache -second` 只判 5 项（`library-load`、`load-compute`、`load-graphics`、`dispatch-readback`、`draw-readback`），全部 `PASS` 时一个适配器的末行是 `RESULT pass=5 fail=0 exit=0 skip=6`；两个读回项的 `ref` 写 `-`，不比对参考字节；`cache_lib_stage_mismatch`、`cache_lib_gts`、`cache_lib_vinst`、`cache_lib_mdb`、`cache_cpso_tess_so` 与 `cache_cpso_vmesh` 各写一行 `SKIP`，不判定。
- 库无法创建、库文件写不出或读不回时，后面的项打 `SKIP` 并写失败的一步；`CreatePipelineLibrary` 与 `Load*Pipeline` 失败时打印 `hr` 与该项 `FAIL`，不崩溃。
- WARP 的库格式由运行时自己实现：本组在 WARP 上只核对流程与读回，不断言驱动的库字节。

## `-share` 的步骤

`-share` 与 `-present`、`-cache` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同；明细行的前缀是 `D12P-SHARE`。整组不开窗口、不画任何东西：只有拷贝、读回与等待。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备（`D12P-CREATE` 行）。适配器最高只到核心级或给了 `-core` 时各子测试打一行 `SKIP` 与 `reason=core_level`（不带 `-d3d11` 时十二项，带 `-d3d11` 时十八项；带 `-rtpriv` 时各多一项），不建任何共享对象。
3. 依次运行十二项子测试。跨进程的十项（`share_heap`、`share_buffer`、`share_tex_rt`、`share_tex_uav`、`share_tex_mips`、`share_tex_fmt`、`share_tex_ds`、`share_tex_1d`、`share_tex_3d`、`share_tex_msaa`）按同一条链运行：父进程建带 `SHARED` 标志的对象（默认堆），把图样写进上传堆缓冲、经 `CopyBufferRegion` 或 `CopyTextureRegion` 拷进共享对象并等队列完成（栅栏与事件，上限 5 秒），`CreateSharedHandle` 取可继承的 NT 句柄（`SECURITY_ATTRIBUTES.bInheritHandle` 为 `TRUE`，`GENERIC_ALL`），起一个子进程，等它退出（限时 `-t`，缺省 60000 ms；超时终止子进程、本项 `FAIL` 写 `step=child_timeout`）之后才关句柄、释放对象。子进程是探针自己（内部参数 `-sharechild <子测试名> <句柄> <LUID 高:低> <图样种子>`）：按 LUID 找同一适配器、自建 `11_0` 设备与直接队列，`OpenSharedHandle` 打开（`share_heap` 按 `ID3D12Heap`，其余按 `ID3D12Resource`，形状由 `GetDesc` 得出），拷进回读堆逐字节比对，只打一行关键行 `D12P-SHARECHILD <名> PASS|FAIL step=<步> hr=…` 后按结果退出（0 = 过）；父进程把子进程的输出逐行 `    child: ` 前缀转印，再把关键行折进自己的 `TEST` 行。子进程的标准输出与标准错误接同一条匿名管道，父进程起子进程之后另起一个读线程把管道内容一直读进按需增长的内存缓冲（上限 4 MiB），子进程不会因管道缓冲（约 4 KiB）写满而阻塞；`-sharefence` 用同一套起法与收割。图样只与字节序号和种子有关：第 i 个字节取 `(i * 13 + 7 + 种子 * 29) & 0xff`，按 `GetCopyableFootprints` 的行有效字节填与比，行距里的填充不比；`R16G16B16A16_FLOAT` 也是逐字节比——写进与读出的都是原始字节，逐字节相等即按位相等。
   - `share_caps`：查 `D3D12_FEATURE_D3D12_OPTIONS` 的 `CrossNodeSharingTier` 与 `CrossAdapterRowMajorTextureSupported`、`D3D12_FEATURE_D3D12_OPTIONS4` 的 `SharedResourceCompatibilityTier`。三项只打印、不判取值；两次查询都成功为 `PASS`，查询失败时不写对应字段。
   - `share_heap`：`CreateHeap`（`DEFAULT`、`SHARED`、`ALLOW_ONLY_BUFFERS`、64 KiB×4），在偏移 0 与 65536 各放一个 64 KiB 缓冲，各写一份图样（种子 1 与 2）；对堆取句柄；子进程打开堆后在同样偏移放同样描述的缓冲，拷进两块回读堆比对。
   - `share_buffer`：提交缓冲 65536 字节（堆标志 `SHARED`，种子 3），写图样后取句柄。
   - `share_tex_rt`：提交纹理 256×256 `B8G8R8A8_UNORM`、`ALLOW_RENDER_TARGET`（本驱动预计按 AFBC 建；种子 4）。
   - `share_tex_uav`：提交纹理 256×256 `R8G8B8A8_UNORM`、`ALLOW_UNORDERED_ACCESS`（预计 u-interleaved；种子 5）。
   - `share_tex_mips`：提交纹理 256×256 `R8G8B8A8_UNORM`、7 级 mip，每级的图样在种子上加子资源号（种子 6），逐级 `CopyTextureRegion` 写入与读出。
   - `share_tex_fmt`：64×64 的 `R10G10B10A2_UNORM`、`R16G16B16A16_FLOAT` 与 `R8_UNORM`（跨 API 格式集合 TIER_1 的 `R8_TYPELESS` 族）各一张，各取一个句柄、各起一次子进程；三例都过才 `PASS`，原因写第一例的失败。
   - `share_tex_ds`：提交纹理 64×64 的 `D32_FLOAT`、`D16_UNORM`、`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT`、`ALLOW_DEPTH_STENCIL`（堆标志 `SHARED`），各一例、各起一次子进程，四例都过才 `PASS`，原因写第一例的失败。父进程建一个 `DSV` 堆与 `DSV`，`COMMON → DEPTH_WRITE` 之后 `ClearDepthStencilView`（深度 0.5；带模板的两例另清模板 3），再转回 `COMMON`、等队列完成、取句柄。两种适配器都期望打开成功：本驱动按同一组建图参数重建（见 [D3D12 共享资源的设计](../../sharing/shared-resources/design.md)），WARP 本来就打开。子进程按 `GetCopyableFootprints` 取各平面的足迹（子资源号即平面号：`D32_FLOAT` 与 `D16_UNORM` 一个，`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT` 深度与模板两个），逐平面 `CopyTextureRegion` 拷进回读堆，按足迹格式定每像素的字节数与比法逐像素比对：32 位浮点深度按位比（0.5 是 `0x3F000000`）；24 位深度只比低 24 位的两种取近（`0x7FFFFF`、`0x800000`，0.5 × 0xFFFFFF = 8388607.5）；16 位深度比两种取近（`0x7FFF`、`0x8000`，0.5 × 0xFFFF = 32767.5）；8 位模板逐字节比 3。足迹格式不在表内时记 `step=format` 并打出格式号。子进程再在自己的设备上建 `DSV`、`COMMON → DEPTH_WRITE`、`ClearDepthStencilView` 清成深度 0.25、模板 5（不带模板的格式只清深度）、转回 `COMMON`、等队列完成（反向写）；父进程等它退出之后用自己的设备读回，按 0.25 的编码与 5 比对。种子不用。子进程对打开被拒仍核自己的两个条件（只收 `E_OUTOFMEMORY` 且设备不移除），父进程再核结果是期望的那一种，不符时 `FAIL step=outcome`；反向写的读回不符时 `FAIL step=readback`。
   - `share_tex_1d`：提交纹理 256×1×1 `R8G8B8A8_UNORM`（堆标志 `SHARED`），父进程整张写一份图样（种子 7），取句柄；子进程打开后逐字节读回比对。
   - `share_tex_3d`：提交纹理 32×32×4 `R8G8B8A8_UNORM`（堆标志 `SHARED`），父进程整卷写一份图样（种子 8），取句柄；子进程打开后逐字节读回比对。子资源数按 mip 级数算：三维纹理的深度在子资源内部，不另分子资源（与驱动的子资源计数同一口径）。
   - `share_tex_msaa`：提交纹理 64×64、4 采样 `R8G8B8A8_UNORM`、`ALLOW_RENDER_TARGET`（堆标志 `SHARED`），父进程建 `RTV` 堆与 `RTV`，`COMMON → RENDER_TARGET` 之后 `ClearRenderTargetView` 清成 64/128/192/255，取句柄；子进程打开后先核对维度、采样数与格式，再 `ResolveSubresource` 成 1 采样后读回首像素比对（解算前 `COMMON → RESOLVE_SOURCE`）。
   - `share_cross_adapter`：只记录、不判，四步各打一行 `hr`，本项恒 `PASS`、计入 `pass`：`CreateHeap`（`SHARED | SHARED_CROSS_ADAPTER`，即跨适配器要求的 `ALLOW_ALL_BUFFERS_AND_TEXTURES`）在 `DEFAULT` 与 `CUSTOM` L0 `NOT_AVAILABLE` 两种堆属性下各建一次；`DEFAULT` 建出时在其偏移 0 放一个带 `ALLOW_CROSS_ADAPTER` 的 64 KiB 缓冲；再提交一张 64×64 `R8G8B8A8_UNORM`、`ALLOW_CROSS_ADAPTER`、行主序的纹理（堆标志 `SHARED | SHARED_CROSS_ADAPTER`）。
   - `share_rtpriv_tex64`（仅带 `-rtpriv`，排在十二项之后）：提交纹理 64×64 `R8G8B8A8_UNORM`、不带资源标志、堆标志 `SHARED`、布局 `UNKNOWN`（与 mesa 样本库 `pan_wddm_rt_priv_samples.h` 的 `tex_plain64` 同一建法，补上缓冲类以外的纹理类样本）；取句柄（打 `D12P-RTPRIV` 行）之后释放，不写内容、不起子进程。
   - 带 `-rtpriv` 时：第一次建出设备之后打一行 `D12P-RTPRIV-RUNTIME`（本进程装载的 `D3D12Core.dll`：`GetModuleHandleW` 与 `GetModuleFileNameW` 取路径，读已映射模块的版本资源）；父进程每取到一个 NT 句柄（各子测试、各例都算，含 `share_tex_ds`、`share_tex_msaa` 与各纹理例），在同一 LUID 的适配器上经 D3DKMT 读回运行时私有数据与资源级私有数据，打一行 `D12P-RTPRIV`。读回失败只写返回码，不影响任何判定。
4. 带 `-d3d11` 时在十二项（带 `-rtpriv` 时十三项）之后依次运行六项互开的子测试（不带时跳过这一步，`RESULT pass=12`，带 `-rtpriv` 时 `pass=13`；带时 `pass=18`，带 `-rtpriv` 时 `pass=19`）。D3D11 一侧经 `LoadLibraryA("d3d11.dll")` 取 `D3D11CreateDevice`（不加链接库），在 D3D12 设备的同一块适配器上建设备（先 `11_1` 再 `11_0`）并 `QueryInterface` 到 `ID3D11Device1`，每项各建一副设备与立即上下文、用完即拆；全部在本进程内完成，不起子进程。每项一行 `TEST`，失败的原因取四步之一：`step=create|handle|open|compare`（compare 步带不符的字节数与首个坏像素坐标）。D3D11 建的纹理带 `MISC_SHARED | MISC_SHARED_NTHANDLE`，经 `IDXGIResource1::CreateSharedHandle` 出可继承的 NT 句柄；D3D12 打开用 `OpenSharedHandle`；D3D11 一侧写完或拷完 `Flush` 后用 `D3D11_QUERY_EVENT` 等完（上限 5 秒），D3D12 一侧用栅栏等完；不用键控互斥。
   - `share11_to_12_rt`：D3D11 建 256×256 `B8G8R8A8_UNORM`（`BIND_RENDER_TARGET | BIND_SHADER_RESOURCE`），整张 `UpdateSubresource` 写四象限图样（象限 0=左上、1=右上、2=左下、3=右下，象限的 4 个字节取 `-share` 的同一图样函数，种子 0x41）；D3D12 打开后拷进回读堆逐像素比对。
   - `share11_to_12_mips`：D3D11 建 64×64 `R8G8B8A8_UNORM` 7 级 mip（`RT | SRV`），按 D3D12 的足迹表逐级 `UpdateSubresource` 写 `-share` 的图样（种子 0x42 加子资源号）；D3D12 打开后用跨进程子测试的读回比对。D3D11 设备不报 `ExtendedResourceSharing`（`CheckFeatureSupport` 的 `D3D11_OPTIONS`）时打 `SKIP` 与 `reason=no_ext_resource_sharing`，不判。
   - `share11_to_12_nv12`：D3D11 建 256×256 `NV12`（`BIND_SHADER_RESOURCE`），两个平面写 `-share` 的图样（`UpdateSubresource` 的两个平面连续：Y 之后紧跟 UV，行距同 256；色度平面的图样在种子上加 1，种子 0x43）；D3D12 打开后按两个平面读回比对。D3D11 设备不报 NV12 可共享（`CheckFeatureSupport` 的 `FORMAT_SUPPORT2` 含 `SHAREABLE` 位）时打 `SKIP` 与 `reason=nv12_not_shareable`，不判。
   - `share12_to_11_rt`、`share12_to_11_uav` 与 `share12_to_11_mips`：D3D12 建与 `-share` 的 `share_tex_rt`、`share_tex_uav`、`share_tex_mips` 同描述的三张提交纹理（堆标志 `SHARED`，种子同 4、5、6），写图样、等队列完成、取句柄；D3D11 按句柄 `OpenSharedResource1` 打开，整资源拷进暂存纹理（同形状、`USAGE_STAGING`、CPU 读），`Flush` 后经事件查询等完、逐级映射比对（行有效字节取 D3D12 足迹表的行大小）。`uav` 与 `mips` 两项先做一次环境门：建一张 4×4 同形状（格式与资源标志同、级数取 `min(级数, 3)`）的共享纹理试开一次，运行时拒开（电脑 WARP 实测：D3D11 的打开路径只重建 `ALLOW_RENDER_TARGET` 与单级 mip 的标准组合，UAV 绑定与多级 mip 的 D3D12 纹理一律回 `E_INVALIDARG`；D3D11 与 D3D11 之间经 NT 句柄打开同一组合不受此限）时打一行试开的 `hr` 与 `SKIP`、`reason=cross_api_open`，不判；门放行后真例正常判 `PASS` 或 `FAIL`。
   - 六项在取不到 D3D11 一侧（`d3d11.dll`、设备或 `ID3D11Device1`）时各自打 `SKIP` 与 `reason=no_d3d11`（带到哪一步），不判。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-SHARE`。行格式：
  - 能力行：`a<序号> test=share_caps opts_hr=0x<8 位> cross_node=<层级> row_major=<0|1> opts4_hr=0x<8 位> compat_tier=<档>`。对应的查询失败时 `cross_node` 与 `row_major`、或 `compat_tier` 不写。
  - 子进程行：`a<序号> child name=<子测试名> pid=<进程号> exit=0x<退出码> timeout=<0|1> watchdog=<毫秒> ms`；子进程的输出超过 4 MiB、其余字节被丢弃时行末另有 ` output_dropped=1`。
  - 子进程的输出逐行 `    child: <行>`；子进程建出设备之后有一行 `    child: D12P loader core=<D3D12Core.dll 的全路径> sdk=<…>`；关键行是 `D12P-SHARECHILD <名> PASS step=all hr=0x0` 或 `D12P-SHARECHILD <名> FAIL step=<步> hr=0x<8 位> diff=<不符字节数>`，步骤取 `adapter`、`device`、`queue`、`open`、`place`、`readback`、`run`、`map`、`compare`。
  - `share_heap`：`a<序号> test=share_heap heap_hr=0x<8 位> place_hr=0x<8 位>,0x<8 位> up_hr=0x<8 位> close_hr=0x<8 位> wait=<等待结果> handle_hr=0x<8 位>`。
  - `share_buffer`：`a<序号> test=share_buffer bytes=65536 create_hr=0x<8 位> up_hr=0x<8 位> close_hr=0x<8 位> wait=<等待结果> handle_hr=0x<8 位>`。
  - 纹理各例：`a<序号> test=<子测试名> item=<rt|uav|mips|r10g10b10a2|r16g16b16a16|r8> <宽>x<高> mips=<级数> fmt=<DXGI 格式名> flags=0x<资源标志> bytes=<上传字节数> create_hr=0x<8 位> up_hr=0x<8 位> close_hr=0x<8 位> wait=<等待结果> handle_hr=0x<8 位>`。
  - `share_tex_ds` 各例：`a<序号> test=share_tex_ds item=<d32|d16|d24s8|d32s8> 64x64 fmt=<DXGI 格式名> depth=0.5 stencil=<0|3> create_hr=0x<8 位> dsv_heap_hr=0x<8 位> close_hr=0x<8 位> wait=<等待结果> handle_hr=0x<8 位>`；子进程在关键行之前打两行：`D12P-SHARECHILD-DS outcome=opened fmt=<格式名> planes=<1|2> row_pitch=<平面 0 足迹行距>,<平面 1 足迹行距> fp_fmt=<平面 0 足迹格式号>,<平面 1 足迹格式号> depth0=0x<首像素的深度字> stencil0=<首像素的模板字节> bad=<不符像素数>` 与反向写之后的 `D12P-SHARECHILD-DS write fmt=<格式名> depth=0.25 stencil=<0|5> close_hr=0x<8 位> wait=<等待结果>`；打开被拒时只有一行 `D12P-SHARECHILD-DS outcome=rejected open_hr=0x<8 位> removed=0x<8 位>`。父进程在子进程退出之后另打一行 `D12P-SHARE a<序号> test=share_tex_ds item=<例名> readback depth0=0x<首像素的深度字> stencil0=<首像素的模板字节> bad=<不符像素数>`。关键行末尾另带 `outcome=<rejected|opened|none>`，`diff` 是不符像素数；步骤另有 `format`（纹理格式或足迹格式不在表内）、`write`（反向写）与 `device_removed`（打开被拒之后设备被移除）。
  - `share_rtpriv_tex64`：`a<序号> test=share_rtpriv_tex64 item=tex64 64x64 fmt=<DXGI 格式名> flags=0x0 create_hr=0x<8 位> handle_hr=0x<8 位>`。
  - 运行时行（不带前缀，只打一次）：`D12P-RTPRIV-RUNTIME arch=<arm64|x64|x86> sdk=<Agility SDK 版本，系统运行时为 0> path="<D3D12Core.dll 的全路径>" ver=<a.b.c.d> ms=0x<8 位> ls=0x<8 位>`；读不到时 `ver=unknown step=<失败的函数> error=<GetLastError>`。
  - 取样行（不带前缀）：`D12P-RTPRIV test=<子测试名> item=<例名> query_nt=0x<NTSTATUS> open_nt=0x<NTSTATUS> rt_bytes=<运行时私有数据字节数> dwords=<逐双字十六进制> res_bytes=<资源级私有数据字节数> res_dwords=<逐双字十六进制>`；D3D12 自建的对象 `rt_bytes=280`。样本进 mesa 样本库的做法见该头文件的文件头。
  - `share_cross_adapter` 的四行：`a<序号> test=share_cross_adapter item=<heap_default|heap_custom|buffer|texture> … hr=0x<8 位>`，中段按项写堆类型、标志、字节数、格式或布局。
  - `share_tex_1d` 与 `share_tex_3d`：`a<序号> test=<子测试名> item=<1d|3d> <宽>x<高>x<深> mips=<级数> fmt=<DXGI 格式名> flags=0x<资源标志> subs=<子资源数> bytes=<上传字节数> create_hr=0x<8 位> up_hr=0x<8 位> close_hr=0x<8 位> wait=<等待结果> handle_hr=0x<8 位>`。
  - `share_tex_msaa`：`a<序号> test=share_tex_msaa item=msaa 64x64 samples=4 fmt=<DXGI 格式名> clear=64,128,192,255 create_hr=0x<8 位> rtv_heap_hr=0x<8 位> close_hr=0x<8 位> wait=<等待结果> handle_hr=0x<8 位>`；子进程在关键行之前打一行 `D12P-SHARECHILD-MSAA outcome=opened dimension=<维度> samples=<采样数> fmt=<格式名> <宽>x<高> px=<首像素四字节> bad=<不符像素数>`。

  - `share11_to_12_rt`：`a<序号> test=share11_to_12_rt d3d11_fl=0x<功能等级> fmt=<格式名> size=256x256 seed=<种子> create_hr=0x<8 位> wait11_status=0x<8 位> wait11_ms=<毫秒> handle_hr=0x<8 位> q12_hr=0x<8 位> open_hr=0x<8 位> read_step=<open|compare> diff=<不符像素数> first=<x>,<y>`。`d3d11_fl` 是 D3D11 设备实建的功能等级；`wait11_status` 是 `D3D11_QUERY_EVENT` 轮询的最终状态（`S_OK` 为完成、`S_FALSE` 为超时）；`read_step` 是 D3D12 读回走到的步，比对完成也写 `compare`。
  - `share11_to_12_mips`：`a<序号> test=share11_to_12_mips d3d11_fl=0x<功能等级> fmt=<格式名> size=64x64 mips=7 seed=<种子> ers=<0|1> opts_hr=0x<8 位> create_hr=0x<8 位> wait11_status=0x<8 位> wait11_ms=<毫秒> handle_hr=0x<8 位> q12_hr=0x<8 位> open_hr=0x<8 位> read_step=<读回的步> read_hr=0x<8 位> diff=<不符字节数>`。
  - `share11_to_12_nv12`：`a<序号> test=share11_to_12_nv12 d3d11_fl=0x<功能等级> size=256x256 seed=<种子> fs2_hr=0x<8 位> shareable=<0|1> create_hr=0x<8 位> wait11_status=0x<8 位> wait11_ms=<毫秒> handle_hr=0x<8 位> q12_hr=0x<8 位> open_hr=0x<8 位> read_step=<open|compare> diff=<不符字节数>`。
  - `share12_to_11_*` 三项：`a<序号> test=<子测试名> item=<rt|uav|mips> d3d11_fl=0x<功能等级> fmt=<格式名> size=<宽>x<高> mips=<级数> flags=0x<资源标志> seed=<种子> bytes=<上传字节数> create_hr=0x<8 位> up_hr=0x<8 位> close_hr=0x<8 位> run_wait=<等待结果> handle_hr=0x<8 位> open11_hr=0x<8 位> stage_hr=0x<8 位> map_hr=0x<8 位> wait11_status=0x<8 位> wait11_ms=<毫秒> diff=<不符字节数> first=<x>,<y>`。环境门拒开时明细行换成 `a<序号> test=<子测试名> item=<uav|mips> d3d11_fl=0x<功能等级> open_probe_hr=0x<8 位>`。
  - 父进程的失败原因：`step=<heap|place|upload|create|footprint|run> hr=0x<8 位>`；子进程的失败折进 `TEST` 行时写成 `child step=<步> hr=…`；子进程无法启动 `step=spawn hr=0x<8 位>`；限时未退 `step=child_timeout watchdog=<毫秒> ms`；退出码非 0 又没有关键行 `step=child_exit code=0x<8 位>`。
- 电脑上 WARP 实测（26100，`-share -warp`）：`share_caps` 打 `cross_node=0 row_major=1 compat_tier=2`；十个跨进程子测试全过，`share_tex_ds` 四例的子进程明细为 `outcome=opened fmt=D32_FLOAT planes=1 row_pitch=256,0 fp_fmt=40,0 depth0=0x3f000000 stencil0=0 bad=0`、`fmt=D16_UNORM planes=1 row_pitch=256,0 fp_fmt=55,0 depth0=0x00008000 stencil0=0 bad=0`、`fmt=D24_UNORM_S8_UINT planes=2 row_pitch=512,512 fp_fmt=39,60 depth0=0x00800000 stencil0=3 bad=0` 与 `fmt=D32_FLOAT_S8X24_UINT planes=2 row_pitch=512,512 fp_fmt=39,60 depth0=0x3f000000 stencil0=3 bad=0`，反向写的四行都是 `write depth=0.25 stencil=<0|5> close_hr=0x00000000 wait=0`，父进程的四行读回是 `depth0=0x3e800000 stencil0=0 bad=0`、`depth0=0x00004000 stencil0=0 bad=0`、`depth0=0x00400000 stencil0=5 bad=0` 与 `depth0=0x3e800000 stencil0=5 bad=0`，末行 `RESULT pass=12 fail=0 exit=0`；`share_tex_1d` 与 `share_tex_3d` 的子进程各一行 `PASS step=all`（三维的父进程行是 `item=3d 32x32x4 mips=1 … subs=1 bytes=32640`），`share_tex_msaa` 的子进程行是 `D12P-SHARECHILD-MSAA outcome=opened dimension=3 samples=4 fmt=R8G8B8A8_UNORM 64x64 px=64,128,192,255 bad=0`；前两个格式的深度字与模板字节和加两例之前相同（`depth0=0x3f000000`、`depth0=0x00800000 stencil0=3`）。`share_cross_adapter` 的前三步 `hr=0x00000000`、行主序纹理一步 `hr=0x80070057`（WARP 拒绝行主序的跨适配器提交纹理；只记录）。开发板的取值在开发板上按同样的行读数。
- 电脑上 WARP 实测（26100，`-share -d3d11 -warp`，D3D11 与 D3D12 两台设备都是 WARP）：`share11_to_12_rt`、`share11_to_12_mips`、`share11_to_12_nv12` 与 `share12_to_11_rt` 全过（D3D11 设备实建功能等级 `0xb100`，NV12 报可共享，`ExtendedResourceSharing` 为 1）；`share12_to_11_uav` 与 `share12_to_11_mips` 的环境门试开 `open_probe_hr=0x80070057`，两项打 `SKIP` 与 `reason=cross_api_open`；末行 `RESULT pass=16 fail=0 exit=0`（含 `share_tex_ds`、`share_tex_1d`、`share_tex_3d` 与 `share_tex_msaa`）。开发板的取值在开发板上读数：三项 11→12 与 `share12_to_11_rt` 的打开与读回落到本驱动，`share12_to_11_uav` 与 `_mips` 的环境门若放行，真例的打开会落到本驱动的 `OpenResource`。

## `-sharefence` 的步骤

`-sharefence` 与 `-present`、`-cache`、`-share` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同；明细行的前缀是 `D12P-SHAREFENCE`。整组不开窗口、不画任何东西：只有拷贝、读回与等待。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备（`D12P-CREATE` 行）。适配器最高只到核心级或给了 `-core` 时四项各打一行 `SKIP` 与 `reason=core_level`，不建任何栅栏。
3. 依次运行四项子测试：
   - `fence_child`：两轮各一遍（明细行 `item=cpu` 与 `item=queue`），每轮按同一条链运行。父进程建共享栅栏（初值 0、`D3D12_FENCE_FLAG_SHARED`）与共享提交缓冲（65536 字节，与 `-share` 的 `share_buffer` 同一建法），对两者 `CreateSharedHandle` 取可继承的 NT 句柄（`SECURITY_ATTRIBUTES.bInheritHandle` 为 `TRUE`，`GENERIC_ALL`），再建一个可继承的自动复位事件（"栅栏已打开"），起一个子进程，先等这个事件或子进程退出（上限为看门狗的剩余时间；子进程先退出或看门狗用尽时判 `FAIL step=ready`），收到事件之后才发 1：cpu 轮经 CPU 侧的 `ID3D12Fence::Signal`，queue 轮经 `ID3D12CommandQueue::Signal`。子进程是探针自己（内部参数 `-sharefencechild <子测试名> <栅栏句柄> <缓冲句柄> <已打开事件句柄> <LUID 高:低> <图样种子>`；句柄随 `CreateProcess` 的继承表交给子进程，数值相同，继承表只放管道写端、这两个句柄与事件）：按 LUID 找同一适配器、自建 `11_0` 设备与直接队列，`OpenSharedHandle` 打开栅栏之后置"已打开"事件，再打开缓冲，建上传堆缓冲写入图样，置好 `SetEventOnCompletion(2)` 之后在队列上 `Wait(1)`、录一条把图样写进共享缓冲的拷贝、`Signal(2)`，等完成事件（上限 5 秒）后打一行关键行退出。父进程等栅栏到 2（`SetEventOnCompletion` 与事件，上限 5 秒，从收到"已打开"之后算，打印等待的毫秒数），把共享缓冲拷进回读堆、按子进程的种子逐字节比对，之后才收割子进程（限时 `-t`，缺省 60000 ms；超时终止子进程、本项 `FAIL` 写 `step=child_timeout`）、关句柄、释放对象。两轮都过才 `PASS`，原因写第一轮的失败。图样与 `-share` 同一口径：第 i 个字节取 `(i * 13 + 7 + 种子 * 29) & 0xff`，按整段连续字节填与比；两轮的种子是 0x71 与 0x72。子进程的输出由 `-share` 的同一个读线程从起子进程起一直读走，父进程等事件、等栅栏与读回期间子进程照样能写；子进程被看门狗终止时，已写出的输出照样转印。自测参数 `-childdelay <毫秒>` 与 `-childnoise <字节数>` 只给本组：子进程建好设备之后、打开栅栏之前先等这么久，或往标准错误写这么多字节的填充行（`childnoise <行号> ....`）。
   - `fence_11_to_12`：D3D11 建共享栅栏（`ID3D11Device5::CreateFence`、`D3D11_FENCE_FLAG_SHARED`），`ID3D11Fence::CreateSharedHandle` 取 NT 句柄，D3D12 的 `OpenSharedHandle` 按 `ID3D12Fence` 打开。D3D12 队列上的次序是 `Wait(1)` → 一条把图样写进回读堆的拷贝（判的作业）→ 对一张本进程的非共享完成栅栏 `Signal(1)`；完成栅栏先置好 `SetEventOnCompletion`。D3D11 发 1（`ID3D11DeviceContext4::Signal` 加 `Flush`）之前等 300 毫秒：完成事件不得已置位、完成栅栏的值须仍为 0（判等待之后的作业，判法照 OpenCL 互操作测试的 `extsema` 第四遍）；发 1 之后完成事件须在 5 秒内置位，共享栅栏与完成栅栏的值都须到 1，回读与图样逐字节相等。D3D11 一侧在本进程内建设备：`LoadLibraryA("d3d11.dll")` 取 `D3D11CreateDevice`（探针不加链接库），设备建在与 D3D12 相同 LUID 的适配器上（先 11_1 再 11_0），`QueryInterface` 到 `ID3D11Device5` 与 `ID3D11DeviceContext4`。
   - `fence_12_to_11`：方向相反。D3D12 建共享栅栏（`D3D12_FENCE_FLAG_SHARED`）并 `CreateSharedHandle`，D3D11 经 `ID3D11Device5::OpenSharedFence` 打开。D3D11 的立即上下文先 `Wait(1)`、随后把默认堆缓冲（建入的图样）`CopyResource` 进暂存缓冲、对 `D3D11_QUERY_EVENT` 作 `End` 并 `Flush`；D3D12 队列发 1 之前等 300 毫秒，查询不得已完成；发 1（`ID3D12CommandQueue::Signal`）之后轮询查询直到完成（上限 5 秒），暂存的映射与图样逐字节相等。
   - `fence_cross_adapter`：`CreateFence`（`D3D12_FENCE_FLAG_SHARED | D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER`）只记录 `hr` 与建成时的 `GetCompletedValue`，本项恒 `PASS`、计入 `pass`。
4. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 两项互开在 `d3d11.dll` 取不到、D3D11 设备建不成或取不到 `ID3D11Device5` / `ID3D11DeviceContext4` 时各打一行明细与 `TEST <名> SKIP a<序号> reason=no_d3d11_fence`（环境限制，不计入 `pass` 与 `fail`）；其余各步的失败都判 `FAIL`。
- 明细行的前缀是 `D12P-SHAREFENCE`。行格式：
  - `fence_child` 每轮一行：`a<序号> test=fence_child item=<cpu|queue> fence_hr=0x<8 位> buf_hr=0x<8 位> handle_hr=0x<8 位>,0x<8 位> signal_hr=0x<8 位> set_hr=0x<8 位> ready_ms=<毫秒> wait=<等待结果> wait_ms=<毫秒> completed=<栅栏值> rb_hr=0x<8 位> run_wait=<等待结果> diff=<不符字节数>`。
  - 子进程行：`a<序号> child name=fence_child item=<cpu|queue> pid=<进程号> exit=0x<退出码> timeout=<0|1> watchdog=<毫秒> ms`；子进程的输出超过 4 MiB、其余字节被丢弃时行末另有 ` output_dropped=1`。
  - 子进程的输出逐行 `    child: <行>`；子进程建出设备之后有一行 `    child: D12P loader core=<D3D12Core.dll 的全路径> sdk=<…>`；关键行是 `D12P-SHAREFENCECHILD fence_child PASS step=all hr=0x0 completed=<栅栏值>` 或 `D12P-SHAREFENCECHILD fence_child FAIL step=<步> hr=0x<8 位> completed=<栅栏值>`，步骤取 `adapter`、`device`、`queue`、`open_fence`、`open_buffer`、`upload`、`run`、`queue_wait`、`queue_signal`、`wait`。
  - `fence_11_to_12`：`a<序号> test=fence_11_to_12 d3d11_ok=<0|1> fence11_hr=0x<8 位> share_hr=0x<8 位> open_hr=0x<8 位> up_hr=0x<8 位> rb_hr=0x<8 位> wait_hr=0x<8 位> set_hr=0x<8 位> done_sig_hr=0x<8 位> early_wait=<等待结果> early_value=<完成栅栏值> sig11_hr=0x<8 位> late_wait=<等待结果> late_ms=<毫秒> completed12=<栅栏值> completed11=<栅栏值> done_value=<完成栅栏值> diff=<不符字节数>`。`early_wait` 为 `WAIT_TIMEOUT`（258）且 `early_value` 为 0 才说明等待挡住了后面的拷贝。
  - `fence_12_to_11`：`a<序号> test=fence_12_to_11 d3d11_ok=<0|1> fence12_hr=0x<8 位> share_hr=0x<8 位> open11_hr=0x<8 位> create11_hr=0x<8 位> wait11_hr=0x<8 位> early_status=0x<8 位> sig12_hr=0x<8 位> late_status=0x<8 位> late_ms=<毫秒> completed12=<栅栏值> completed11=<栅栏值> diff=<不符字节数>`。`early_status` 与 `late_status` 是事件查询 `GetData` 的返回值（`S_FALSE` = 0x1 未完成、`S_OK` = 0x0 完成）；`early_status` 为 `S_OK` 时拷贝在发信号之前就完成了，本项 `FAIL` 写 `step=early_complete`。
  - `fence_cross_adapter`：`a<序号> test=fence_cross_adapter flags=0x3 hr=0x<8 位> completed=<栅栏值>`。
  - 父进程的失败原因写 `step=<步> …`（步与各明细行的字段同名：`fence`、`buffer`、`handle`、`spawn`、`signal`、`wait`、`completed`、`readback`、`compare`、`fence11`、`share`、`open`、`upload`、`close`、`done_fence`、`submit`、`early_wait`、`signal11`、`late_wait`、`fence12`、`open11`、`buffer`、`submit11`、`queue`、`early_complete`、`query`、`signal12`）；子进程的失败折进 `TEST` 行时写成 `child step=<步> hr=…`；子进程无法启动 `step=spawn hr=0x<8 位>`；限时未退 `step=child_timeout watchdog=<毫秒> ms`；退出码非 0 又没有关键行 `step=child_exit code=0x<8 位>`。
- 电脑上 WARP 实测（26100，`-sharefence -warp`）：四项全过。`fence_child` 两轮的子进程都退出码 0、`completed=2`、`diff=0`；`fence_11_to_12` 的 `early_wait=258`、`early_value=0`、`late_ms=0`、`completed12=1`、`diff=0`；`fence_12_to_11` 的 `early_status=0x1`（`S_FALSE`）、`late_status=0x0`（`S_OK`）、`late_ms=15`、`diff=0`；`fence_cross_adapter` 的 `hr=0x00000000`、`completed=0`。开发板的取值在开发板上按同样的行读数。

## `-on12` 的步骤

`-on12` 与 `-present`、`-cache`、`-share`、`-sharefence` 共用 `11_0` 的运行器，建设备、能力行、核心级跳过与换设备的行都与 `-gfx` 相同；明细行的前缀是 `D12P-ON12`。整组不开窗口、不画到屏幕：绘制与清除只落在本进程建的 64×64 与 256×256 离屏纹理上，读回比对之后即释放；带 `-share` 时共享纹理的开、读也在本进程内完成。`-on12` 与 `-share` 同给时 `-share` 是本组内的开关（映射层的共享资源），不是顶层的 `-share` 组，两者的先后不限。开发板上的进程要设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`，电脑上用 `-warp` 自测。

1. 打印进程与系统；用 DXGI 枚举适配器，非 `-warp` 时软件适配器不测。
2. 对每个目标适配器按 `11_0` 建一次设备（`D12P-CREATE` 行）。适配器最高只到核心级或给了 `-core` 时各项各打一行 `SKIP` 与 `reason=core_level`（带 `-share` 时十二项），不建 D3D11 一侧。
3. 建直接队列，经运行时从 `d3d11.dll` 取的 `D3D11On12CreateDevice` 建 D3D11 设备（`D3D11_CREATE_DEVICE_BGRA_SUPPORT`，功能等级只要 `11_0`），再取 `ID3D11Device1`（建查询）与 `ID3D11On12Device`（包装 D3D12 资源）。任何一步失败时 `on12_device` 判 `FAIL`、其余各项打 `SKIP` 与 `reason=on12_device`；后面的项都依赖这台设备。这一步打一行 `D12P-ON12 a<序号> test=on12_device step=create queue_hr=0x<8 位> create_hr=0x<8 位> fl=0x<等级>`。
4. 依次运行六项：
   - `on12_device`：`CheckFeatureSupport(D3D11_FEATURE_THREADING)` 与实建的功能等级都查。`PASS` 要求实建等级为 `11_0`（`0xb000`）且查询返回 `S_OK`；等级不符时 `FAIL` 写 `step=create fl=<实建> want=0xb000`，查询失败写 `step=create hr=<查询的 hr>`。明细行打印两个线程回答（`DriverConcurrentCreates`、`DriverCommandLists`）。
   - `on12_clear`：D3D11 建 256×256 `R8G8B8A8_UNORM` 渲染目标，`ClearRenderTargetView` 为 (0.2,0.4,0.6,1.0)，拷进暂存纹理、经 `D3D11_QUERY_EVENT` 等完（上限 5 秒）后映射读回。每个像素须为 `51,102,153,255`；不符时 `FAIL` 写 `step=readback first=<x>,<y> want=… got=…`。
   - `on12_wrapped`：D3D12 建 64×64 `B8G8R8A8_UNORM` 提交纹理（`ALLOW_RENDER_TARGET`，初始 `COMMON`），`ID3D11On12Device::CreateWrappedResource` 包成 D3D11 渲染目标（入 `RENDER_TARGET`、出 `COPY_SOURCE`）；D3D11 清成 (0.8,0.6,0.4,1.0) 之后 `ReleaseWrappedResources` 与 `Flush`，D3D12 在同一队列上把纹理拷进回读堆、等栅栏，每个像素须为 `102,153,204,255`（`B8G8R8A8` 的字节次序）。失败的原因取 `step=create|run|readback`，比对不符时写 `first=<x>,<y>` 与期望、实际字节。
   - `on12_draw`：清成黑色 (0,0,0,1) 的 64×64 渲染目标上，用 fxc 编的 DXBC 顶点段（没有顶点缓冲，按 `SV_VertexID` 给出 (-0.5,-0.5)、(0.5,-0.5)、(0,0.5) 三个顶点，关掉剔除）与像素段（固定色 (0.2,0.4,0.6,1.0)）画一个三角形。中心像素 (32,32) 须为 `51,102,153,255`，左上角像素须为 `0,0,0,255`；不符时 `FAIL` 写 `step=readback first=<x>,<y> want=… got=…`。
   - `on12_compute`：fxc 编的 DXBC 计算段（`[numthreads(64,1,1)]`，派发 4 组）把缓冲的 256 个 `uint` 写成 `out[i] = 3*i + 1`。读回后每个元素、总和 98176 与 `out[255] = 766` 都要对上；不符时 `FAIL` 写 `step=readback`，明细行写不符的元素数、首个不符的下标、总和与 `out255`。
   - `on12_query`：D3D11 的 `D3D11_QUERY_EVENT` 与 `D3D11_QUERY_TIMESTAMP_DISJOINT` 各一次，`GetData` 须在 5 秒内返回 `S_OK`，明细行打印查询到的 `Frequency` 与 `Disjoint`。
5. 带 `-share` 时在这六项之后另运行六项，测映射层建的共享纹理与原生 D3D11 的互开。全部在本进程内完成，不起子进程：D3D11On12 一侧建设备、建纹理、写入并取句柄，同一适配器上的原生 D3D11 设备（同样经运行时的 `D3D11CreateDevice` 建，`-warp` 时也是 WARP）打开、拷进暂存纹理读回；`on12s_from11` 反过来。每项记建、取句柄、打开、比对四步（`step=create|handle|open|compare`），写内容（清除、键控互斥的取与放、等完）算 `create` 一步。原生设备或 D3D11On12 的打开被运行时拒绝时记 `SKIP` 与 `reason=runtime_open hr=<hr>`，不计入失败；开发板上是否到过驱动由 D3D 用户态驱动日志判定。取不到原生 D3D11 设备时记 `SKIP` 与 `reason=no_d3d11 <原因>`。
   - `on12s_rt_nt`：D3D11On12 建 256×256 `B8G8R8A8_UNORM`（`BIND_RENDER_TARGET | BIND_SHADER_RESOURCE`，`MISC_SHARED | MISC_SHARED_NTHANDLE`），清成 (0.2,0.4,0.6,1.0) 并等完，`IDXGIResource1::CreateSharedHandle` 取 NT 句柄；原生设备 `OpenSharedResource1` 打开、读回，每个像素须为 `153,102,51,255`（`B8G8R8A8` 的字节次序）。
   - `on12s_rt_kmt`：同上，杂项位只有 `MISC_SHARED`，句柄经 `IDXGIResource::GetSharedHandle` 取，原生设备 `OpenSharedResource` 打开。
   - `on12s_keyed`：`MISC_SHARED_KEYEDMUTEX | MISC_SHARED_NTHANDLE`；D3D11On12 一侧 `AcquireSync(0)`、清屏、等完、`ReleaseSync(1)`，原生一侧 `AcquireSync(1, 5000)` 后读回，再 `ReleaseSync(0)`。
   - `on12s_uav`：256×256 `R8G8B8A8_UNORM`（`BIND_UNORDERED_ACCESS | BIND_SHADER_RESOURCE`，NT 句柄），内容由 D3D11On12 的 `ClearUnorderedAccessViewUint` 写成 (51,102,153,255)。
   - `on12s_mips`：64×64 `R8G8B8A8_UNORM` 7 级 mip，第 k 级清成 (32k, 255-32k, 64, 255)，原生一侧逐级读回。
   - `on12s_from11`：原生 D3D11 建 256×256 `B8G8R8A8_UNORM`（`MISC_SHARED | MISC_SHARED_NTHANDLE`），清成 (0.8,0.6,0.4,1.0)；D3D11On12 设备 `OpenSharedResource1` 打开、读回，每个像素须为 `102,153,204,255`。
6. 释放 D3D11 一侧与设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 明细行的前缀是 `D12P-ON12`，行格式：
  - `on12_device`：建好一行 `a<序号> test=on12_device step=create queue_hr=0x<8 位> create_hr=0x<8 位> fl=0x<等级>`，判定一行 `a<序号> test=on12_device fl=0x<等级> threading_hr=0x<8 位> concurrent_creates=<0|1> command_lists=<0|1>`；建不成时一行 `a<序号> test=on12_device <原因>`。
  - `on12_clear`：`a<序号> test=on12_clear size=256x256 readback_hr=0x<8 位> wait_ms=<毫秒> diff=<不符像素数> first=<x>,<y>`；读回出错时换成 `… step=readback hr=0x<8 位> wait_ms=<毫秒>`。
  - `on12_wrapped`：`a<序号> test=on12_wrapped res_hr=0x<8 位> wrap_hr=0x<8 位> close_hr=0x<8 位> run=<失败原因或 -> map_hr=0x<8 位> diff=<不符像素数> first=<x>,<y>`。
  - `on12_draw`：`a<序号> test=on12_draw vs_hr=0x<8 位> ps_hr=0x<8 位> rs_hr=0x<8 位> create_hr=0x<8 位> wait_ms=<毫秒> center=<r,g,b,a> corner=<r,g,b,a>`。
  - `on12_compute`：`a<序号> test=on12_compute cs_hr=0x<8 位> create_hr=0x<8 位> uav_hr=0x<8 位> map_hr=0x<8 位> wait_ms=<毫秒> sum=<总和> out255=<值> diff=<不符元素数> first=<下标>`。
  - `on12_query`：`a<序号> test=on12_query create_hr=0x<8 位> event_hr=0x<8 位> event_ms=<毫秒> disjoint_hr=0x<8 位> disjoint_ms=<毫秒> frequency=<频率> disjoint=<0|1>`。
  - `on12s_rt_nt`、`on12s_rt_kmt`、`on12s_keyed`、`on12s_uav`、`on12s_mips`：`a<序号> test=<名> fmt=<格式> size=<宽>x<高> mips=<级数> misc=0x<杂项位> nt=<0|1> keyed=<0|1> uav=<0|1> d3d11_fl=0x<等级> create_hr=0x<8 位> view_hr=0x<8 位> wait_hr=0x<8 位> wait_ms=<毫秒> handle_hr=0x<8 位> open_hr=0x<8 位> stage_hr=0x<8 位> wait11_ms=<毫秒> lock11_hr=<hr，无键控互斥时为 -> unlock11_hr=<hr，无键控互斥时为 -> map_hr=0x<8 位> diff=<不符像素数> first=<x>,<y>`。
  - `on12s_from11`：`a<序号> test=on12s_from11 fmt=B8G8R8A8_UNORM size=256x256 misc=0x<杂项位> d3d11_fl=0x<等级> create_hr=0x<8 位> view_hr=0x<8 位> wait_hr=0x<8 位> wait_ms=<毫秒> handle_hr=0x<8 位> open_hr=0x<8 位> read_hr=0x<8 位> wait11_ms=<毫秒> diff=<不符像素数> first=<x>,<y>`。
- 前一项失败时后面的项打 `SKIP` 并写 `reason=<前一项名>`；运行器在两项之间换过 D3D12 设备时，D3D11 一侧仍是旧设备的，后面的项打 `SKIP` 并写 `reason=device_renewed`。
- 电脑上 WARP 实测（26100，`-on12 -warp`）：六项全过。`on12_device` 的 `fl=0xb000`、`concurrent_creates=1`、`command_lists=1`；`on12_clear` 与 `on12_wrapped` 的 `diff=0`；`on12_draw` 的 `center=51,102,153,255`、`corner=0,0,0,255`；`on12_compute` 的 `sum=98176`、`out255=766`、`diff=0`；`on12_query` 的 `frequency=10000000`；末行 `RESULT pass=6 fail=0 exit=0`。`-on12 -core -warp` 的六项都打 `SKIP` 与 `reason=core_level`。开发板的取值在开发板上读数。
- 电脑上 WARP 实测（26100，`-on12 -share -warp`）：十二项全过，末行 `RESULT pass=12 fail=0 exit=0`。前六项的取值与上一条相同。`on12s_rt_nt`、`on12s_rt_kmt`、`on12s_uav`、`on12s_mips` 与 `on12s_from11` 的 `diff=0`；`on12s_keyed` 的 `lock11_hr=0x00000000`、`unlock11_hr=0x00000000`；原生 D3D11 设备是 WARP（`d3d11_fl=0xb100`）；六项都不打 `runtime_open` 的 `SKIP`。`-on12 -share -core -warp` 的十二项都打 `SKIP` 与 `reason=core_level`。开发板的取值在开发板上读数；`runtime_open` 的 `SKIP` 由 D3D 用户态驱动日志判定是否到过驱动。

## `-etw` 的步骤

`-etw` 与 `-present`、`-gfx` 共用 `11_0` 的运行器：设备建在 `11_0` 上，适配器最高只到核心级或给了 `-core` 时三项子测试都打 `SKIP` 并写 `reason=core_level`，子测试之间换设备的规则与其它组相同。本组不开窗口，不画任何东西：只建对象、等待、释放对象、录标记与一次拷贝。

目标适配器：硬件适配器（给 `-warp` 时只有 WARP 适配器）；给了 `-Luid <高>:<低>` 时只有这个 LUID 的适配器运行三项子测试，写法同 `D12P-ADAPTER` 行的 `luid=`。共用的运行器仍在其余适配器上建一台 `11_0` 设备、打印 `D12P-CREATE` 与 `D12P-GFX … test=feature_levels` 两行并随即释放，不建采集对象，不等待。`-Luid` 不在目标适配器里时向标准错误写一行 `d3d12probe: -etw found no target adapter with luid=<高>:<低> (warp=<0|1>)`，计一次失败，退出码为 1。

看门狗套在整组外面，限时按要运行三项子测试的适配器数 n 计：`max(60000, n × (2000 + hold) + 30000)` 毫秒，`hold` 是 `-hold` 的取值。每个适配器保持 `2000 + hold` 毫秒，另留 30000 毫秒给建设备、建对象与执行。例如 1 个适配器、`-hold 0` 为 60000；1 个适配器、`-hold 40000` 为 72000；2 个适配器、`-hold 40000` 为 114000。开始时打印一行 `D12P-ETW plan adapters=<n> hold_ms=<毫秒> limit_ms=<限时>`。超时打印一行 `D12P-ETW WATCHDOG a<序号> test=<名> step=<步骤> elapsed_ms=<毫秒> limit_ms=<限时>` 与 `RESULT pass=<n> fail=<n> exit=4` 之后终止进程。看门狗建不成时三项在全部目标适配器上打 `SKIP` 并写 `reason=no_watchdog`。

1. `etw_objects`：建出采集用的对象，每建一个打印一行 `D12P-ETW a<序号> obj=<名> hr=0x<8 位> size=<字节> offset=<字节> va=0x<16 位>`，对象的 `size` 取 `GetResourceAllocationInfo` 的 `SizeInBytes`，`va` 取 `GetGPUVirtualAddress`；非缓冲对象（纹理）与没有分配的对象（堆、描述符堆、查询堆）的 `va` 写 0，描述符堆与查询堆的 `size` 写 0。对象如下：
   - `heap`：`DEFAULT`、`ALLOW_ONLY_BUFFERS`、262144 字节、对齐 65536 的缓冲堆，`size` 写堆的大小；
   - `placed_buf0`、`placed_buf1`：65536 字节的放置缓冲，放在堆内偏移 0 与 65536；
   - `committed_buf`：`DEFAULT` 堆上的 65536 字节提交缓冲；`upload_buf`：`UPLOAD` 堆上的 65536 字节提交缓冲；
   - `committed_tex`：256×256 的 `R8G8B8A8_UNORM` 提交纹理；
   - `desc_heap`：`CBV_SRV_UAV`、着色器可见、1024 项的描述符堆；
   - `query_heap`：`TIMESTAMP`、16 项的查询堆。
   八行的 `hr` 都是 0 为通过。
2. `etw_hold`：先等 2000 ms，让采集窗口先看到全部对象；释放 `placed_buf1` 并打印 `D12P-ETW a<序号> released=placed_buf1 t=<毫秒>`；再等 `-hold` 毫秒（缺省 10000，`-hold 0` 不等）；释放全部对象并打印 `D12P-ETW a<序号> released=all t=<毫秒>`。`t` 是从本组开始到该行的时间。设备没有被移除为通过。运行器在本项之前换过设备时，上一个子测试建的对象不属于当前设备，本项释放它们并判失败，原因写 `objects were created on a device that is no longer current`。
3. `etw_markers`：建一个 256 字节的 `DEFAULT` 堆源缓冲与一个 256 字节的 `READBACK` 堆目的缓冲、直接队列、分配器与一张直接命令列表。列表上依次调 `BeginEvent(0, L"rk-etw", …)`、`SetMarker(0, L"rk-mark", …)`、一次 `CopyBufferRegion`（256 字节，从源缓冲的偏移 0 到目的缓冲的偏移 0）与 `EndEvent()`；关闭列表之后在直接队列上再调一遍 `BeginEvent`、`SetMarker` 与 `EndEvent`；执行列表、等栅栏。`Metadata` 取 0，是 PIX 的宽字符串事件类型。本项打印一行 `D12P-ETW a<序号> test=etw_markers queue_hr=0x<8 位> alloc_hr=0x<8 位> list_hr=0x<8 位> record_hr=0x<8 位> bytes=256 fence_hr=0x<8 位> signal_hr=0x<8 位> set_event_hr=0x<8 位> wait=<等待结果> removed=0x<8 位>`。队列、分配器、列表与录制四步都成功，`fence_hr`、`signal_hr`、`set_event_hr` 为 0，`wait=0`，`removed=0` 为通过。
4. `-hold <毫秒>`：保持时长，取 0～600000，缺省 10000；`0` 表示释放 `placed_buf1` 之后不等待，供电脑上的自测。不给 `-etw` 时按参数错误处理。
5. `-etw` 与其余任一组同给时按参数错误处理；与 `-handletypes` 同给时只做 `-handletypes` 一项，与那个子命令的规则相同。`-Luid` 可以与 `-etw` 同给；`-expect-*` 不能。

- 电脑上实测（26100，`-etw -warp -hold 0`）：八行对象读数的 `hr` 都是 0，`heap` 的 `size=262144`，两个放置缓冲的 `size=65536`、`offset` 为 0 与 65536，`committed_buf` 与 `upload_buf` 的 `size=65536`，`committed_tex` 的 `size=262144`；`-hold 0` 时 `released=placed_buf1` 与 `released=all` 两行之间只有释放对象的时间；`etw_markers` 的 `record_hr=0x00000000`、`wait=0`；末行 `RESULT pass=3 fail=0 exit=0`。`-etw -core -warp` 的三项都打 `SKIP` 与 `reason=core_level`。

## `-tools` 的步骤

`-tools` 与 `-present`、`-gfx`、`-etw` 共用 `11_0` 的运行器：设备建在 `11_0` 上，适配器最高只到核心级或给了 `-core` 时七项子测试都打 `SKIP` 并写 `reason=core_level`，子测试之间换设备的规则与其它组相同。本组不开窗口，不画任何东西：只查询能力与接口、取应用特定驱动状态；运行时回答 `RecreateAtTier=1` 时，按 GPU 地址重建的三项子测试各自释放第一台设备、预留范围、建第二台设备与对象。明细行的前缀是 `D12P-TOOLS`。

1. `tools_caps`（只记录）：查 `D3D12_FEATURE_D3D12_OPTIONS20` 与 `D3D12_FEATURE_APPLICATION_SPECIFIC_DRIVER_STATE`，打印一行 `D12P-TOOLS a<序号> test=tools_caps opt20_hr=0x<8 位> recreate_at_tier=<取值> asds_hr=0x<8 位> asds_supported=<0|1>`；查询失败时取值写 0。两项查询不论返回值都判 `PASS`：本项只记录运行时的回答，查不了的类型只留 `hr`，不把不支持的枚举记成失败。
2. `tools_ifaces`（只记录）：在设备上 `QueryInterface` 取 `ID3D12DeviceTools` 与 `ID3D12DeviceTools1`，`D3D12GetInterface(CLSID_D3D12Tools, ID3D12Tools1)` 取全局的工具接口，在 65536 字节的默认堆提交缓冲上取 `ID3D12PageableTools` 并调 `GetAllocation`。打印一行 `D12P-TOOLS a<序号> test=tools_ifaces device_tools_hr=0x<8 位> device_tools1_hr=0x<8 位> tools1_hr=0x<8 位> pageable_tools_hr=0x<8 位> buffer_hr=0x<8 位> alloc_hr=0x<8 位> va=0x<16 位> alloc_start=0x<16 位> alloc_size=<字节> same=<0|1>`；没有走到的步骤写 `0x80004005`。`same=1` 表示 `GetAllocation` 报的范围起点与缓冲的 `GetGPUVirtualAddress` 相同。取接口与取范围不论返回值都判 `PASS`。
3. `tools_asds`：取 `ID3D12DeviceTools1` 后调 `GetApplicationSpecificDriverState` 与 `GetApplicationSpecificDriverBlobStatus`；数据块不短于 32 字节时把前 32 字节当作驱动匹配标识，经 `ID3D12Device5::CheckDriverMatchingIdentifier` 以 `D3D12_SERIALIZED_DATA_APPLICATION_SPECIFIC_DRIVER_STATE` 核对。打印一行 `D12P-TOOLS a<序号> test=tools_asds device_tools1_hr=0x<8 位> state_hr=0x<8 位> blob_bytes=<字节> head=<十六进制> blob_status=<取值> device5_hr=0x<8 位> match=<取值> supported=<0|1>`：`head` 是数据块前 32 字节的连续十六进制，数据块为空时写 `-`；取不到接口、没有调用状态查询时 `blob_status=-1`，其余按 `D3D12_APPLICATION_SPECIFIC_DRIVER_BLOB_STATUS` 的数值写；没有核对时 `match=-1`；`supported` 取第 1 步的能力回答。能力报告不支持时打 `SKIP reason=asds_not_supported`。报告支持时取数据块成功、不短于 32 字节、`blob_status=4`（本进程没有交回过）且 `match=0`（`COMPATIBLE_WITH_DEVICE`）为 `PASS`，否则 `FAIL` 并写第一项不符的字段。不超过 64 字节的数据块留给第 4 步。
4. `tools_asds_set`：能力报告不支持时打 `SKIP reason=asds_not_supported`，上一步没有留下数据块时打 `SKIP reason=no_blob`。否则按 `same`、`other`、`none` 次序各起一个本程序的子进程（内部参数 `-toolschild <交法> 0x<LUID 高位>:<低位> [<数据块十六进制>]`，给了 `-agility` 时一并带上），原因：规范要求交回在进程里建任何设备之前调用，本进程已建过设备。子进程按 LUID 找到同一适配器，取 `ID3D12Tools2`（给了 `-agility` 时经那个运行时的设备工厂取），`same` 交回上一步的数据块、`other` 交回第 0 字节取反的数据块（GUID 不同）、`none` 不交，再建 `11_0` 设备，读状态与数据块，写一行 `D12P-TOOLSCHILD mode=<交法> tools_hr=… set_hr=… device_hr=… device_tools1_hr=… status=… state_hr=… readback=<0|1>`。父进程逐行转印子进程的输出（前缀 `    child: `），写子进程行 `D12P-TOOLS a<序号> child <交法> pid=… exit=… timeout=…` 与 `D12P-TOOLS a<序号> test=tools_asds_set mode=<交法> tools_hr=… set_hr=… device_hr=… status=<取值> want=<期望> readback=<0|1>`。期望依次为 2（`USED`，另要 `readback=1`：新设备取出的数据块与交回的相同）、3（`IGNORED`）、4（`NOT_SPECIFIED`）。`same` 的交回已成功而 `other` 的交回被运行时拒绝时，写一行 `test=tools_asds_set mode=other runtime_rejected=1 set_hr=… want=4`，这一种按 `NOT_SPECIFIED` 判：运行时没有把数据块交给驱动。取工具接口或 `same` 的交回不成功（只在开发者模式下成功）时打 `SKIP reason=developer_mode object=ID3D12Tools2 call=<D3D12GetInterface|SetApplicationSpecificDriverState> hr=0x<返回值>`；子进程没有关键行、超时或建设备失败与状态不符时判 `FAIL` 并写交法与字段。
5. `tools_recreate`：先查 `D3D12_FEATURE_D3D12_OPTIONS20`。`RecreateAtTier` 不是 1 时打印一行 `a<序号> test=tools_recreate opt20_hr=0x<8 位> recreate_at_tier=<取值>`，并打 `SKIP reason=recreate_at_tier_0`。为 1 时按以下次序运行：
   - 在第一台设备上建 65536 字节的默认堆提交缓冲，取 `ID3D12PageableTools` 与 `GetAllocation` 的范围，释放这个缓冲；建缓冲、取接口或取范围失败时判 `FAIL`，原因写对应的 `hr`（`recreate_at_tier=1` 时这几步必须成功，否则运行时的回答与驱动的能力不符）。
   - 释放第一台设备并打印 `a<序号> test=tools_recreate stage=release refs=<引用数> want=0x<16 位> alloc_size=<字节>`。原因：D3D12 对同一适配器只保留一台设备对象，旧设备的引用没有放完时建设备得到的仍是那台设备，预留的范围不会进新设备。
   - 取 `ID3D12DeviceFactory`（给了 `-agility` 时经指定目录里的运行时的 `ID3D12SDKConfiguration1::CreateDeviceFactory`，与其它组建设备时取同一个运行时），在它上面 `GetConfigurationInterface(CLSID_D3D12Tools, ID3D12Tools1)`，调 `ReserveGPUVARangesAtCreate` 把上一步的范围加进启动配置并记下它的返回值，再由工厂的 `CreateDevice` 建一台 `11_0` 设备，随即调 `ClearReservedGPUVARangesList` 清掉这一项。这几个调用只在开发者模式下成功；任何一步失败时打印 `a<序号> test=tools_recreate stage=replay factory_hr=0x<8 位> config_hr=0x<8 位> reserve_hr=0x<8 位> device_hr=0x<8 位> agility=<0|1>`，打 `SKIP reason=developer_mode hr=0x<第一个失败的返回值>`，不判失败。`ReserveGPUVARangesAtCreate` 失败时原因写 `SKIP reason=developer_mode object=ID3D12Tools1 call=ReserveGPUVARangesAtCreate hr=0x<返回值>`，写明拒绝的调用。
   - 第二台设备交给运行器，后续子测试在它上面继续，重查能力并打印 `D12P-DEV` 行；在设备上取 `ID3D12DeviceTools`，调 `SetNextAllocationAddress` 指向上一步的地址，再建同样的提交缓冲，打印一行 `a<序号> test=tools_recreate stage=replay2 device_tools_hr=0x<8 位> buffer_hr=0x<8 位> want=0x<16 位> got=0x<16 位> same=<0|1> removed=0x<8 位>`。取接口、建缓冲都成功、`same=1` 且设备未移除为 `PASS`，其余判 `FAIL` 并写原因（`device_tools_hr`、`buffer_hr`、`address want=… got=…` 或 `device removed reason=…`）。
6. `tools_recreate_heap`：次序与第 5 步相同，对象换成堆。记录端建一个 65536 字节、`D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS` 的默认堆，在偏移 0 上建一个同宽的放置缓冲，经堆的 `ID3D12PageableTools::GetAllocation` 取堆的分配范围；释放第一台设备，经工厂预留这个范围并建第二台设备，`SetNextAllocationAddress` 之后建同样的堆与放置缓冲。行格式为 `stage=record heap_hr=… alloc_hr=… placed_hr=… bytes=… flags=allow_only_buffers`（记录端任一步失败时）、`stage=release refs=… want=… alloc_size=…` 与 `stage=replay2 device_tools_hr=… heap_hr=… alloc_hr=… placed_hr=… want=… got_heap=… got_buffer=… same=<0|1> removed=…`。新堆的分配范围起点与记录端相同、放置缓冲的 `GetGPUVirtualAddress` 等于该起点、设备未移除为 `PASS`；否则判 `FAIL` 并写第一个不满足的条件。`SKIP` 的原因与第 5 步相同。
7. `tools_recreate_texheap`（只记录）：次序与第 6 步相同，堆改为 `D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES`、堆上不放资源。两端的行总是打印：`stage=record heap_hr=… alloc_hr=… want=… alloc_size=… bytes=… flags=allow_only_non_rt_ds_textures`、`stage=release refs=… want=… alloc_size=…` 与 `stage=replay2 device_tools_hr=… heap_hr=… alloc_hr=… want=… got_heap=… same=<0|1> removed=…`。两端都建出堆且取到分配范围即 `PASS`；`same` 与 `removed` 只记录，不判。用途：读出只放纹理的堆在 `SetNextAllocationAddress` 之后运行时是否按给定地址建它，`same=1` 表示运行时交下了地址。`SKIP` 的原因与第 5 步相同。
8. `-tools` 与其余任一组同给时按参数错误处理；与 `-handletypes` 同给时只做 `-handletypes` 一项，与那个子命令的规则相同。`-h` 写明本组不开窗口、不画任何东西，第 4～7 步要开发者模式。

- 电脑上实测（26100，`-tools -warp`）：`tools_caps` 的 `opt20_hr=0x00000000`、`recreate_at_tier=0`、`asds_hr=0x00000000`、`asds_supported=0`；`tools_ifaces` 的四个接口与 `buffer_hr` 都是 0，`alloc_hr=0x80004001`、`va=0`、`alloc_start=0`、`alloc_size=0`、`same=0`；`tools_asds` 的 `device_tools1_hr=0x00000000`、`state_hr=0x80004005`、`blob_bytes=0`、`head=-`、`blob_status=1`、`device5_hr=0x80004005`、`match=-1`、`supported=0`，打 `SKIP a1 reason=asds_not_supported`；`tools_asds_set` 打 `SKIP a1 reason=asds_not_supported`；`tools_recreate`、`tools_recreate_heap` 与 `tools_recreate_texheap` 各打 `SKIP a1 reason=recreate_at_tier_0`；末行 `RESULT pass=2 fail=0 exit=0`。WARP 只用来核对记录行与跳过路径；开发板的取值在开发板上读数。

## `-fl` 的步骤

1. 打印进程与系统，用 DXGI 枚举适配器。目标是硬件适配器；给 `-warp` 时目标只有 WARP 适配器；给 LUID 时只留匹配的适配器。
2. 对每个目标适配器按 `11_0` 建一次设备，建不成时改 `1_0_CORE`。打印 `D12P-FL a<序号> stage=device requested=0x<等级> hr=0x<8 位>` 两行（第二次只在第一次失败时）。
3. 依次运行查询与建管线状态：
   - `fl_levels`：依次请求 `1_0_CORE`、`11_0`、`11_1`、`12_0`、`12_1`，每级一行 `requested=` 与 `max=`，再打印一行 `D12P-FL max=0x<值> a<序号> test=fl_levels hr=…`。
   - `fl_options`：查 `D3D12_FEATURE_D3D12_OPTIONS` 与 `OPTIONS19`，打印 `feature=OPTIONS` 与 `feature=OPTIONS19` 两行，逐项写出 `OutputMergerLogicOp`、`ResourceBindingTier`、`TiledResourcesTier`、`TypedUAVLoadAdditionalFormats`、`ROVsSupported`、`ConservativeRasterizationTier`、`PSSpecifiedStencilRefSupported` 与 `SupportedSampleCountsWithNoOutputs`。
   - `fl_fmt_logicop`、`fl_fmt_uavload`：11 种 UINT 格式逐个打印 `D3D12_FEATURE_FORMAT_SUPPORT` 的 `OUTPUT_MERGER_LOGIC_OP` 位，18 种格式逐个打印 `UAV_TYPED_LOAD` 位；各有一行 `count=<有位的个数>/<总数> query_errors=<个数>`。
   - `fl_pso_logicop`、`fl_pso_fsc_1`、`_4`、`_8`、`_16`、`fl_pso_fsc_1_msaa4`、`fl_pso_uavonly_1`、`_4`、`_8`、`_16`、`fl_pso_noout_4`、`_8`、`_16`：每份建一次图形管线状态，打印 `stage=desc`（`ForcedSampleCount`、`SampleDesc.Count`、渲染目标个数与有无深度模板）与 `stage=pso hr=… object=<present|null> removed=…`。
4. 建管线状态失败导致设备移除时，打印 `stage=renew_device` 并另建一台设备继续，后面的项不受前一份失败影响。
5. 释放这台设备，另建一台用于绘制：优先请求 `11_1`，失败时改 `11_0`。打印 `stage=draw_device` 两行与 `feature=OPTIONS19` 的 `SupportedSampleCountsWithNoOutputs`，再建同一适配器上的 WARP 参照设备。
6. 依次运行绘制项：`fl_logicop`、`tir_cov_4`、`_8`、`_16`、`fsc1_msaa`、`uavonly_fsc_0`、`_1`、`_4`、`_8`、`_16`、`noout_samples_4`、`_8`、`_16`、`fsc_sampleinfo_4`、`_8`、`_16`。每项在被测设备与 WARP 参照设备上各录一次绘制，读回后打印 `side=<driver|warp>` 两行与逐像素判定；`fsc1_msaa` 另按 `SampleMask` 的三档核对覆盖与最大值。每个场景在 `SetPipelineState` 之前调 `SetGraphicsRootSignature`，设上建管线状态用的根签名；`fsc1_msaa` 的绘制设空的图形根签名，其后读采样的计算着色器另设计算根签名。原因：命令列表开头的根签名未定义，设管线状态不会设根签名，应用必须调专门的接口设根签名 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\using-a-root-signature.md:21]；没有设图形根签名时本驱动跳过绘制并写日志 `no graphics root signature is set, the draw is skipped`，WARP 仍然绘制，两侧读回不同。
7. 末行 `RESULT pass=<个数> fail=0 exit=0`。查询与管线状态的判定：

- 记录模式只看有没有设 `D12P_FL_EXPECT`，与设备报出的最高等级无关：
  - `fl_options`、`fl_fmt_logicop`、`fl_fmt_uavload` 只记录，总是打 `TEST <名> SKIP reason=record_only`。
  - `fl_levels` 在不设 `D12P_FL_EXPECT` 时打 `SKIP reason=record_only`。
  - 十三份管线状态在不设 `D12P_FL_EXPECT` 且不是 `-warp` 时打 `SKIP reason=record_only`；给 `-warp` 而不设期望时按 `hr == S_OK` 判。
  - 因此开发板上不设 `D12P_FL_EXPECT` 时，即使设备报出 `11_1`，十七项查询与管线状态也都是 `SKIP reason=record_only`，不计入 `pass` 与 `fail`。开发板判据要设 `D12P_FL_EXPECT=0xb100` 才判这些项。
- 给了 `D12P_FL_EXPECT=0x<值>` 时按该期望等级判：`fl_levels` 核对最高等级等于期望值，不等记 `FAIL`；期望不低于 `11_1` 时管线状态按 `hr == S_OK` 判，低于 `11_1` 时管线状态仍只记录。期望值不是合法等级时退出码为 1。
- 等级低于 `11_1` 时，需要它的项打 `SKIP` 并写字段、取值与等级（`ForcedSampleCount=16 level=0x… needs 11_1`）；无输出渲染的三项按 1082 的掩码判，掩码不含该采样数时打 `SKIP` 并写 `SampleDesc.Count`、位号与掩码。
- 绘制项不与 WARP 相同时记 `FAIL`，行里写出第一处不同的像素与两侧取值。
- `fsc_sampleinfo_<c>`（c 取 4、8、16）读强制采样数下的两个采样查询：
  - 场景：不绑渲染目标与深度模板，`ForcedSampleCount=c`、`SampleDesc.Count=1`，顶点段 `fl_full_vs` 盖满 16×16 视口，像素段 `fl_sampleinfo_ps` 写 16×16 的 `R32_UINT` 可读写纹理：列号除以 3 余 0 的纹素写 `GetRenderTargetSampleCount()`，余 1、余 2 写 `GetRenderTargetSamplePosition(1)` 的 x、y 分量的位模式。
  - 输出：两侧的 `side=` 行之后打印 `D12P-FL a<序号> test=fsc_sampleinfo_<c> readings ForcedSampleCount=<c> driver_count=<值> driver_pos1=(<x>,<y>) warp_count=<值> warp_pos1=(<x>,<y>) want_count=1 want_pos1=(0.000000,0.000000)`，再打印逐像素比对行。
  - 判定：两侧逐纹素相同；两侧采样数列的每个纹素都等于 `SampleDesc.Count`（1），位置列按浮点都等于 0。期望取自参照设备：WARP 在这一场景回答采样数 1、1 号采样位置 (0, 0)，即按 `SampleDesc.Count` 回答，不按强制采样数（电脑上 WARP 实测；同一着色器在 `ForcedSampleCount=0`、`SampleDesc.Count=c` 下 WARP 回答 c 与标准样式的位置，4 倍时 1 号采样为 (0.375, -0.125)）。功能规范只规定强制采样数下的覆盖与按采样序号的插值取强制样式，没有规定这两个查询的回答 [参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:1219-1236]。这一项防止像素段的采样数被改成强制采样数。
  - `_16` 在低于 `11_1` 的设备上打 `SKIP`，规则与 `uavonly_fsc_16` 相同。
  - 给 `-warp` 时被测设备也是 WARP，`driver` 与 `warp` 两列都来自 WARP；本驱动的读数要在开发板上运行才有。
- 本组不开窗口、不画到屏幕，只建离屏渲染目标与 UAV。

## `-rplayers` 的步骤

本组复现"没有附件的显式渲染通道在多层时把平铺器堆用满"的场景，并按读回的各层计数判定。

1. 打印进程与系统，用 DXGI 枚举适配器。目标是硬件适配器；给 `-warp` 时目标只有 WARP 适配器。
2. 对每个目标适配器按次序运行 `rpl_flat` 与 `rpl_layered_256`。每项按 `11_0` 建一台新设备，打印 `D12P-RPL a<序号> test=<名> stage=device requested=0xb000 hr=0x<8 位>`，项后释放。前一项使设备被移除时，后一项仍在自己的新设备上运行。
3. `rpl_layered_256` 先查 `D3D12_FEATURE_D3D12_OPTIONS`：`VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation` 为 0 或查询失败时打 `TEST rpl_layered_256 SKIP a<序号> reason=VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation opt_hr=0x<8 位> value=0`，不计入 `pass` 与 `fail`。
4. 建对象：`-fl` 用的 UAV 表根签名（像素可见的一张表，`u0`）；一台直接队列、命令分配器与命令列表，并取 `ID3D12GraphicsCommandList4`；一块 1024 字节的默认堆计数缓冲（256 项 32 位，`ALLOW_UNORDERED_ACCESS`）与它的原始 UAV；一块全零的上传堆缓冲与一块回读缓冲；一份不绑渲染目标与深度模板的管线状态（`NumRenderTargets=0`、`DSVFormat=UNKNOWN`、单采样、`ForcedSampleCount=0`、剔除关、深度与模板关、没有输入布局）。
5. 录制：从上传堆拷零清计数缓冲，转到 `UNORDERED_ACCESS`；设描述符堆、图形根签名与描述符表；`BeginRenderPass(0, NULL, NULL, D3D12_RENDER_PASS_FLAG_ALLOW_UAV_WRITES)`；视口与裁剪框 16×16；设管线状态与三角形列表；`DrawInstanced(6, 256, 0, 0)`；`EndRenderPass`；UAV 屏障，转到 `COPY_SOURCE`，拷进回读缓冲。管线状态在 `BeginRenderPass` 之后才设，驱动在开通道处看不到之后的管线。
6. 关闭；建栅栏与完成事件，执行，`Signal`，`SetEventOnCompletion`，等待（上限 5 秒）；读回 256 个计数，取 `GetDeviceRemovedReason`，打印一行 `INFO`，再打判定行（见下文"判定"）。
7. 末行 `RESULT pass=<个数> fail=<个数> exit=<0|1>`。

两项的着色器（`mesa/tests/d3d12probe/hlsl/rpl_*.hlsl`）：

| 项 | 顶点段 | 像素段 |
|---|---|---|
| `rpl_flat` | `rpl_flat_vs`：按 `SV_VertexID` 出盖满 16×16 视口的两个三角形，不写层号，`nointerpolation` 的层号属性恒为 0 | `rpl_count_ps`：对计数缓冲第 `layer` 项 `InterlockedAdd(…, 1)` |
| `rpl_layered_256` | `rpl_layered_vs`：同一张顶点表，另写 `SV_RenderTargetArrayIndex = SV_InstanceID`，层号属性取同一值 | 同上 |

像素着色器不读 `SV_RenderTargetArrayIndex`：本驱动拒绝把它作像素输入（见"`gfx_reject` 各项的期望返回码"），层号经属性交给像素段。

期望值由脚本按顶点表、像素中心采样与左上规则计算：每个实例覆盖 256 个像素，每个像素恰好一次。

| 项 | 每层的期望计数 | `layers_hit` |
|---|---|---|
| `rpl_flat` | 0 号层 256 × 256 = 65536，1～255 号层 0 | `1/256` |
| `rpl_layered_256` | 每层 256 | `256/256` |

`INFO` 行的格式是 `D12P-RPL a<序号> test=<名> INFO <键>=<值> …`，各键：

| 键 | 含义 |
|---|---|
| `device_hr` | 建设备的返回值 |
| `setup_hr` | 建对象的返回值；全部建成时为 0，失败时是失败那一步的返回值 |
| `close_hr` | 关闭命令列表的返回值 |
| `fence_hr` | 执行前 `CreateFence` 的返回值；没有走到执行段（建对象失败或关闭失败）时为 `na`，下面三个键同此 |
| `event_err` | `CreateEventW` 失败时的 `GetLastError`，成功时为 0；建栅栏失败、没有建事件时也为 0 |
| `signal_hr` | `ExecuteCommandLists` 之后队列 `Signal(fence, 1)` 的返回值；建栅栏或建事件失败、没有调用时为 `0x80004005` |
| `set_event_hr` | `SetEventOnCompletion(1, event)` 的返回值；没有调用时为 `0x80004005` |
| `exec_wait` | 等完成事件的 `WaitForSingleObject` 返回值：0 表示完成，258 表示 5 秒内未完成；`set_event_hr` 失败、没有等待时为 4294967295 |
| `removed` | 执行之后的 `GetDeviceRemovedReason` |
| `read_hr` | 映射回读缓冲的返回值；没有等到完成时不映射，为 `0x80004005` |
| `layers_hit` | 计数不为 0 的层数，写成 `<个数>/256` |
| `first_zero_layer` | 第一个计数为 0 的层；没有时为 `-1` |
| `min_count`、`max_count` | 256 个计数的最小值与最大值 |
| `expect_per_layer` | 每层的期望：`rpl_flat` 为 `l0:65536,l1-255:0`，`rpl_layered_256` 为 `l0-255:256` |
| `mismatch_layers` | 计数与期望不同的层数 |
| `elapsed_ms` | 从提交到等待返回的毫秒数 |

没有读回时（等待未成功或映射失败），`layers_hit`、`first_zero_layer`、`min_count`、`max_count` 与 `mismatch_layers` 写 `na`。

判定：

- 读回的 256 个计数都等于期望才记 `PASS`。下面各条按次序判，取第一个成立的原因记 `FAIL`。
- 建设备、建根签名、建命令对象、取 `ID3D12GraphicsCommandList4`、建缓冲与描述符堆、建管线状态失败：`a<序号> stage=<步> hr=0x<8 位>`。命令列表 `Close` 失败：`a<序号> stage=close hr=0x<8 位>`。
- 设备被移除（`removed` 不为 0）：`a<序号> device removed: removed=0x<8 位> exec_wait=<十进制>`。
- 执行段的栅栏各步按 `removed` 区分：`removed=0x00000000`（设备未被移除）而 `fence_hr`、`signal_hr` 或 `set_event_hr` 失败、`event_err` 不为 0 时，是探针没建成等待，原因写 `a<序号> stage=fence|signal|set_event hr=0x<8 位>` 或 `a<序号> stage=event last_error=<十进制>`，按这个次序取第一个失败的一步；`removed` 不为 0 时这几步的失败是设备移除的后果，已按上一条判。
- 等待没有成功（`exec_wait` 不为 0，例如超时）：`a<序号> wait not completed: exec_wait=<十进制>`。回读缓冲映射失败：`a<序号> stage=read hr=0x<8 位>`。
- 计数与期望不同：`a<序号> counts differ from <期望>: mismatch_layers=<个数> layers_hit=<个数>/256`。
- 栅栏各步不按返回值本身区分的原因：D3D12 文档对 `CreateFence`、`ID3D12CommandQueue::Signal` 与 `ID3D12Fence::SetEventOnCompletion` 只写返回"D3D12 返回码之一"（后者另列 `E_OUTOFMEMORY`），没有写明设备已移除时返回哪个值；`GetDeviceRemovedReason` 在设备未被移除时返回 `S_OK`，设备移除时所有栅栏被置为 `UINT64_MAX` [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12commandqueue-signal.md:73] [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12fence-seteventoncompletion.md:69] [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device-getdeviceremovedreason.md:50]。设备已移除时这几步常见的返回值是 `0x887a0005`（`DXGI_ERROR_DEVICE_REMOVED`）一类 [推断]。
- 没有目标适配器时记 `TEST rpl_adapter FAIL`。

本驱动的日志读法（日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`；详细行要设 `RK_D3D12_VERBOSE=1` 或建 `C:\rock5t\tmp\rk_d3d12_verbose.txt` 才写出）：

- 两项的 `BeginRenderPass` 都交给驱动（驱动在 1006 报 `RenderPassTier=1`；设 `RK_D3D12_RPASS=0` 时由运行时换算，没有下面的显式通道行）。显式通道没有附件时按不写层号开 1 层，详细行 `d3d12_cmd_pass_open_explicit: command list <指针>: render pass opened: color slots 0, depth 0, stencil 0, area 16384x16384, layers 1`。
- `rpl_flat`：管线不写层号，绘制时要的层数也是 1，不重开，没有下面的重开行。
- `rpl_layered_256`：管线写层号，绘制时要 256 层，驱动结束这次 Vulkan 渲染并以 256 层重开，写一行 `d3d12_cmd_pass_open_for_draw: command list <指针>: explicit render pass without attachments reopened on layers 1 -> 256`（同一对层数在本进程里第一次出现时是关键行，之后只在详细开关下写），随后详细行 `d3d12_cmd_pass_open_for_draw: command list <指针>: rendering pass opened: color slots 0, depth stencil 0, area 16384x16384, layers 256, view mask 0x00000000`。
- 这条规则的说明见[显式渲染通道接口的设计](../../cmd-12x/render-pass-ddi/design.md)"没有附件时的层数"一行。256 层的无附件通道在平铺器上为每层建分块列表，开发板上可能用满平铺器堆、设备被移除；`rpl_layered_256` 用来取这一场景的读数，内核日志里对应 `heap: … not grown (chunk limit reached)`、`unhandled page fault` 与 `CS_FATAL` 一类行，读法见[内核缓冲的排障](../../../kmd/memory/kernel-buffers/troubleshooting.md)。

## 探针的画面

`-present` 与 `-dflip` 是 `d3d12probe` 中仅有的会开窗口的子命令，其余各组不开窗口。`-h` 打印同样的内容。

1. `-present` 的建立子测试（`present_factory`、`present_create`、`present_resize0`）：一个 256×256 的置顶无边框窗口（`WS_POPUP`，`WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`，不抢焦点、不进任务栏），左上角在屏幕 (64,64)，窗口类的背景刷是 RGB(64,64,64)；不呈现，窗口在整组运行期间保持这一种颜色。窗口在组开始时打开、组结束时关闭，二者各是一次画面变化，相隔整组的运行时长。
2. `-present` 的呈现子测试（`present_frames`、`present_formats`、`present_interval`、`present_tearing`、`present_resize`、`present_loop`）：同一个窗口。每帧整清 RGB(64,64,64)（10 位缓冲写 257/1023，FP16 缓冲按线性写 0.0513，使屏上亮度与 8 位相同），再在 y = 112 一行画一个 32×32 的方块 RGB(0,160,0)（10 位写 642/1023，FP16 写线性 0.3515；先清除，再以同色绘制一次同一矩形，像素与只清除时相同），方块的 x 每帧右移 4 像素，越过缓冲宽度减 48 时回到 16。缓冲改为 192 宽时由合成器拉伸到窗口，方块在屏上约 43 像素见方。底色在整组运行期间不变；换格式、换交换链与改尺寸时窗口仍是同一底色。换格式与换交换链之间没有空白帧：每组呈现类子测试的第一帧就把整张缓冲清成同一底色。
3. `-dflip`（`dflip_run`）：一个铺满主显示器的置顶无边框窗口（`WS_POPUP`，`WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE`，左上角在屏幕 (0,0)），窗口类的背景刷是 RGB(64,64,64)；`-size <n>` 时改为主显示器正中 n×n 的窗口，供电脑上自测。每帧整清 RGB(64,64,64)，再在屏幕中线上画一个 48×48 的方块 RGB(0,160,0)，x 从 16 起每帧右移 4 像素，越过缓冲宽度减 48 时回到 16。底色在整段运行期间不变；进入与退出全屏窗口各是一次大面积变化，两次相隔缺省 20 秒（或 `-seconds` 指定的时长）。

- 画面中没有大面积的亮暗或颜色交替，没有红色，移动的方块不超过 48 像素见方，符合项目的测试画面不闪烁规则（任意 1 秒内大面积的亮暗或颜色变化不超过 3 次）。程序在每次建立、改尺寸与释放交换链之后取走窗口消息，避免系统把长时间不取消息的窗口换成"未响应"的替身窗口而改变画面；呈现类每帧也取一次消息。
- 电脑上实测（WARP 与本机的硬件适配器）：建立类每次建立与改尺寸之后 `screen=0x404040`；呈现类四个格式、两种同步间隔、撕裂与改尺寸之后，两点的 `diff` 都是 0。`-dflip -warp -size 256` 的窗口里只有底色与一个 48×48 的方块（逐像素统计：方块 2304 个像素、底色 63232 个、其余 0），方块的中线在缓冲的 y 104～151。

## 每个子测试建的对象

| 子测试 | 建的对象 |
|---|---|
| `tex_fmt` | 无，只调 `CheckFeatureSupport` |
| `tex_alloc` | 无，只调 `GetResourceAllocationInfo` |
| `tex_create` | 默认堆上 12 个提交纹理：九种判定的描述与三个只打印 `hr` 的大尺寸描述，各建拆一次；无堆 |
| `tex_placed` | 层级 2 时 1 个 `ALLOW_ALL_BUFFERS_AND_TEXTURES` 的堆，层级 1 时 3 个 `ALLOW_ONLY_*` 的堆；4 个放置资源（缓冲、普通纹理、渲染目标纹理、同偏移的别名纹理） |
| `tex_msaa` | 默认堆上 4 个提交纹理：256×256 `R8G8B8A8_UNORM` 渲染目标纹理，采样数为 2、4、8、16；无堆 |
| `tex_cpu` | 2 个自定义 L0 堆（`WRITE_BACK` 与 `WRITE_COMBINE`，均为 `ALLOW_ONLY_NON_RT_DS_TEXTURES`）；每个堆上 1 张 256×256 `R8G8B8A8_UNORM` 的放置纹理；2 份 256 KiB 的主机缓冲（写入的源与读回的目标） |
| `tex_cpu_shapes` | 每种页面属性 4 个自定义 L0 堆（同 `tex_cpu`）、每个堆上 1 张放置纹理，依次建拆；每个子资源一份主机源缓冲与一份读回缓冲（最大 32 KiB） |
| `tex_loop` | 1 个 `ALLOW_ONLY_NON_RT_DS_TEXTURES` 的默认堆，按 1024×1024 11 级 mip 的分配大小建出；提交纹理与放置资源各 200 个（另有循环前各 1 次预热），各自建拆 |
| `tex_views` | 默认堆上 10 个提交纹理（一维、二维、二维数组、三维、立方、9 级 mip、BC1、`D32_FLOAT`、`D24_UNORM_S8_UINT`、`R32_UINT`）；2 个 `CBV/SRV/UAV` 堆（各 13 个描述符，一个 CPU 侧、一个着色器可见）、1 个 `RTV` 堆（5 个）与 1 个 `DSV` 堆（2 个）；13 个 SRV/UAV、5 个 RTV 与 2 个 DSV |
| `tex_sampler` | 1 个着色器可见的采样器堆（24 个描述符）；20 或 21 个采样器；1 个 1.0 版根签名（0 个根参数、2 个静态采样器） |
| `tex_minlod` | 1 个自定义 L0 堆与 1 张 4×4 三级 mip 的放置纹理；64 字节的 UAV 缓冲（每轮 16 字节一段，原始视图的起点按 `D3D12_RAW_UAV_SRV_BYTE_ALIGNMENT` 对齐，只写前 8 字节）与同大小的回读缓冲；着色器可见的 `CBV/SRV/UAV` 堆（12 个描述符：8 个 SRV、4 个 UAV）与采样器堆（2 个）；1 个 1.1 版根签名（3 张描述符表）、1 份计算管线状态、1 个计算队列与命令列表 |
| `gfx_internal` | 1 个空根签名与 1 份图形管线状态，建完即拆 |
| `gfx_vs_ps` | 1 个空根签名与 1 份图形管线状态，建完即拆 |
| `gfx_input` | 1 个带输入汇编标志的空根签名与 1 份图形管线状态，建完即拆 |
| `gfx_states` | 1 个空根签名与 3 份图形管线状态，建完即拆 |
| `gfx_reject` | 3 台新设备（每项一台）、3 个空根签名与 3 次图形管线状态的创建尝试，建完即拆 |
| `gfx_loop` | 1 个空根签名；图形管线状态建拆 n 次（缺省 200，`-gfxloop` 改），另有循环前 1 次预热；每份读数开关一个线程快照句柄，查新线程的起始地址时开关只查询的线程句柄 |
| `draw_clear` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 张 64×64 `D32_FLOAT` 深度模板纹理与它的 DSV；1 个回读堆缓冲；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_tri` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（六个顶点）；1 个带输入汇编标志的根签名；1 份图形管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_slots` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；2 个上传堆顶点缓冲（六个位置与六个纹理坐标）；1 个带输入汇编标志的根签名；1 份图形管线状态（两个输入元素在槽 30 与 31）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_index` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（十二个顶点）与 1 个上传堆索引缓冲（十一个 16 位索引）；1 个带输入汇编标志的根签名；1 份图形管线状态（条带切断 `0xFFFF`）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_inst` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（四个顶点）与 1 个上传堆实例缓冲（三个偏移）；1 个带输入汇编标志的根签名；1 份图形管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_dyn` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（六个顶点）；1 个带输入汇编标志的根签名；1 份带混合的图形管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_depth` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 张 64×64 `D32_FLOAT` 深度模板纹理、1 个 `DSV` 堆（普通与只读两个 DSV）与 1 个深度回读堆缓冲；1 个上传堆顶点缓冲（十八个顶点）；1 个带输入汇编标志的根签名；1 份深度测试打开的图形管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_stencil` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 张 64×64 `D24_UNORM_S8_UINT` 深度模板纹理与 1 个 `DSV` 堆（一个 DSV）；1 个上传堆顶点缓冲（十二个顶点）；1 个带输入汇编标志的根签名；2 份模板状态不同的图形管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_root` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（六个顶点）；1 个带 4 个根常量与一张 SRV 表的图形根签名与 1 份图形管线状态；1 个着色器可见的 `CBV/SRV/UAV` 堆（1 个描述符）与 1 个上传堆缓冲的 SRV；1 个空计算根签名与 1 份 `cs_empty` 的计算管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_tcopy` | 每例 1 张源纹理（UMA 时在 1 个自定义 L0 `WRITE_BACK` 堆上，否则是默认堆提交纹理加 1 个上传堆缓冲）、1 个回读堆缓冲、1 个直接队列、1 个直接命令分配器、1 张直接命令列表；三例共三套 |
| `draw_tcopy_bc` | 每种 1 张默认堆提交纹理、1 个上传堆缓冲、1 个回读堆缓冲、1 个直接队列、1 个直接命令分配器、1 张直接命令列表；四种共四套 |
| `draw_rcopy` | 1 张源纹理（存放同 `draw_tcopy`）、1 张默认堆提交纹理（同形状）、1 个回读堆缓冲；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `draw_bundle_create` | 1 个上传堆顶点缓冲（六个顶点）；1 个带输入汇编标志的根签名与 1 份图形管线状态；1 个 Bundle 类型的命令分配器与 1 张 Bundle 命令列表（不执行） |
| `draw_loop` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（六个顶点）；1 个带输入汇编标志的根签名；1 份图形管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表；两次预热与 200 次录制执行 |
| `cs_tex_load` | 1 个自定义 L0 `WRITE_BACK` 堆、1 张 4×4 `R8G8B8A8_UNORM` 放置纹理、1 块 2 描述符的着色器可见 CBV/SRV/UAV 堆（纹理 SRV、原始 UAV）、1 份 `RWByteAddressBuffer` 输出 UAV 缓冲与 1 份回读缓冲、1 个 1.1 版根签名与 1 份计算管线状态、1 个计算命令队列/分配器/列表，建完即拆 |
| `cs_tex_sample` | 与 `cs_tex_load` 相同，另加 1 个 1 描述符的着色器可见采样器堆（点采样采样器）；根签名多一张 `SAMPLER` 表 |
| `cs_tex_static` | 与 `cs_tex_load` 相同；采样器是根签名里的静态点采样器，不建采样器堆 |
| `cs_tex_minlod` | 1 个自定义 L0 堆、1 张 4×4 `R8G8B8A8_UNORM` 3 级 mip 放置纹理（每级一种颜色）、1 块 3 描述符的视图堆（两个不同 `ResourceMinLODClamp` 的 SRV、原始 UAV）、1 个采样器堆、输出 UAV 缓冲与回读缓冲、根签名与计算管线状态、命令队列/分配器/列表 |
| `cs_null_desc` | 1 块 3 描述符的视图堆（空 SRV、空 UAV、真实原始 UAV）、输出 UAV 缓冲与回读缓冲、根签名与计算管线状态、命令队列/分配器/列表；不建纹理与自定义堆 |
| `cs_tex_uav` | 1 个自定义 L0 堆、1 张带 `ALLOW_UNORDERED_ACCESS` 与 `ALLOW_SIMULTANEOUS_ACCESS` 的 4×4 `R32_UINT` 放置纹理、1 块 1 描述符的视图堆（类型化 UAV）、根签名与计算管线状态、命令队列/分配器/列表；不建输出 UAV 缓冲与回读缓冲，结果由 `ReadFromSubresource` 读回 |
| `input_ids` | 1 张 16×16 `R32G32B32A32_UINT` 提交纹理与它的 RTV；1 个回读堆缓冲；2 个上传堆顶点缓冲（COL 与 ROW 各 16 项）与 1 个上传堆索引缓冲（8 个 16 位索引）；1 个带输入汇编标志的根签名；1 份图形管线状态；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `input_ids_dxbc` | 与 `input_ids` 相同，管线状态的两段是 fxc 编的 DXBC |
| `input_step` | 2 张提交纹理（16×16 `R32G32B32A32_UINT` 与 16×16 `R32G32_UINT`）与各自的 RTV；2 个回读堆缓冲；2 个上传堆顶点缓冲（槽 0 一项、槽 1～6 各 16 项的一份）；1 个带输入汇编标志的根签名；1 份图形管线状态（两个渲染目标）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `input_gs` | 两套，各含：第一套 1 张 16×16 `R32G32B32A32_UINT` 提交纹理、1 个回读堆缓冲、2 个上传堆顶点缓冲、1 个根签名与 1 份带透传几何着色器的管线状态；第二套 2 张提交纹理（同 `input_step`）、2 个回读堆缓冲、2 个上传堆顶点缓冲、1 个根签名与 1 份带透传几何着色器的管线状态（两个渲染目标）；每套各 1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `input_formats` | 3 张 16×8 提交纹理（`R32G32B32A32_FLOAT`、`_UINT`、`_SINT`）与各自的 RTV；3 个回读堆缓冲；1 个上传堆顶点缓冲（94 个向量按元素字节数连续排开）；1 个带 1 个 32 位根常量与输入汇编标志的根签名；47 份图形管线状态（一类共用一套顶点与像素着色器）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表（三段录制共用） |
| `input_offsets` | 2 张提交纹理（16×16 `R32G32B32A32_UINT` 与 16×16 `R32G32_UINT`）与各自的 RTV；2 个回读堆缓冲；1 个上传堆顶点缓冲（4 条 16 字节的记录）；1 个带 1 个 32 位根常量与输入汇编标志的根签名；1 份图形管线状态（五个元素，两个渲染目标）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `input_unused` | 1 张 16×16 `R32G32B32A32_UINT` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（4 条 32 字节的记录）；1 个带输入汇编标志的根签名；1 份图形管线状态（三个元素，`EXTRA` 不被顶点段声明）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `input_missing` | 2 张 16×16 `R32G32B32A32_UINT` 提交纹理与各自的 RTV；2 个回读堆缓冲；1 个上传堆顶点缓冲（2 个顶点）；1 个带输入汇编标志的根签名；1 次图形管线状态的创建尝试（建成时录一次绘制并回读）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `input_unbound` | 1 张 16×16 `R32G32B32A32_UINT` 提交纹理与它的 RTV；1 个回读堆缓冲；2 个上传堆顶点缓冲（POS 的 3 项与 B 的 3 项）；1 个带 1 个 32 位根常量与输入汇编标志的根签名；1 份图形管线状态（两个元素在槽 0 与槽 2）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `input_oob` | 1 张 16×16 `R32G32B32A32_UINT` 提交纹理与它的 RTV；1 个回读堆缓冲；1 个上传堆顶点缓冲（2 个顶点）；1 个带输入汇编标志的根签名；1 份图形管线状态（元素在输入槽 1）；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `gsh_res` | 1 个 1.1 版根签名（四个描述符表根参数加一个静态采样器）与 1 份图形管线状态，建完即拆；不建描述符、纹理与渲染目标资源 |
| `gsh_ps_static` | 1 个着色器可见的视图堆（两格）；1 个自定义 L0 堆与其上 1 张 4×4 `R8G8B8A8_UNORM` 放置纹理；1 份默认堆原始 UAV 输出缓冲与 1 份回读缓冲（各 256 字节）；1 个 1.1 版根签名（一张两范围的表加一个静态采样器）；1 份图形管线状态；1 张 4×4 `R8G8B8A8_UNORM` 提交纹理（建立时为 `RENDER_TARGET` 状态）、它的 RTV 堆与 RTV；1 个直接队列、1 个直接命令分配器、1 张直接命令列表 |
| `gsh_pssv` | 11 台新设备（每项一台）、11 个 1.2 版空根签名与 11 次图形管线状态的创建尝试，建完即拆；`stencilref` 之前另调两次 `CheckFeatureSupport`；不建描述符与渲染目标资源 |
| `gsh_uav` | 2 个 1.1 版根签名（各一张 UAV 表）与 2 份图形管线状态，建完即拆；不建 UAV 资源与描述符 |
| `gsh_reject` | 2 台新设备（每项一台）、2 个根签名（1.2 版空、1.0 版一个根 CBV 可见性顶点）与 2 次图形管线状态的创建尝试，建完即拆 |
| `gsh_dxbc` | 1 个 1.2 版空根签名与 3 次图形管线状态的创建尝试（`vs_dxbc_ps_dxil` 在电脑上的 WARP 被运行时拒绝），建完即拆；不建描述符与渲染目标资源 |
| `cs_dxbc` | 2 个根签名（各一张 UAV 表，`cs_5_1` 的表在空间 1）、2 份计算管线状态、2 份原始 UAV 输出缓冲与 2 份回读缓冲、2 个计算命令队列/分配器/列表；不建纹理与自定义堆 |
| `present_factory` | 1 个 `IDXGIFactory4`（另 QueryInterface 出 `IDXGIFactory5`）、按 LUID 取到的 1 个适配器对象、该适配器的每个输出（及其 `IDXGIOutput3`、`IDXGIOutput4`）、1 个直接队列 |
| `present_create` | 1 个 `IDXGIFactory2`、1 个直接队列；16 个交换链（256×256，依次建拆，同一时刻只有一个）；每个缓冲的 `ID3D12Resource` 引用，打印后即释放 |
| `present_resize0` | 1 个 `IDXGIFactory2`、1 个直接队列；1 个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、2 个缓冲的交换链；缓冲 0 的 `ID3D12Resource` 引用，打印后即释放 |
| `present_frames` | 1 个 `IDXGIFactory2`、1 个直接队列、1 个直接命令分配器与 1 张直接命令列表；1 个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、2 个缓冲的交换链与它的 2 个 `RTV`；120 帧各一次执行与等待（栅栏与事件在每次执行之后释放） |
| `present_formats` | 与 `present_frames` 相同，四种格式各一套交换链与 `RTV`（依次建拆，同一时刻只有一个），每种 60 帧 |
| `present_interval` | 1 个 `IDXGIFactory2`、1 个直接队列、1 个直接命令分配器与 1 张直接命令列表；1 个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、3 个缓冲的交换链与它的 3 个 `RTV`；三种间隔各 60 帧 |
| `present_tearing` | 撕裂支持时：1 个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、2 个缓冲、带 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` 的交换链与它的 2 个 `RTV`，60 帧；不支持时不建交换链 |
| `present_resize` | 1 个 `IDXGIFactory2`、1 个直接队列、1 个直接命令分配器与 1 张直接命令列表；1 个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、2 个缓冲的交换链，改尺寸两次（每次先放掉、再按新缓冲重建 `RTV` 堆）；三段各 10 帧 |
| `present_loop` | 预热 4 次加 50 次建拆，每次一个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、2 个缓冲的交换链与它的 2 个 `RTV`，各呈现 1 帧；队列、分配器与列表整项共用一套 |
| `dflip_run` | 1 个 `IDXGIFactory2`、1 个直接队列、1 个直接命令分配器与 1 张直接命令列表；1 个 `B8G8R8A8_UNORM`、`FLIP_DISCARD`、3 个缓冲的交换链与它的 3 个 `RTV`；取到的 `IDXGISwapChain3` 与 `IDXGISwapChainMedia`；整项每帧一次执行与等待（栅栏与事件在每次执行之后释放），缺省呈现 20 秒 |
| `cache` | 两台 `11_0` 设备（第二台经 `d12p_gfx_renew_device` 换）；两个 `ID3D12Device1` 与两个库（一个空库、一个从文件建）；两份根签名（UAV 表 1.1 版、空根签名 1.2 版）；两份管线状态（`cs_table_typed`、`gfx_input_vs` 加 `gfx_color_ps`）；计算侧 1 个 UAV 缓冲、1 个回读缓冲与 1 个 1 描述符的着色器可见堆；图形侧 1 张 64×64 `R8G8B8A8_UNORM` 目标与它的 `RTV`、1 个回读缓冲、1 个上传堆顶点缓冲；两半各一套计算与图形命令队列、分配器与列表；`%TEMP%` 下 1 个固定文件 `d3d12probe_cache.pso` |
| `cache_lib_vinst` | 1 个 `ID3D12Device1` 与 1 个空库；1 张图形根签名（同 `-x12`）；四份带视图实例化的管线状态（`vinst_two`、`vinst_mask`、`vinst_gs`、`vinst_samelayer`，描述与 `-x12` 同名项逐字段相同），序列化到内存的一整份数据与从它建的新库各一个；取回的四份管线状态；四个形状各 1 张两层 64×64 `R8G8B8A8_UNORM` 目标与它的 `RTV`、回读缓冲（`vinst_mask` 三张），一套图形命令队列、分配器与列表 |
| `cache_lib_stage_mismatch` | 1 个 `ID3D12Device1` 与 1 个空库；两份根签名（同 `cache`）；带几何段与不带几何段的两份直接建的管线状态，载入取回的至多两份；两轮绘制各 1 张 64×64 `R8G8B8A8_UNORM` 目标与它的 `RTV`、1 个回读缓冲、1 个上传堆顶点缓冲与一套图形命令队列、分配器与列表 |
| `rpl_flat`、`rpl_layered_256` | 每项 1 台新的 `11_0` 设备；1 个 1.0 版根签名（像素可见的一张 UAV 表）；1 个直接队列、1 个直接命令分配器与 1 张直接命令列表；1 块 1024 字节的默认堆计数缓冲与它的原始 UAV、1 块 1024 字节的上传堆全零缓冲、1 块 1024 字节的回读缓冲；1 块 1 描述符的着色器可见视图堆；1 份没有渲染目标与深度模板的图形管线状态；项后全部释放 |

本组另有 1 个窗口与它的窗口类和背景刷，组开始时建、组结束时拆；`-present` 与 `-dflip` 各用自己的一份，两者的窗口类名不同。

## 判定

| 测试名 | 通过的条件 |
|---|---|
| `tex_fmt` | 42 次格式查询与 40 次多重采样查询都执行。`R8G8B8A8_UNORM` 的 `FORMAT_SUPPORT` 须含二维纹理（`0x20`）、渲染目标（`0x4000`）与采样（`0x200`）三位，且 `FORMAT_SUPPORT` 查询成功；其 4 采样的质量档不少于 1。其余格式的回答与质量档只打印，不判定。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP`，不判 |
| `tex_alloc` | 九种判定描述的大小都大于 0 且不是全 1，对齐都是 4 KiB（4096）、64 KiB（65536）或 4 MiB（4194304）之一。`small` 与 `small_rt` 两行只打印，不判定。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP`，不判 |
| `tex_create` | 九种判定的提交纹理都建出（`CreateCommittedResource` 返回成功且对象非空）。三个大尺寸的提交行与两行拷贝布局只打印。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP`，不判 |
| `tex_placed` | `D3D12_FEATURE_D3D12_OPTIONS` 查询成功。层级 2 时一个 `ALLOW_ALL_BUFFERS_AND_TEXTURES` 的堆建出，缓冲、普通纹理、渲染目标纹理与同偏移的别名纹理都建出。层级 1 时 `ALLOW_ONLY_BUFFERS`、`ALLOW_ONLY_NON_RT_DS_TEXTURES`、`ALLOW_ONLY_RT_DS_TEXTURES` 三个堆都建出，缓冲、普通纹理、渲染目标纹理与同偏移的别名纹理都建出。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP`，不判 |
| `tex_msaa` | 4 与 8 采样的 `R8G8B8A8_UNORM` 渲染目标纹理都建出。2 与 16 采样的质量档回答为 0 时建立须失败，回答不为 0 时建立须成功；质量档查询失败时无从判断，记失败。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP`，不判 |
| `tex_cpu` | `D3D12_FEATURE_ARCHITECTURE` 查询成功且 `UMA` 为 1 时执行：两个堆都建出，两张纹理都建出，`WriteToSubresource` 与 `ReadFromSubresource` 都成功，读回与写入的图样逐字节一致（`mismatch=0`）。架构查询失败或不是 UMA 时打 `SKIP`，不判。最高功能等级低于 `11_0` 或建不成设备时打 `SKIP`，不判 |
| `tex_cpu_shapes` | UMA 条件同 `tex_cpu`：两种页面属性、四种形状的堆与纹理都建出，每个子资源的 `WriteToSubresource` 与 `ReadFromSubresource` 都成功，各子资源 `mismatch` 都是 0。架构查询失败或不是 UMA、最高功能等级低于 `11_0` 或建不成设备时打 `SKIP`，不判 |
| `tex_loop` | 只打印，不判定：`n=200`、`committed` 与 `placed` 的建出次数、循环前后的句柄数与私有字节数。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP` |
| `tex_views` | 10 个带视图标志的纹理、4 个描述符堆与 20 个描述符都写入成功，13 个描述符的 `CopyDescriptorsSimple` 执行一次，`GetDeviceRemovedReason` 为 `S_OK`。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP`，不判 |
| `tex_minlod` | 纹理、缓冲、描述符、根签名与管线状态都建出，一次提交执行完成，八个读回值逐项与期望相符（混合色容差 2），`GetDeviceRemovedReason` 为 `S_OK`。架构查询失败或不是 UMA、最高功能等级低于 `11_0` 或建不成设备时打 `SKIP`，不判 |
| `tex_sampler` | 着色器可见的采样器堆建出，20 个固定的采样器都写入，`D3D12_FEATURE_SHADER_MODEL` 的最高模型为 6.7 且取到 `ID3D12Device11` 时第 21 个（整数边框色）也写入（否则该采样器打 `SKIP`，不影响本判定），两个静态采样器的根签名序列化与建立都成功，`GetDeviceRemovedReason` 为 `S_OK`。最高功能等级低于 `11_0`、等级查询失败或建不成设备时打 `SKIP`，不判 |
| `gfx_internal` | 设备建在 `11_0` 上；1.2 版空根签名建成；只有顶点着色器、三种缺省状态、`SampleMask` 为 0、点拓扑、没有渲染目标与深度、`SampleDesc` 为 1/0、`NodeMask` 为 1、没有输入布局的一份图形管线状态建成；建完 `GetDeviceRemovedReason` 为 `S_OK`。适配器最高只到核心级、给了 `-core` 或建不成设备时打 `SKIP`，不判 |
| `gfx_vs_ps` | 空根签名建成；顶点加常量颜色像素、一个 `R8G8B8A8_UNORM` 渲染目标、三角拓扑的一份建成，设备未移除。打 `SKIP` 的条件同上 |
| `gfx_input` | 带 `ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT` 标志的根签名建成；两元素输入布局的一份建成，设备未移除。打 `SKIP` 的条件同上 |
| `gfx_states` | 空根签名建成；`blend`、`raster`、`depth` 三份都建成，设备未移除。打 `SKIP` 的条件同上 |
| `gfx_reject` | 三项的根签名都建成，三项的管线状态创建都执行并打印 `hr` 与 `removed`。返回码不在本项判定：按"`gfx_reject` 各项的期望返回码"一表与适配器比对；设备被移除或按运行器换新设备都不算失败。打 `SKIP` 的条件同上 |
| `gfx_loop` | 预热之后 n 次建拆都建出（`ok` 等于 n），且第 10 次之后的各段读数里句柄数创新高的段至多一段（结果行 `grew` 至多一项；失败时 `TEST` 行写 `handles grew in <段数> segments after n=10 <各段>`）。第 10 次之前的增长、线程数、新线程与私有字节数只打印。打 `SKIP` 的条件同上 |
| `draw_clear` | 渲染目标、RTV、深度模板纹理与 DSV、回读缓冲、队列、分配器与列表都建出；整张、两个矩形与深度模板的四次清除都录进列表；关闭、执行与等待都成功；4096 个像素逐通道比对全符（`mismatch=0`）；执行之后 `GetDeviceRemovedReason` 为 `S_OK`。适配器最高只到核心级、给了 `-core` 或建不成设备时打 `SKIP`，不判 |
| `draw_tri` | 渲染目标、回读缓冲、顶点缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；判过的像素逐通道比对全符（`mismatch=0`）；设备未移除。左上象限是三角形颜色、其余是清除色；Y 方向翻转时判据失败。打 `SKIP` 的条件同上 |
| `draw_slots` | 渲染目标、两个顶点缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；判过的像素逐通道比对全符（`mismatch=0`）；设备未移除。右上象限是（64、191、0、255）、其余是清除色。打 `SKIP` 的条件同上 |
| `draw_index` | 渲染目标、回读缓冲、顶点与索引缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；判过的像素逐通道比对全符（`mismatch=0`）；设备未移除。左上四分之一与右下角是三角形颜色、其余是清除色。打 `SKIP` 的条件同上 |
| `draw_inst` | 渲染目标、回读缓冲、顶点与实例缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；判过的像素逐通道比对全符（`mismatch=0`）；设备未移除。左半与右半的两个四边形是实例子测试的颜色、其余是清除色。打 `SKIP` 的条件同上 |
| `draw_dyn` | 渲染目标、回读缓冲、顶点缓冲、带混合的根签名与管线状态都建出；关闭、执行与等待都成功；判过的像素逐通道比对全符（`mismatch=0`）；设备未移除。右上象限是常量颜色乘 0.5 的值，其余是清除色。视口、裁剪框或混合系数没生效时判据失败。打 `SKIP` 的条件同上 |
| `draw_depth` | 渲染目标、回读缓冲、深度模板纹理与两个 DSV、深度回读缓冲、顶点缓冲、根签名与管线状态都建出；两轮的关闭、执行与等待都成功；两轮的像素与深度逐项比对全符（`mismatch=0`、`depth_mismatch=0`）；设备未移除。第一轮只有左半着色，深度左半 0.25、右半 0.5；第二轮整张着色，深度右半仍是 0.5。深度测试或只读 DSV 的写入没生效时判据失败。打 `SKIP` 的条件同上 |
| `draw_stencil` | 渲染目标、回读缓冲、`D24_UNORM_S8_UINT` 深度模板纹理与 DSV、顶点缓冲、根签名与两份管线状态都建出；关闭、执行与等待都成功；判过的像素逐通道比对全符（`mismatch=0`）；设备未移除。左半是第二次绘制的颜色、右半是清除色。模板比较或模板写入没生效时判据失败。打 `SKIP` 的条件同上 |
| `draw_root` | 渲染目标、回读缓冲、顶点缓冲、带 4 个根常量与一张 SRV 表的图形根签名、管线状态、着色器可见的描述符堆与缓冲 SRV、空计算根签名与计算管线状态都建出；关闭、执行与等待都成功；判过的像素逐通道比对全符（`mismatch=0`）；设备未移除。左上四分之一与右下象限的左上四分之一都着色、其余是清除色。计算派发之后的重设或第二次绘制没生效时判据失败。打 `SKIP` 的条件同上 |
| `draw_tcopy` | 三例的源纹理、回读缓冲、队列、分配器与列表都建出；源纹理在 UMA 上写入后读回一致（`fill_mismatch=0`）；关闭、执行与等待都成功；方框内全部元素落在足迹内目的坐标处（`mismatch=0`）；设备未移除。源方框被计入缓冲偏移、目的坐标按字节计、BC 格式的末字节按纹素行算（回读缓冲是紧的，会被判越界跳过）或片距与足迹不符时判据失败。打 `SKIP` 的条件同上 |
| `draw_tcopy_bc` | 四种的纹理、两个缓冲、队列、分配器与列表都建出，足迹的 `TotalBytes` 不为 0；关闭、执行与等待都成功；全部块逐字节一致（`mismatch=0`）；设备未移除。驱动把足迹的 `PhysicalWidth` 当块数读时拷贝被跳过，读回为 0，判据失败。打 `SKIP` 的条件同上 |
| `draw_rcopy` | 源纹理、目的纹理与回读缓冲都建出；源纹理写入后读回一致；关闭、执行与等待都成功；四个子资源的全部元素比对全符（`mismatch=0`）；设备未移除。`CopyResource` 没有拷纹理（例如把纹理当缓冲跳过）或遗漏某一级 mip、某一层时判据失败。打 `SKIP` 的条件同上 |
| `draw_bundle_create` | 顶点缓冲、根签名与管线状态都建出；WARP 上 Bundle 分配器、Bundle 列表与关闭三步都返回 `S_OK`。不是 WARP 的适配器上只打印各步的 `hr`，不打印 `TEST`、不计入 `pass` 与 `fail`。打 `SKIP` 的条件同上 |
| `draw_loop` | 渲染目标、回读缓冲、顶点缓冲、根签名与管线状态都建出；两次预热与 200 次录制执行都成功（`ok=200`），句柄数不增长；最后一次绘制的像素逐通道比对全符（`mismatch=0`）；设备未移除。私有字节数只打印。打 `SKIP` 的条件同上 |
| `input_ids` | 渲染目标、回读缓冲、两个顶点缓冲、索引缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；256 个像素逐位比对全符（`mismatch=0`）：18 个写过的像素的 `uint4(SV_VertexID, SV_InstanceID, 1, 0)` 与 `ids_expect.out` 相同、其余 238 个像素为 0；设备未移除。`StartVertexLocation`、`BaseVertexLocation` 或 `StartInstanceLocation` 加进了系统值、索引或按实例取数算错时判据失败。打 `SKIP` 的条件同 `-draw` |
| `input_ids_dxbc` | 同 `input_ids`，顶点与像素两段换成 fxc 按 `vs_5_0`、`ps_5_0` 编的 DXBC。打 `SKIP` 的条件同上 |
| `input_step` | 两个渲染目标与各自的回读缓冲、顶点缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；两个渲染目标各 256 个像素逐位比对全符：第 i 个实例的六个元素号是 `5 + (i / 步进率)`（步进率 0 永不前进），与 `ids_expect.out` 的 `input_step` 一段相同、其余为 0；设备未移除。步进率 0、1、2、3、7 或 `0xffffffff` 的取数算错时判据失败。打 `SKIP` 的条件同 `-draw` |
| `input_gs` | 两份带透传几何着色器的管线状态都建成，三行运行行（第一份的 `rt=0` 与第二份的 `rt=0`、`rt=1`）都是 `judged=256 mismatch=0`，期望值与 `input_ids` 的第一次绘制、`input_step` 相同；设备未移除。本驱动建不成几何着色器或带几何段的管线状态时打 `SKIP` 并写 `reason=gs_pso`，WARP 上同一情况判 `FAIL`；打 `SKIP` 的其余条件同 `-draw` |
| `input_formats` | 3 个渲染目标与回读缓冲、顶点缓冲、根签名与 47 份管线状态都建出（`pso_ok=47/47`）；47 个格式的 `D3D12_FORMAT_SUPPORT1_IA_VERTEX_BUFFER` 位都为真（29、65、67 三个表外格式只打印）；关闭、执行与等待都成功；汇总行 `mismatch=0`：整数类逐位相同，浮点、UNORM、SNORM 的读数与期望位模式的差不超过 1 个 ULP（WARP 实测 `max_ulp=1`），`B8G8R8X8_UNORM` 的第四分量为 `0x3f800000`；WARP 上 85、86、115 三个格式的 6 个向量按观察值 `0,0,0,0x3f800000` 逐位判，非 WARP 的适配器按 `ia_expect_c.out` 的位模式判（双口径判据见"`-input` 的步骤"的判据表）；设备未移除。建不成 47 份之一时 WARP 判 `FAIL`、本驱动打 `SKIP`（`reason=pso item=<格式名>`） |
| `input_offsets` | 两个渲染目标与各自的回读缓冲、顶点缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；两个渲染目标各 256 个像素逐位比对全符：五个元素按各自的偏移读出、E 与 B 的四个字节位相同，步长 0 视图的 4 个顶点都读第 0 条记录，其余像素为 0；设备未移除。追加偏移算错或步长 0 没生效时判据失败。打 `SKIP` 的条件同 `-draw` |
| `input_unused` | 渲染目标、回读缓冲、顶点缓冲、根签名与管线状态都建出（布局里未被顶点段声明的 `EXTRA` 不妨碍建成）；关闭、执行与等待都成功；256 个像素逐位比对全符：第 0 行第 0～3 列是 (COLOR 第 v 号值、顶点号、1、0)、其余为 0，`EXTRA` 在偏移 8 的 `0xC0` 字节没有被读进；设备未移除。打 `SKIP` 的条件同 `-draw` |
| `input_missing` | 运行时建成时：两个渲染目标与回读缓冲、顶点缓冲、根签名与管线状态都建出，各 256 个像素全 0（两个缺失输入读出全 0），设备未移除；运行时拒绝时：判 `pso_hr=0x80070057`（`E_INVALIDARG`）与 `removed=0x00000000`，读数不判。拒绝是运行时的行为、与驱动无关，WARP 与开发板相同（驱动没有收到这份建管线调用）。建不成渲染目标或根签名时按前文的 `SKIP`/`FAIL` 取舍记 |
| `input_unbound` | 渲染目标、回读缓冲、两个顶点缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；256 个像素逐位比对全符：绑上的第 1 列是 (1.5、2.5、3.5、1.0)，不绑的第 0、2 列按双口径判（WARP 上第四分量 `0x3f800000`，非 WARP 的适配器四分量全 0，判据表见"`-input` 的步骤"），其余为 0；设备未移除。打 `SKIP` 的条件同 `-draw` |
| `input_oob` | 渲染目标、回读缓冲、顶点缓冲、根签名与管线状态都建出；关闭、执行与等待都成功；256 个像素比对全符：第 0 行第 0、1 列是缓冲里两个界内顶点的位模式（第四分量取缺省 1.0，全部适配器判四分量），第 2、3 列越界顶点按双口径判（WARP 上判四分量 `0,0,0,0x3f800000`；非 WARP 硬件适配器判前三个非缺失分量为 `0`，第四个缺失分量不计入 `mismatch` 并由运行行的 `oob_a` 记录观察值，判据表见"`-input` 的步骤"），其余 252 个像素全 0；设备未移除。打 `SKIP` 的条件同 `-draw` |
| `present_factory` | 只打印，不判定，不打印 `TEST`。建不成设备、适配器最高只到核心级或给了 `-core` 时打 `SKIP` |
| `present_create` | 窗口已建出；工厂与直接队列都建出；16 次 `CreateSwapChainForHwnd` 都返回 `S_OK`；每个交换链的每个缓冲 `GetBuffer` 都返回 `S_OK` 且对象非空。失败时原因写第一个不符的组合（格式、翻页模型、缓冲数）与返回值。打 `SKIP` 的条件同上 |
| `present_resize0` | 窗口已建出；工厂、直接队列与交换链都建出；`ResizeBuffers` 到 192×192 与改回 256×256 都返回 `S_OK`，每次之后缓冲 0 的 `GetBuffer` 返回 `S_OK` 且宽高与请求相同。打 `SKIP` 的条件同上 |
| `present_frames` | 窗口已建出；工厂、直接队列、分配器、列表与交换链都建出；120 帧的 `Present(1, 0)` 都返回 `S_OK`；之后窗口中心与方块中心两点的颜色与按最后一帧方块位置应有的颜色相比，每通道的差不超过 4（窗口中心落在方块内时按方块色判）。打 `SKIP` 的条件同 `present_create` |
| `present_formats` | 四种格式的交换链都建出，各 60 帧的 `Present(1, 0)` 都返回 `S_OK`，两点的颜色都在容差内（`R16G16B16A16_FLOAT` 8，其余 4）；四种都符为通过，原因写第一个不符的格式。打 `SKIP` 的条件同上 |
| `present_interval` | 3 个缓冲的交换链建出，三种间隔各 60 帧都返回 `S_OK`；间隔 1 的 `ratio_per_mille` 在 800～1250 之间；间隔 2 在 `window_on_adapter=1` 时须在 1600～2500 之间，在 `window_on_adapter=0` 时在 800～2500 之间（小于 1600 时打印 `treated_as_1=1`：运行时在不是窗口所在显示器的适配器上把间隔 2 当作 1 处理，这不由被测驱动决定）；间隔 0 只打印。取不到刷新周期（`EnumDisplaySettingsW` 失败或频率不大于 1）时打 `SKIP` 与 `reason=no_refresh`，不判。打 `SKIP` 的条件同上 |
| `present_tearing` | 撕裂支持时交换链建出，60 帧 `Present(0, DXGI_PRESENT_ALLOW_TEARING)` 都返回 `S_OK`；不支持时打 `SKIP` 与 `reason=no_tearing`，不判。打 `SKIP` 的条件同上 |
| `present_resize` | 交换链建出；两次 `ResizeBuffers` 都返回 `S_OK` 且之后缓冲 0 的 `GetBuffer` 返回 `S_OK`、宽高与请求相同；三段各 10 帧的 `Present(1, 0)` 都返回 `S_OK`；每段之后两点的颜色都在容差内。打 `SKIP` 的条件同上 |
| `present_loop` | 预热 4 次都建成并呈现成功；50 次建拆都建成、每次的 `Present(1, 0)` 都返回 `S_OK`（`ok=50`），且句柄数比循环前多出 6 个以内（x64 模拟层按线程持有的句柄：系统线程池在进程里一次性扩容两个工作线程，多 `Thread +3`、`Event +5`、`ALPC_Port -2`，见[测试](testing.md)的"x64 进程的句柄"一节；运行时在几十次呈现之间还会建一两个一次性对象；每次建拆泄漏一个会累积到 50）。私有字节数、两份类型表与差表只打印。打 `SKIP` 的条件同上 |
| `dflip_run` | 窗口已建出；工厂、直接队列、分配器、列表、交换链与 `RTV` 堆都建出；每一帧的 `Present(1, 0)` 都返回 `S_OK`；实际耗时达到 `-seconds` 的时长（缺省 20 秒）。每秒的统计行只打印，媒体接口的返回值与合成模式不判定；直接翻转不在本项判定。打 `SKIP` 的条件同 `present_create` |
| `cache` | 11 项 `D12P-CACHE` 都 `PASS`：空库建出；两份管线状态建出；两份都存进库；序列化写出非 0 字节并写进文件；从文件建库成功；两份取回都成功。`dispatch-readback` 的 `diff=0`，`-cache` 另要求 `ref=0`；`draw-readback` 的 `judged` 大于 0、`mismatch=0`，`-cache` 另要求 `ref=0`；`-second` 的 `ref` 写 `-`，不比对。`SKIP` 的条件同 `-gfx`（核心级或建不成设备），另有建库或文件失败时后续项 `reason=no_library`/`no_file`/`no_pso`/`no_shader`/`no_device`/`no_rs` |
| `cache_lib_stage_mismatch` | 去掉几何段的同名载入返回 `E_INVALIDARG`（按文档拒绝，两种适配器都收），或返回 `S_OK` 且取回的管线状态画出的结果满足 `draw_tri` 的期望、与同描述直接建的逐字节相同。原描述再载入返回 `S_OK`。`-second` 时 `SKIP reason=second_mode_loads_file_only` |
| `cache_lib_vinst` | 四种形状的 `store` 与 `load` 都返回 `S_OK`，各形状 `judged` 大于 0、`mismatch=0`：`vinst_two`、`vinst_gs` 与 `vinst_samelayer` 各判两层 8192 个像素，`vinst_mask` 以 `SetViewInstanceMask` 的 0、0x2、0x3 各画一轮、共判 24576 个像素。`ViewInstancingTier` 为 0 时四个形状各一行 `skip=view_instancing_tier` 与一行 `SKIP reason=view_instancing_tier`，不判；`-second` 时 `SKIP reason=second_mode_loads_file_only` |
| `rpl_flat`、`rpl_layered_256` | 读数写在 `INFO` 行；读回的 256 个计数都等于期望才记 `PASS`；建对象失败、命令列表 `Close` 失败、设备被移除（`GetDeviceRemovedReason` 不是 `S_OK`）、设备未被移除而栅栏、事件、`Signal`、`SetEventOnCompletion` 失败、等待没有成功、回读缓冲映射失败、计数与期望不同，都记 `FAIL` 并在判定行写出原因（设备被移除时为 `a<n> device removed: removed=0x… exec_wait=…`，计数不同时为 `a<n> counts differ from …: mismatch_layers=… layers_hit=…/256`）；`rpl_layered_256` 在设备不报层号能力时打 `SKIP`（见"`-rplayers` 的步骤"） |
| `share_caps` | 两项能力查询（`D3D12_FEATURE_D3D12_OPTIONS` 与 `D3D12_FEATURE_D3D12_OPTIONS4`）都成功；三项取值只打印、不判。适配器最高只到核心级、给了 `-core` 或建不成设备时打 `SKIP`，不判 |
| `share_heap` | 共享堆建出；两个放置缓冲、两份上传暂存都建出；图样的拷贝执行完成（`close_hr` 为 `S_OK` 且 `wait` 为 `WAIT_OBJECT_0`）；可继承的 NT 句柄取出；子进程起来了、限时内退出（退出码 0）且关键行 `PASS`（打开堆、放置、拷回与比对全过，`diff=0`）。打 `SKIP` 的条件同上 |
| `share_buffer` | 同 `share_heap`，对象是 65536 字节的提交缓冲。打 `SKIP` 的条件同上 |
| `share_tex_rt` | 同 `share_heap`，对象是 256×256 `B8G8R8A8_UNORM`、`ALLOW_RENDER_TARGET` 的提交纹理。打 `SKIP` 的条件同上 |
| `share_tex_uav` | 同 `share_heap`，对象是 256×256 `R8G8B8A8_UNORM`、`ALLOW_UNORDERED_ACCESS` 的提交纹理。打 `SKIP` 的条件同上 |
| `share_tex_mips` | 同 `share_tex_rt`，7 级 mip 各级图样（种子加子资源号）逐级读回比对全符。打 `SKIP` 的条件同上 |
| `share_tex_fmt` | 三例（`R10G10B10A2_UNORM`、`R16G16B16A16_FLOAT` 与 `R8_UNORM` 的 64×64）各自的子进程都通过；一例失败即 `FAIL`，原因写第一例的失败。`R16G16B16A16_FLOAT` 按位比较（逐字节相等即按位相等）。打 `SKIP` 的条件同上 |
| `share_tex_ds` | 四例（`D32_FLOAT`、`D16_UNORM`、`D24_UNORM_S8_UINT` 与 `D32_FLOAT_S8X24_UINT` 的 64×64）各自的父进程各步（建纹理、`DSV` 堆、清除执行完成、取句柄）都成功；子进程打开成功（`outcome=opened`）、逐平面读回全符（`bad=0`），反向写之后父进程的读回也全符（`bad=0`）；四例都过才 `PASS`，原因写第一例的失败。打 `SKIP` 的条件同上 |
| `share_tex_1d` | 同 `share_heap` 的链路，对象是 256×1×1 `R8G8B8A8_UNORM` 的提交纹理；子进程打开并读回，逐字节比对全符（`D12P-SHARECHILD share_tex_1d PASS step=all`）。打 `SKIP` 的条件同上 |
| `share_tex_3d` | 同 `share_tex_1d`，对象是 32×32×4 `R8G8B8A8_UNORM` 的提交纹理（子资源数按 mip 级数，深度不另分）。打 `SKIP` 的条件同上 |
| `share_tex_msaa` | 64×64、4 采样 `R8G8B8A8_UNORM` 渲染目标：父进程清除执行完成、取句柄；子进程打开成功（`outcome=opened`）且维度、采样数与格式与父进程相同，解算后首像素是 64/128/192/255（`bad=0`）。打 `SKIP` 的条件同上 |
| `share_cross_adapter` | 只记录、不判：两种堆属性的跨适配器堆、其上的 `ALLOW_CROSS_ADAPTER` 缓冲与行主序的 `ALLOW_CROSS_ADAPTER` 提交纹理各打一行 `hr`，本项恒 `PASS`、计入 `pass`。打 `SKIP` 的条件同上 |
| `share_rtpriv_tex64` | 仅带 `-rtpriv`：64×64 `R8G8B8A8_UNORM` 提交纹理建出、NT 句柄取出（`create_hr` 与 `handle_hr` 为 `S_OK`）。`D12P-RTPRIV` 行的读回结果只记录、不判。打 `SKIP` 的条件同上 |
| `share11_to_12_rt` | 仅带 `-d3d11`：D3D11 设备建出、纹理建出、`UpdateSubresource` 后事件查询完成（`wait11_status` 为 `S_OK`）、`CreateSharedHandle` 取出 NT 句柄、D3D12 打开并读回（`read_step` 为 `compare`），四象限图样逐像素比对全符（`diff=0`）。D3D11 一侧取不到时打 `SKIP` 与 `reason=no_d3d11`，不判 |
| `share11_to_12_mips` | 同 `share11_to_12_rt`，7 级 mip 各级图样（种子加子资源号）逐级读回比对全符。D3D11 设备不报 `ExtendedResourceSharing` 时打 `SKIP` 与 `reason=no_ext_resource_sharing`，不判 |
| `share11_to_12_nv12` | 同 `share11_to_12_rt`，对象是 256×256 `NV12`，两个平面读回比对全符。D3D11 设备不报 NV12 可共享时打 `SKIP` 与 `reason=nv12_not_shareable`，不判 |
| `share12_to_11_rt` | 仅带 `-d3d11`：D3D12 的共享提交纹理建出、写图样且队列完成、NT 句柄取出；D3D11 的 `OpenSharedResource1` 打开、暂存拷贝与逐级读回比对全符（`diff=0`）。D3D11 一侧取不到时打 `SKIP` 与 `reason=no_d3d11`，不判 |
| `share12_to_11_uav` | 同 `share12_to_11_rt`，对象与 `share_tex_uav` 同描述。先做环境门：4×4 同形状试开被运行时拒绝时打 `SKIP` 与 `reason=cross_api_open`（带试开的 `hr`），不判；门放行后照此判 |
| `share12_to_11_mips` | 同 `share12_to_11_rt`，对象与 `share_tex_mips` 同描述，7 级 mip 逐级比对。环境门同 `share12_to_11_uav` |
| `fence_child` | 两轮（cpu 与 queue）都过：每轮的共享栅栏与共享提交缓冲建出，两个可继承的 NT 句柄取出，子进程起来了、限时内退出（退出码 0）且关键行 `PASS`，父进程发 1 成功、栅栏在 5 秒内到 2（`completed=2`），共享缓冲的读回与子进程写的图样逐字节一致（`diff=0`）。cpu 轮发 1 经 `ID3D12Fence::Signal`，queue 轮经 `ID3D12CommandQueue::Signal`；一不过即 `FAIL`，原因写第一轮的失败。打 `SKIP` 的条件同 `-share`（适配器最高只到核心级、给了 `-core` 或建不成设备），不判 |
| `fence_11_to_12` | D3D11 的共享栅栏建出、NT 句柄取出、D3D12 的 `OpenSharedHandle` 打开成功；D3D12 队列的提交（`Wait(1)`、拷贝、完成栅栏的 `Signal(1)`）都成功；发 1 之前的 300 毫秒里完成事件未置位且完成栅栏值为 0（`early_wait` 为 `WAIT_TIMEOUT`、`early_value` 为 0）；D3D11 发 1 之后完成事件在 5 秒内置位（`late_wait` 为 `WAIT_OBJECT_0`），共享栅栏与完成栅栏的值都到 1，回读与图样逐字节一致（`diff=0`）。D3D11 一侧不可用时打 `SKIP` 与 `reason=no_d3d11_fence`，不判；打 `SKIP` 的条件同上 |
| `fence_12_to_11` | 同 `fence_11_to_12`，方向相反：D3D12 建共享栅栏、D3D11 经 `OpenSharedFence` 打开；D3D11 的 `Wait(1)` 之后的拷贝在 D3D12 发 1 之前不得已完成（`early_status` 为 `S_FALSE`），发 1 之后查询在 5 秒内完成（`late_status` 为 `S_OK`）、暂存读回与图样一致（`diff=0`）。发信号之前查询已完成时 `FAIL` 写 `step=early_complete`。打 `SKIP` 的条件同上 |
| `fence_cross_adapter` | 只记录、不判：带 `SHARED | SHARED_CROSS_ADAPTER` 标志的建栅栏 `hr` 与建成时的 `GetCompletedValue` 各打一行，本项恒 `PASS`、计入 `pass`。打 `SKIP` 的条件同上 |
| `on12_device` | 1 个直接队列、1 台 D3D11 设备与立即上下文（另有 `ID3D11Device1` 与 `ID3D11On12Device` 两个接口），每适配器建拆一次 |
| `on12_clear` | 1 张 256×256 `R8G8B8A8_UNORM` 提交纹理与它的 RTV、1 张同形状的暂存纹理、1 个事件查询；建完即拆 |
| `on12_wrapped` | 1 张 64×64 `B8G8R8A8_UNORM` 提交纹理与它的 D3D11 包装纹理、RTV，1 个回读堆缓冲，1 个直接命令分配器与 1 张命令列表；建完即拆 |
| `on12_draw` | 1 张 64×64 `R8G8B8A8_UNORM` 提交纹理与它的 RTV、1 个光栅化状态（不剔除）、1 对 DXBC 顶点与像素着色器、1 张暂存纹理、1 个事件查询；建完即拆 |
| `on12_compute` | 1 个 1024 字节的 UAV 缓冲与它的原始 UAV 视图、1 个同大小的暂存缓冲、1 份 DXBC 计算着色器、1 个事件查询；建完即拆 |
| `on12_query` | 1 个事件查询与 1 个时间戳不连续查询，建完即拆 |
| `-x12` 组 | 十一项 `TEST` 全 `PASS`，各运行行 `mismatch=0`、`removed=0x00000000`；逐项条件见"`-x12` 的步骤"的判据表 |
| `-adv` 组 | 各项 `TEST` 全 `PASS`，能力行的层级与读数按设备回答判；逐项条件见"`-adv` 的步骤"的判据表 |
| `-dbt` 组 | 各项 `TEST` 全 `PASS`，遮挡采样数与深度范围的读数按步骤表判；逐项条件见"`-dbt` 的步骤" |
| `-sfb` 组 | 按层级跳过：`SamplerFeedbackTier` 为 0 时十项都是 `SKIP reason=SamplerFeedbackTier=0`；不为 0 而可编程采样位置层级低于 1 时九项 `SKIP reason=ProgrammableSamplePositionsTier=<值>`；逐项条件见"`-sfb` 的步骤"的判据表 |
| `-etw` 组 | 各项 `TEST` 全 `PASS`，ETW 事件行与标记数据的判定见"`-etw` 的步骤" |
| `-tools` 组 | 各项 `TEST` 全 `PASS`，工具可视化读回的判定见"`-tools` 的步骤" |

- `-handletypes` 只打印本进程的句柄类型表，不判定，末行恒为 `RESULT pass=1 fail=0 exit=0`。
- `SKIP` 不计入 `RESULT` 的 `pass` 与 `fail`：建设备失败、核心级只收缓冲与适配器最高只到核心级都是被测结果。`-gfx` 与 `-draw` 整组打 `SKIP` 的行末写 `reason=core_level`；`-gsh` 整组打 `SKIP` 时按原因写 `reason=core_level` 或 `reason=no_uma`，建不成设备且不是核心级时行末只有建设备的 `hr`；`-pred` 另有 `pred_so` 的 `reason=so_statistics_heap`；`-istat` 的 `istat_incr` 在设备的 `ExecuteIndirectTier` 低于 1_1 时整项打 `SKIP` 并写 `reason=tier_1_1`；`-input` 的 `input_gs` 另有本驱动建不成几何段的 `reason=gs_pso`（同 `-gts` 的带几何段两项）；`-present` 另有 `present_tearing` 的 `reason=no_tearing` 与 `present_interval` 的 `reason=no_refresh`；`-dflip`、`-share` 与 `-sharefence` 的 `reason=core_level` 与 `-gfx` 相同，`-sharefence` 的两项互开另有取不到 D3D11 栅栏接口的 `reason=no_d3d11_fence`；`-share -d3d11` 的六项互开另有取不到 D3D11 一侧的 `reason=no_d3d11`、D3D11 设备不报 `ExtendedResourceSharing` 的 `reason=no_ext_resource_sharing`、不报 NV12 可共享的 `reason=nv12_not_shareable` 与运行时拒开扩展组合的 `reason=cross_api_open`；`-cache` 在建库、库文件或取回不成功时按原因写 `reason=no_library`、`reason=no_file`、`reason=no_pso`、`reason=no_shader`、`reason=no_device` 或 `reason=no_rs`；`-gsh` 各子测试的通过条件见"`-gsh` 的步骤"里的判定表。
- `-on12` 的六项在前一项失败时打 `SKIP` 与 `reason=<前一项名>`；运行器在两项之间换过 D3D12 设备时打 `SKIP` 与 `reason=device_renewed`；建不成 D3D11 一侧时 `on12_device` 判 `FAIL`，其余五项打 `SKIP` 与 `reason=on12_device`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/d3d12probe/d3d12probe.c` | `-tex`、`-gfx`、`-fl`、`-rplayers`、`-draw`、`-qry`、`-indir`、`-pred`、`-istat`、`-gts`、`-gsh`、`-present`、`-dflip`、`-x12`、`-adv`、`-dbt`、`-sfb`、`-etw`、`-tools`、`-share`、`-sharefence` 与 `-on12` 的参数解析（含 `-gfxloop`、`-seconds`、`-size`、`-t`、`-d3d11` 与内部的 `-sharechild`、`-sharefencechild`）、互斥与分派（共用辅助、设备枚举与用法说明已拆到 `d3d12probe_core.c`、`d3d12probe_device.c`、`d3d12probe_usage.c` 与 `d3d12probe_priv.h`） |
| `mesa/tests/d3d12probe/d3d12probe_x12.h` | `-x12` 的子测试与判定 |
| `mesa/tests/d3d12probe/d3d12probe_adv.h` | `-adv` 的子测试与判定 |
| `mesa/tests/d3d12probe/d3d12probe_dbt.h` | `-dbt` 的子测试与判定 |
| `mesa/tests/d3d12probe/d3d12probe_sfb.h` | `-sfb` 的子测试与判定 |
| `mesa/tests/d3d12probe/d3d12probe_etw.h` | `-etw` 的子测试与判定 |
| `mesa/tests/d3d12probe/d3d12probe_tools.h` | `-tools` 的子测试与判定 |
| `mesa/tests/d3d12probe/d3d12probe_tex.h` | `-tex` 的十五个子测试（随 `d3d12probe.c` 编译；`tex_minlod` 取 `d3d12probe_gsh_dxil.h` 的 `cs_tex_minlod` 容器） |
| `mesa/tests/d3d12probe/d3d12probe_gfx.h` | `-gfx` 的六个子测试与 `-gfx`、`-draw`、`-qry`、`-indir`、`-pred`、`-istat`、`-input`、`-gts`、`-gsh`、`-present` 共用的运行器（设备建在 `11_0` 上，随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_gfx_dxil.h` | 六份图形阶段着色器的 DXBC 容器 |
| `mesa/tests/d3d12probe/d3d12probe_gsh.h` | `-gsh` 的十三个子测试（六项计算着色器读写纹理、`cs_dxbc`、`gsh_ps_static` 一项绘制、五项只建图形管线状态）与架构检查（由 `d3d12probe_gfx.h` 的运行器运行，管线子测试用那里的建立与明细行函数，`gsh_ps_static` 自建渲染目标，管线状态与直接队列用 `d3d12probe_draw.h` 的建法，随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_gsh_dxil.h` | 六份 `-gsh` 计算着色器与十五份图形阶段着色器的 DXBC 容器（`gsh_ps_static` 的顶点段取 `d3d12probe_ebar_dxil.h` 的 `ebar_quad_vs`） |
| `mesa/tests/d3d12probe/d3d12probe_fl.h` | `-fl` 的查询、十三份管线状态与十六项绘制子测试（随 `d3d12probe.c` 编译；绘制项在同一适配器上另建 WARP 参照设备） |
| `mesa/tests/d3d12probe/d3d12probe_fl_dxil.h` | `-fl` 的着色器 DXBC 容器（逻辑运算、覆盖、UAV 写、按采样读与采样查询），由 `gen-pso-dxil.ps1 -Set fl` 生成 |
| `mesa/tests/d3d12probe/hlsl/fl_*.hlsl` | 上述着色器的源码（八份） |
| `mesa/tests/d3d12probe/d3d12probe_rpl.h` | `-rplayers` 的两项（随 `d3d12probe.c` 编译，在 `d3d12probe_fl.h` 之后包含：用它的 UAV 表根签名与 16×16 的视口） |
| `mesa/tests/d3d12probe/d3d12probe_rpl_dxil.h` | `-rplayers` 的三份图形阶段着色器的 DXBC 容器（`-Set rpl` 生成） |
| `mesa/tests/d3d12probe/hlsl/rpl_*.hlsl` | 上述着色器的源码（顶点两份、像素一份） |
| `mesa/tests/d3d12probe/d3d12probe_dxbc.h` | fxc 编的六份 DXBC 容器（`vs_5_0`、`ps_5_0`、`vs_5_1`、`ps_5_1`、`cs_5_0`、`cs_5_1`），给 `gsh_dxbc` 与 `cs_dxbc` 用 |
| `mesa/tests/d3d12probe/hlsl/gfx_*.hlsl` | 六份图形阶段着色器的源码（顶点两份、像素三份、几何一份） |
| `mesa/tests/d3d12probe/d3d12probe_draw.h` | `-draw` 的二十一个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_draw_dxil.h` | 逐实例偏移顶点着色器与两份系统值着色器的 DXBC 容器 |
| `mesa/tests/d3d12probe/hlsl/draw_*.hlsl` | 逐实例偏移顶点着色器与两份系统值着色器的源码（三份） |
| `mesa/tests/d3d12probe/d3d12probe_qry.h` | `-qry` 的四个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_qry_dxil.h` | 一份 64×1×1 计算着色器（`qry_stats_cs`）的 DXBC 容器 |
| `mesa/tests/d3d12probe/d3d12probe_indir.h` | `-indir` 的七个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_indir_dxil.h` | 一份计算着色器（`indir_args_cs`）与一对系统值着色器的 DXBC 容器 |
| `mesa/tests/d3d12probe/hlsl/indir_*.hlsl` | 三份 `-indir` 着色器的源码（计算一份、顶点与像素各一份） |
| `mesa/tests/d3d12probe/d3d12probe_pred.h` | `-pred` 的十三个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_pred_dxil.h` | 两份 `-pred` 计算着色器（`pred_value_cs`、`pred_so_cs`）的 DXBC 容器 |
| `mesa/tests/d3d12probe/hlsl/pred_*.hlsl` | 两份 `-pred` 计算着色器的源码 |
| `mesa/tests/d3d12probe/d3d12probe_istat.h` | `-istat` 的十一个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_istat_dxil.h` | 四份 `-istat` 顶点着色器、一份像素、一份几何与两份计算着色器的 DXBC 容器 |
| `mesa/tests/d3d12probe/hlsl/istat_*.hlsl` | 八份 `-istat` 着色器的源码（顶点四份、像素与几何各一份、计算两份） |
| `mesa/tests/d3d12probe/d3d12probe_input.h` | `-input` 的十个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_input_dxil.h` | 19 份 `-input` 图形阶段着色器（顶点十份、像素七份、透传几何两份）的 DXBC 容器 |
| `mesa/tests/d3d12probe/d3d12probe_input_dxbc.h` | fxc 编的两份 DXBC 容器（`vs_5_0`、`ps_5_0`，与 `-Set input` 的两份同一源码），给 `input_ids_dxbc` 用 |
| `mesa/tests/d3d12probe/hlsl/input_*.hlsl` | 19 份 `-input` 着色器的源码；`input_ids_vs` 与 `input_ids_ps` 两份由 dxc 与 fxc 各编一套 |
| `mesa/tests/d3d12probe/d3d12probe_gts.h` | `-gts` 的三十个子测试（其中流输出六项、未细分的补丁五项，随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_gts_dxil.h` | 六十五份几何、视口、裁剪、带邻接拓扑、细分、流输出与未细分的补丁着色器的 DXBC 容器 |
| `mesa/tests/d3d12probe/hlsl/gts_*.hlsl` | 六十五份 `-gts` 着色器的源码（顶点十二份、外壳二十三份、域十四份、像素八份、几何八份；`gts_tess_fxc_*` 四份按 SM 5.0 由 fxc 编，其余按 dxc 编）；`gts_clip` 的像素段用 `-gfx` 的 `gfx_color_ps`；流输出三项是 `gts_so_vs`、`gts_so_gs` 与 `gts_so_ds_ds`（`gts_so_vs` 也给 `gts_so_append` 与 `gts_so_norast` 用，`gts_so_gs` 也给 `gts_so_stats` 用）；带邻接拓扑一项是 `gts_adj_vs`、`gts_adj_line_gs` 与 `gts_adj_tri_gs`；未细分的补丁送几何段三项的几何段是 `gts_patch_gs`（`gts_patch_gs` 与 `gts_patch_indirect` 用）与 `gts_patch_tri_gs`（`gts_patch_gs_tri` 用），顶点段都用 `gts_adj_vs`，补丁直送流输出两项用 `gts_so_vs` |
| `mesa/tests/d3d12probe/hlsl/qry_stats_cs.hlsl` | `qry_stats` 计算着色器的源码 |
| `mesa/tests/d3d12probe/hlsl/cs_tex_*.hlsl`、`cs_null_desc.hlsl` | 六份 `-gsh` 计算着色器的源码 |
| `mesa/tests/d3d12probe/hlsl/gsh_*.hlsl` | 十五份图形阶段着色器的源码（顶点三份、像素十二份，其中 `gsh_ps_static` 是绘制一项的像素段）；`gsh_reject` 读渲染目标数组下标的一项用 `-gfx` 的 `gfx_rta_ps` |
| `mesa/tests/d3d12probe/hlsl/dxbc_*.hlsl` | 六份 DXBC 用例的源码，由 fxc 编 |
| `mesa/tests/d3d12probe/d3d12probe_present.h` | `-present` 的窗口、三个建立类子测试与六个呈现类子测试（经图形组的运行器运行），以及 `-dflip` 的全屏窗口与 `dflip_run`（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_share.h` | `-share` 的十二个子测试（带 `-rtpriv` 时另有 `share_rtpriv_tex64` 与经 D3DKMT 读回运行时私有数据的取样）与 `-sharechild` 的子进程（父进程的建、写、取句柄与子进程的打开、读回、比对；经图形组的运行器运行，随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_sharefence.h` | `-sharefence` 的四个子测试与 `-sharefencechild` 的子进程（fence_child 的父进程建栅栏与缓冲、发 1、等 2、读回与收割，子进程自建设备、等 1、写缓冲、信号 2；两项互开经 `LoadLibraryA` 取的 D3D11 `ID3D11Device5` / `ID3D11DeviceContext4` 在本进程内互发互等；经图形组的运行器运行，随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_on12.h` | `-on12` 的六个子测试、D3D11 一侧的建立与释放、三份 fxc 编出的 DXBC 容器（`on12_vs_5_0`、`on12_ps_5_0`、`on12_cs_5_0`）与它们的 HLSL 原文、生成命令（经图形组的运行器运行，随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/gen-pso-dxil.ps1` | 把 HLSL 编成容器并写头文件（`-Set gfx` 写图形阶段头文件，`-Set draw` 写 `-draw` 头文件，`-Set qry` 写 `-qry` 头文件，`-Set gts` 写 `-gts` 头文件，这一套同时要 `-Dxc` 与 `-Fxc`：五十份按 dxc 编、`gts_tess_fxc_*` 四份按 fxc 编，`-Set gsh` 写 `-gsh` 头文件，`-Set indir` 写 `-indir` 头文件，`-Set pred` 写 `-pred` 头文件，`-Set istat` 写 `-istat` 头文件，`-Set input` 写 `-input` 头文件，`-Set rpl` 写 `-rplayers` 头文件，`-Set dxbc` 与 `-Set inputdxbc` 用 `-Fxc` 给的 fxc 编 DXBC 容器，分别写 `d3d12probe_dxbc.h` 与 `d3d12probe_input_dxbc.h`）。不进入构建 |
| `mesa/tests/build-tests.ps1` | 构建登记（`-present` 与 `-dflip` 另链 `user32.lib` 与 `dwmapi.lib`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：电脑上的自测、开发板上的判据与验证记录。
