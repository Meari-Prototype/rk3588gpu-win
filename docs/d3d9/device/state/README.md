---
id: D9-DEV-STATE
title: 渲染与采样状态
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9StateConvert.h
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Unfilled.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c
  - mesa:src/gallium/drivers/panfrost/pan_shader.c
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Wrap.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9WrapGs.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FfVertex.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
---
# 渲染与采样状态

D3D9 设备的渲染状态、采样与纹理阶段状态、视口与裁剪：接收运行时下发的取值，存进设备对象，绘制时转成 gallium 的状态对象生效。

- 读者：改 D3D9 用户态驱动状态路径与绘制路径的开发者；排查画面状态问题的维护者。

## 职责

- 负责：设备函数表里的状态入口——渲染状态（`pfnSetRenderState`）、纹理阶段状态（`pfnSetTextureStageState`）、变换（`pfnSetTransform`）、视口（`pfnSetViewport`）、深度范围（`pfnSetZRange`）、裁剪矩形（`pfnSetScissorRect`）与材质灯光（`pfnSetMaterial`、`pfnSetLight` 一族）——的校验、存取与到 gallium 状态的转换。
- 不负责：着色器常量上传，归[常量与声明](../../shaders/constants/README.md)（`D9-SHD-CONST`）；D3D9 特有状态在着色器里的语义（Alpha 测试丢像素、用户裁剪面、雾、点精灵的坐标替换），归[D3D9 专有语义](../../shaders/semantics/README.md)（`D9-SHD-SEM`）；资源建毁与交帧，归[资源与传输](../../resources/README.md)（`D9-RES`）、[呈现与全屏](../../present/README.md)（`D9-PRES`）。

## 现状

绘制路径转换并绑定混合、光栅化、深度模板三个 gallium 状态对象（`D3D9CreateBlendState`、`D3D9CreateRasterizerState`、`D3D9CreateDepthStencilState`），加上视口、混合因子常量、模板参考值与采样掩码；只有裁剪矩形是设置时直调（`D3D9SetScissorRect` 调 `pipe_context::set_scissor_states`）。填充模式与深度偏移也在这里换算，换算收进纯判定头 `D3D9StateConvert.h` 并配了单测。

采样侧按 D3D9 语义真换算：`D3DTADDRESS_MIRRORONCE` 换算成 `MIRROR_CLAMP_TO_EDGE`，自定义边框色随 `CLAMP_TO_BORDER` 写进采样器描述字。panfrost 的采样器描述字无条件支持 mirror-clamp，边框色也写进描述字，与 Venus2（panvk 虚拟后端）没开 mirror-clamp 时的退化做法不同；D3D10/11 前端的 `Shader.cpp` 是同款换算。能力应答里 `TextureAddressCaps=0x0000003f`（六个位全 advertise）是 Windows 10 的 D3D9 运行时建设备的前置要求，缺 BORDER 与 MIRRORONCE 任一位运行时都会在建设备前拒绝，因此这两个取值必须按真语义工作。

## 渲染状态到 gallium 的映射

混合、光栅化、深度模板三个 gallium 状态对象缓存在设备对象上：绘制每帧按设备对象里的取值填缓存键，键相等复用上一次的对象，不等才重建并换下旧对象；绘制结束解绑，对象活到拆设备收回。取值到 gallium 的换算与三个缓存键（`BlendKey`、`RasterizerKey`、`DepthStencilKey`）都在纯判定头 `D3D9StateConvert.h`（SDK 取值与 gallium 取值都写死注明出处，`D3D9Draw.cpp` 用 `static_assert` 与真头对齐）。

| 渲染状态 | gallium 去向 | 说明 |
|---|---|---|
| `ALPHABLENDENABLE`、`SRCBLEND`、`DESTBLEND`、`BLENDOP` | `pipe_blend_state.rt[0]` 的 `blend_enable`、`rgb_src_factor`、`rgb_dst_factor`、`rgb_func` | `D3D9CreateBlendState`；未设过时按 D3D9 缺省 ONE/ZERO/ADD |
| `SEPARATEALPHABLENDENABLE`、`SRCBLENDALPHA`、`DESTBLENDALPHA`、`BLENDOPALPHA` | 同上 `alpha_*` 字段 | 独立 alpha 混合；不开时沿用 RGB 通道因子 |
| `D3DBLEND_BOTHSRCALPHA`、`BOTHINVSRCALPHA` | 展开成 `SRCALPHA`＋`INVSRCALPHA` 一对 | 组合因子 gallium 无单一对应，`BlendPairExpandBoth`。这两个取值同时决定源与目的两个因子，只在 `SRCBLEND` 上有意义；用在 `DESTBLEND`、`SRCBLENDALPHA`、`DESTBLENDALPHA` 上是参数无效，返回 `E_INVALIDARG` 并写设备、状态与取值（`DestBlendCaps` 也不报这两位） |
| `D3DBLEND_SRCCOLOR2`、`INVSRCCOLOR2` | `PIPE_BLENDFACTOR_SRC1_COLOR`、`PIPE_BLENDFACTOR_INV_SRC1_COLOR` | 双源混合，四个混合因子状态都收，见下面"双源混合"一节 |
| `BLENDFACTOR` | `pipe_blend_color` | `D3D9SetBlendColor` 绘制时设置；`D3DBLEND_(INV)BLENDFACTOR` 映射 `CONST_COLOR`（`INV_CONST_COLOR`） |
| `COLORWRITEENABLE`～`COLORWRITEENABLE3` | `rt[i].colormask` | 四位逐位映射 `PIPE_MASK_*`；不是双源混合时 `max_rt` 为 3（4 个渲染目标都描述），掩码不同时才开 `independent_blend_enable`（`BlendRtLayout`） [参考: src/gallium/include/pipe/p_state.h:383 的 `max_rt` 注释]。panfrost 只给前 `max_rt+1` 个目标算混合信息，其余目标按"不写"处理 [参考: src/gallium/drivers/panfrost/pan_cmdstream.c 的 `panfrost_create_blend_state`]：`max_rt` 留 0 时多渲染目标绘制只写第 0 个目标（开发板实测第 1 个目标读回清屏色 0x00404040） |
| `SHADEMODE` | `flatshade` | 只有 `FLAT` 平着色；`PHONG` 按 D3D9 口径退化为 GOURAUD [SDK: shared/d3d9types.h:215-217] |
| `CULLMODE` | `cull_face` | `CW` 剔除顺时针三角形（`PIPE_FACE_FRONT`）、`CCW` 剔除逆时针（`PIPE_FACE_BACK`）；本前端建状态 `front_ccw=0`，顺时针面即 FRONT。CW/CCW 的实际剔除效果板上没有探针相验证过 |
| `FILLMODE` | `fill_front`、`fill_back`（两面同值） | 前端不改写三角形绘制：三角形连同填充模式交给驱动。panfrost 的硬件没有填充模式字段，由驱动的多边形模式几何着色器把每个三角形展开成三条边（`WIREFRAME`）或三个点（`POINT`），见 [D3D10/11 渲染管线状态](../../../d3d-umd/pipeline/state/design.md#线框与点填充)；剔除在展开之前做，深度偏移按原三角形算一次、加在着色器里。软件屏由 draw 模块展开。点列表与线图元不受填充模式影响（`D3D9Unfilled.h`） |
| `ZENABLE`、`ZWRITEENABLE`、`ZFUNC` | `depth_enabled`、`depth_writemask`、`depth_func` | `ZENABLE` 不是 `D3DZB_FALSE` 即开深度测试。`D3DZB_USEW`（W 缓冲）收下并存原值，深度缓冲按 Z 工作，返回 `S_OK`：设备不报 `D3DPRASTERCAPS_WBUFFER`，W 缓冲是能力位控制的可选功能 [推断]；每个进程第一次写一行 `unsupported D3D9 W-buffer owner=d3d9-state reason=wbuffer-cap-not-advertised fallback=z-buffer state=7 value=2`。SDK 三个取值以外的值是参数无效，返回 `E_INVALIDARG` 并写设备、状态与取值。无深度面时深度测试不使能 |
| `STENCILENABLE`、`STENCILFUNC`、`STENCILFAIL`、`STENCILZFAIL`、`STENCILPASS`、`STENCILMASK`、`STENCILWRITEMASK` | `pipe_stencil_state.stencil[0]` | 正面；`STENCILREF` 经 `pipe_context::set_stencil_ref` 绘制时设置 |
| `TWOSIDEDSTENCILMODE`、`CCW_STENCILFUNC`、`CCW_STENCILFAIL`、`CCW_STENCILZFAIL`、`CCW_STENCILPASS` | `stencil[1]` | 双面模板的背面组，开双面时才填 |
| `ALPHATESTENABLE`、`ALPHAFUNC`、`ALPHAREF` | 写进 `pipe_depth_stencil_alpha_state` 的 `alpha_*`；实际丢弃判定在像素着色器尾段 | `ALPHATESTENABLE` 与 `ALPHAFUNC` 经 `AlphaTestEmulation` 换算进像素着色器翻译键，关闭、没设过的 0、枚举外与 ALWAYS 回永真（尾段编译为空）；键位段 `AlphaTestKeyBits` 变化触发重翻；`ALPHAREF` 经特殊常量槽 14 逐绘制现取，不触发重翻；语义归 `D9-SHD-SEM` |
| `DEPTHBIAS`、`SLOPESCALEDEPTHBIAS` | `offset_units`、`offset_scale`、`offset_tri` | DWORD 位型重解释成 float 直传（深度偏移只对三角形起效，`offset_tri` 非零才置位）。非有限位型（NaN 与无穷）按 0 处理、不置位：NaN 会原样进 TSD 的 `depth_units` [参考: src/gallium/drivers/panfrost/pan_cmdstream.c:866]。gallium 与 GL 的多边形偏移同单位直传 [参考: src/mesa/state_tracker/st_atom_rasterizer.c:161-162]，panfrost 对定点深度格式再乘 2 补最小可分辨值 [参考: src/gallium/drivers/panfrost/pan_cmdstream.c:419-430、:865-868] |
| `SCISSORTESTENABLE` | `rasterizer.scissor` | 门控裁剪矩形是否生效 |
| `LASTPIXEL` | `line_last_pixel` | |
| `POINTSIZE`、`POINTSIZE_MIN`、`POINTSIZE_MAX` | `point_size` | 换算收进纯判定头 `PointSizeToPipe`：DWORD 位型重解释成 float，0 与负数按缺省 1.0，MIN/MAX 各自收缩，min>max 后一个赢，非有限位型（NaN 与无穷）按缺省处理；缺省 1.0，大于 1 像素的点经几何着色器展开（`D3D9CreatePointPositionGs`） |
| `POINTSPRITEENABLE` | 大点几何着色器的角点坐标；小点走 `point_quad_rasterization`、`sprite_coord_enable` | 点内坐标替换的语义归 `D9-SHD-SEM`。几何着色器只声明并转发像素着色器实际消费的 varying：ps3 取 DCL 输入表，ps<3 取 nine 在实际声明位置记录的颜色与纹理坐标掩码（`D3D9PsInputUsages`，纯判定 `PsLegacyInputList`）；精灵使能时仅替换实际存在的 0～7 号纹理坐标，颜色、雾与启用的裁剪距离按原语义透传。已变换顶点（POSITIONT）的点由前端生成的顶点着色器供 varying，它按同一张输入清单输出，见下面"已变换顶点（POSITIONT）"一节 |
| `MULTISAMPLEMASK` | `pipe_context::set_sample_mask` | 绘制时设置 |
| `WRAP0`～`WRAP15` | 绘制时绑定的几何着色器 | 坐标环绕：取值的低 4 位是第 n 组纹理坐标要环绕的分量，见下面"坐标环绕"一节 |
| `SRGBWRITEENABLE` | 帧缓冲绑定时渲染目标换 sRGB 视图格式 | BOOL 语义任意非零按 TRUE（`SrgbWriteEnable`），`D3D9BindFramebuffer` 里 `util_format_srgb` 换 sRGB 变体，无变体按线性写并记一次原因行；本状态不进三个缓存键（键字段集合不含它），sRGB 读写的完整口径归 `D9-SHD-SEM` |

视口与深度范围（`pfnSetViewport`、`pfnSetZRange`）在绘制时转成 `pipe_viewport_state`：算式收进纯判定头 `ViewportToPipe`，像素中心在整数坐标加 0.5，Y 翻转，Z 按 `MinZ`/`MaxZ` 缩放，`Width`/`Height`/`MaxZ` 为 0 按"没设过"收 1。裁剪矩形（`pfnSetScissorRect`）是唯一设置时直调的状态入口。

### 渲染目标与深度模板面的绑定

帧缓冲最多绑 4 个渲染目标（设备对象 `render_targets[4]`，D3D9 的 Simultaneous Render Targets 上限），绘制时逐个转成 `pipe_framebuffer_state` 的 `cbufs[i]`；尺寸与目标 0 不同的渲染目标跳过不绑。深度模板面不小于渲染目标才绑进 `zsbuf`；小于时 gallium 不接受，该面不绑，深度与模板测试随之失效，按"拒绝要写原因"记一次（对象、尺寸与目标尺寸）。

多渲染目标要三处都对上：像素着色器的 `oC1`～`oC3` 由 nine 译成 `TGSI_SEMANTIC_COLOR` 1～3（落到 `FRAG_RESULT_DATA1`～`3`），帧缓冲绑上 `cbufs[1]`～`[3]`，混合状态的 `max_rt` 为 3。混合状态少描述的目标在 panfrost 上不写，`Clear` 照样清得到（清除不经混合），因此症状是第 1 个目标只剩清屏色。

### 双源混合

四个混合因子状态（`SRCBLEND`、`DESTBLEND`、`SRCBLENDALPHA`、`DESTBLENDALPHA`）取 `D3DBLEND_SRCCOLOR2` 或 `INVSRCCOLOR2` 时，混合读像素着色器的第二个颜色输出 `oC1`：用在颜色因子上取它的 RGB，用在 alpha 因子上取它的 alpha。能力应答的 `SrcBlendCaps` 与 `DestBlendCaps` 都报 `D3DPBLENDCAPS_SRCCOLOR2` 与 `D3DPBLENDCAPS_INVSRCCOLOR2`（`D3D9Adapter.cpp` 的 `D3D9FillCaps`）。

- 取值的处置在纯判定头 `D3D9StateConvert.h` 的 `RenderStateValueCheck`，换算只在 `BlendFactorToPipe` 一处。
- 混合开着且生效的四个因子里有这两个取值时才算双源混合（`BlendUsesDualSource`）。生效的因子由 `BlendResolveFactors` 给出：没设过的按缺省 ONE/ZERO，`BOTHSRCALPHA` 族先展开，独立 alpha 混合没开时 alpha 因子跟随颜色因子。
- 双源混合时混合状态只描述第 0 个渲染目标（`max_rt` 为 0，不开独立混合，`BlendRtLayout`）：`oC1` 此时是第 0 个目标的第二个混合源，不是第 1 个目标的颜色；panfrost 的屏只允许 1 个渲染目标做双源混合 [参考: src/gallium/drivers/panfrost/pan_screen.c 的 `max_dual_source_render_targets`]。帧缓冲同时绑着第 1～3 个目标时它们仍然绑定、不写入（D3D9Ex 没有定义双源混合与多渲染目标同用时的行为 [推断]），每个进程第一次写一行 `limited D3D9 dual-source blend owner=d3d9-draw reason=dual-source-blend-writes-render-target-0-only fallback=skip-writes-to-render-targets-1-3 device=… rt1=… rt2=… rt3=… src=… dest=… src_alpha=… dest_alpha=… separate_alpha=…`。
- 像素着色器不改。nine 把 `oC1` 译成 `TGSI_SEMANTIC_COLOR` 1（`D3D9NineShader.c` 的 `D3DSPR_COLOROUT` 分支），着色器按 TGSI 交给 panfrost；`tgsi_to_nir` 把它落成 `FRAG_RESULT_DATA1` [参考: src/gallium/auxiliary/nir/tgsi_to_nir.c 的 `TGSI_SEMANTIC_COLOR` 分支]。panfrost 对写了 `FRAG_RESULT_DATA1` 的 TGSI 像素着色器按绑定的混合状态选变体：第 0 个目标开着混合且因子读第二个源时，编译的变体把 `DATA1` 改成 `DATA0` 加 `dual_source_blend_index = 1`（`pan_shader.c` 的 `panfrost_build_fs_key`、`panfrost_nir_lower_tgsi_dual_src`）；混合状态换了由 `panfrost_bind_blend_state` 重选变体，与绑定混合状态和绑定像素着色器的先后无关。

### 坐标环绕

`WRAPn` 的低 4 位（`D3DWRAPCOORD_0`～`3`）对第 n 组纹理坐标的 x、y、z、w 分量生效：`WRAP0`～`7` 对应第 0～7 组纹理坐标，`WRAP8`～`15` 给 vs_3_0 以上 `TEXCOORD` 用途的属性 [SDK: shared/d3d9types.h:382-389、:442-449、:475-483]。像素着色器一侧，ps_3_0 按 `TEXCOORD` 用途的用途号对应，ps_3_0 以前按 `tn` 的 n 对应。D3D9 没有表示"不支持坐标环绕"的能力位，驱动必须实现。

打开的分量把取值看成周长为 1 的环上的位置，图元内部沿两个顶点之间较短的一段插值。做法：每个线段或三角形以第 0 个顶点为准，其余顶点该分量与它的差大于 0.5 时减 1，小于 -0.5 时加 1，再交光栅化；差恰为 0.5 或 -0.5 时不改 [推断]。电脑实测（NVIDIA 原生 D3D9，探针 `-states` 的环绕相）：4×1 纹理四列依次红、绿、蓝、黄，点采样、`ADDRESSU=WRAP`，左侧两个顶点 u=0.8、右侧顶点 u=0.2，`WRAP0=D3DWRAPCOORD_0` 时读回左黄右红（u 从 0.8 经 1.0 到 1.2），不设时是蓝与绿；上面的做法对这组输入给出同样的结果。

光栅化硬件没有这项功能，由几何着色器逐图元换算：

| 环节 | 位置 | 行为 |
|---|---|---|
| 存值 | `D3D9State.cpp` 的 `D3D9SetRenderState` | 收下存原值，返回 `S_OK`；同时更新设备对象的 `wrap_states_set`（16 个状态里有没有非零的分量掩码）。低 4 位以外的位 SDK 没有定义，掩码只取低 4 位，每个进程第一次写一行 `D3D9 coordinate wrapping owner=d3d9-state reason=wrap-value-has-bits-outside-d3dwrapcoord-0-3 fallback=use-low-4-bits device=… state=… value=…` |
| 判定 | 纯判定头 `D3D9Wrap.h` | 取值到分量掩码（`WrapValueMask`）、像素着色器的一项输入到它的掩码（`WrapInputMask`）、图元要不要经几何着色器（`WrapNeedsGs`）、参考换算（`WrapReference`）、几何着色器的缓存键与选槽（`WrapGsKey` 一族） |
| 生成 | `D3D9WrapGs.h` 的 `WrapGsBuild` | 只按键生成 TGSI：输入是线段或三角形，输出同样的图元；位置与打开的裁剪距离原样转发，键里每项 varying 原样转发，掩码非零的分量换算后转发 |
| 绑定 | `D3D9Draw.cpp` 的 `D3D9GetWrapGs`、`D3D9DrawDiffuse` | 见下面的绑定条件 |

绑定条件（三项都成立才绑）：

- `wrap_states_set` 为真。为假时绘制路径只多判这一个布尔量，几何着色器阶段与没有坐标环绕时相同（不是大点展开就绑空）。
- 这次绘制的图元是线段或三角形（`D3D9DrawPrimVertices`，规则在 `D3D9Unfilled.h` 的 `WrapPrimVertices`）。点只有一个顶点，不换算；大点展开仍用它自己的几何着色器。坐标环绕几何着色器绑在驱动展开线框与点填充之前：线框的三角形按三角形换算，驱动随后把它输出的三角形展开成边，边上的纹理坐标与实心画这个三角形时相同 [推断]（D3D9 文档按图元的顶点定义坐标环绕，没有单独写线框）；点填充的三角形按点处理，不换算。
- 像素着色器实际读的输入里至少有一项的掩码非零。状态设了而像素着色器不读那一组纹理坐标时不绑。

转发的 varying 清单就是像素着色器实际读的输入，与大点几何着色器共用一份（`D3D9GsForwardedInputs`，取自 `D3D9PsInputUsages`）：ps_3_0 取 DCL 输入表，ps_3_0 以前取颜色与纹理坐标掩码，开雾时多一项雾；位置与点大小不在清单里；语义按 nine 的规则换成 TGSI 语义。颜色、雾与裁剪距离原样转发。

几何着色器按键缓存在设备对象上（`wrap_gs`、`wrap_gs_keys`）：

- 键（`WrapGsKey`）：图元的顶点数（2 或 3）、用户裁剪面掩码（`CLIPPLANEENABLE` 的低 8 位）、转发的每项 varying 的 TGSI 语义名、序号与分量掩码。生成器只读键，键相等生成的程序相同。
- 32 槽。命中直接用；未命中先占空槽，都占满时轮转覆盖最旧的一槽（先解绑再删）。与 POSITIONT 辅助顶点着色器的缓存同一做法：panfrost 每建一份着色器 CSO 都要编译，不能每次绘制新建。
- 对象活到拆设备，`D3D9DestroyDrawState` 先解绑再逐槽删除。绘制结束只解绑。

日志：

- 每个进程第一次新建时写一行：`d3d9ddi: coordinate wrap GS created: object=… key=0x… ps=… prim_vertices=2|3 varyings=<n> wrapped=<语义名>.<序号>:0x<掩码>[,…] clip_planes=0x…`。`wrapped` 列出掩码非零的各项，语义名是 TGSI 的编号（19 是 `TEXCOORD`，5 是 `GENERIC`）。
- 打开 `RK_UMD_D3D9_TIMING=1` 时，每次新建另写一行 `d3d9 shader new #n: stage=GS object=… reason=wrap-gs key=0x… old_key=…`（与其它着色器对象的新建行同一格式，`old_key` 是被覆盖的那一槽的键）。
- 像素着色器的某项输入没有对应的 TGSI 语义，或几何着色器无法建立时，这次绘制不做坐标环绕、仍然绘制，每个进程第一次写一行 `limited D3D9 coordinate wrapping owner=d3d9-draw reason=ps-input-list-not-forwardable|wrap-gs-creation-failed fallback=draw-without-wrap …`，带设备、像素着色器与键的各字段。

### 状态块

`pfnStateSet` 是未实现桩，运行时在本驱动上不调用它：

- `D3DDDIARG_STATESET` 三种状态块类型各自要记录的状态清单都注明只用于纯设备（"in pure device mode"） [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/d3dumddi/ns-d3dumddi-_d3dddiarg_stateset]。
- 驱动支持顶点着色器 2.0 以上时，运行时对硬件顶点处理使用固定功能转换器；用了转换器，纯设备即关闭，应用要求纯设备时运行时建的也是 HAL 设备 [网页: https://learn.microsoft.com/windows-hardware/drivers/display/converting-the-direct3d-fixed-function-state]。本驱动报 3.0。
- 因此运行时自己保存与重放状态块，重放时经 `pfnSetRenderState` 等普通的状态入口交给驱动 [推断]。开发板实测：历次 D3D9 程序的日志里没有 `unsupported StateSet` 一行。

### 已变换顶点（POSITIONT）

顶点声明带 `POSITIONT`（FVF 的 `XYZRHW`）时顶点不经顶点处理：前端自己生成顶点着色器，只把屏幕坐标换回裁剪空间，其余输入按像素着色器实际读的用途从声明里取来原样输出（`D3D9CreatePositionTPsInputFixedFunctionVs`）。输入清单与大点几何着色器共用 `D3D9PsInputUsages`：ps3 取 DCL 输入表，ps<3 取颜色与纹理坐标掩码。ps<3 没有 DCL 输入表，只看输入表时顶点着色器只输出位置，像素着色器读到的颜色是 0——开发板实测 `-states` 点精灵相（`XYZRHW|DIFFUSE|TEX1`，固定功能"纹理色乘顶点色"）四点读回全 0。

四种情形用这个顶点着色器：

- 运行时经 `DrawPrimitive2` 交已变换顶点（`DrawPrimitiveUP` 在接口档 0x4002 下也经过这个入口）。
- 设备上没有顶点着色器、像素着色器是应用给的。
- 设备上还留着运行时代转的固定功能顶点着色器，而声明是 `POSITIONT`：运行时切到已变换顶点时不一定换下先前的顶点着色器。电脑上截 NVIDIA 驱动收到的调用，`-states` 点精灵相绘制前没有 `SetVertexShaderFunc`，设备上还是上一相处理 `XYZ` 顶点的着色器，NVIDIA 照样画对（电脑实测）。这种情况不再按旧顶点着色器取点大小。
- 设备上没有顶点着色器，像素着色器是运行时转出的 `$FF` 着色器（已翻译），声明带 `POSITIONT`。运行时在接口档 0x4002 下把固定功能转成着色器交给驱动，但已变换顶点不经顶点处理，运行时只交像素着色器、不交顶点着色器。开发板实测：TrackMania 第一帧前的一笔绘制 `vs=00000000`，像素着色器是 `$FF`，声明是 `POSITIONT` + `COLOR0` + `TEXCOORD0` + `TEXCOORD1`。只认漫反射单项或纹理坐标 0 单项的两条旧路径排在前面，形态更宽的声明落到这一条。

第四种情形按固定功能的规则补两项输入（判定在纯判定头 `D3D9FfVertex.h`）：

- 声明里没有像素着色器要读的颜色时：缺漫反射（`COLOR0`）取不透明白色，缺镜面（`COLOR1`）取 0。与 Gallium Nine 的 `nine_ff.c` 中 `color0in_one`、`color1in_zero` 两个键同义。
- 顶点雾：`FOGENABLE` 非 0、`FOGTABLEMODE` 为 `D3DFOG_NONE`、像素着色器低于 3.0 时由顶点给雾。已变换顶点的雾因子取镜面颜色的 alpha（夹到 0～1），写进 `GENERIC 16` 输出；声明没有镜面时取 0。与翻译器给运行时 `$FF` 顶点着色器的处理同一口径。

第四种情形每个进程第一次生成时写一行：

```
d3d9ddi: runtime fixed-function draw on transformed vertices: generated POSITIONT VS ps=… decl=… vs_inputs=<n> color0_in_decl=0|1 fog_from_specular=0|1 primitive=… vertices=… indexed=0|1
```

大点几何着色器的日志行 `point GS draw #n … vs=positiont vs_inputs=N` 说明用的是这个顶点着色器与它的输入个数（位置加像素着色器读的各项）；`vs=translated` 是运行时或应用给的顶点着色器。

### 线框的边落在哪一行像素

D3D9 的像素中心在整数屏幕坐标上（像素 (x,y) 的中心是 (x,y)），视口换算给 gallium 时平移补半像素（`ViewportToPipe`）。坐标为 .5 的顶点因此正好落在两行（列）像素的分界上：实心三角形由左上规则决定归属，没有歧义；线框转成的线却正压在分界上，亮上一行还是下一行取决于实现对菱形顶角或线矩形边沿的归属，不同实现可以不同，D3D9 对这种情形没有规定 [推断]。电脑上 WARP 与 NVIDIA 对 y=180.5 的水平边都亮 180 行（电脑实测）；开发板上 180 行是底色（开发板实测）。

前端不改线的坐标：分界上的线亮哪一行不是 D3D9 应用能依赖的行为。探针 `-states` 的线框相因此把底边放在 y=180.0（线穿过像素中心），并打一行诊断列，记下 x=128 上 176～184 行的读回，见 [d3d9probe](../../testing/d3d9probe/README.md)。

线框与点填充展开不出来时由 panfrost 按实心画并写原因：几何着色器模拟关着（`RK_GS=0`）时写 `panfrost: fill mode <LINE 或 POINT> not applied, triangles drawn solid: geometry shader emulation is off (RK_GS=0)`，无法创建展开用的几何着色器时，同一行头接 `the polygon mode geometry shader from the vertex shader was not created (<原因>)`。

### 未转换的渲染状态

| 状态 | 处置 |
|---|---|
| 细分族：`PATCHEDGESTYLE`、`POSITIONDEGREE`、`NORMALDEGREE`、`MINTESSELLATIONLEVEL`、`MAXTESSELLATIONLEVEL`、`ADAPTIVETESS_X/Y/Z/W`、`PATCHSEGMENTS`、`ENABLEADAPTIVETESSELLATION`、`DELETERTPATCH` | 无硬件细分路径；缺省取值放行，其余记一次原因后忽略。开发板实测 `PATCHSEGMENTS`(164)=0x00000000 |
| `DITHERENABLE`、`MULTISAMPLEANTIALIAS`、`ANTIALIASEDLINEENABLE` | 无对应实现，记一次降级原因后按无抖动/保持 MSAA/无抗锯齿线画 |
| `LINEPATTERN`、`ZVISIBLE`、`EDGEANTIALIAS`、`COLORKEYENABLE`、`OLDALPHABLENDENABLE`、`ZBIAS`、`TRANSLUCENTSORTINDEPENDENT`、`COLORKEYBLENDENABLE` | 旧光栅效果，非零记一次原因后忽略 |
| DDI 槽 196、197（`DEPTHBIAS` 与 `WRAP8` 之间） | 运行时建状态块会恢复的无定义槽，忽略并记一行；开发板实测 0xffffffff [SDK: um/d3dumddi.h:210-211 的枚举空档] |
| `STIPPLEPATTERN00`～`31` | 旧点画行，直通存取 |
| `SPECULARENABLE`、`TEXTUREFACTOR`、`CLIPPING`、`LIGHTING`、`AMBIENT`、雾族、材质源、`VERTEXBLEND`、`POINTSCALE_*`、`TWEENFACTOR` 等 | 运行时代转的固定功能着色器经常量槽取用，见[固定功能](../fixed-function/README.md)（`D9-DEV-FF`）；雾与裁剪面在着色器里的语义归 `D9-SHD-SEM` |
| `SCENECAPTURE`、`SOFTWAREVERTEXPROCESSING`、`DEBUGMONITORTOKEN` | 运行时元数据，存取不转换 |
| `CLIPPLANEENABLE` | 低 8 位掩码经 `ClipPlaneMaskToPipe` 换算进光栅化状态键与 `pipe_rasterizer_state.clip_plane_enable`（panfrost 按它注入片元裁剪丢弃），同时作裁剪面掩码进顶点着色器翻译的状态键，两处变化都触发重建（`D3D9FillRasterizerKey`、`D3D9CreateRasterizerState`），语义归 `D9-SHD-SEM` |
| 其余未分类槽位 | `E_NOTIMPL`，按槽位记一次原因后只计数 |

## 纹理阶段状态（采样）到 gallium 的映射

`pfnSetTextureStageState` 校验后存进设备的纹理阶段状态数组；绘制时按阶段转成 `pipe_sampler_state`（`D3D9FillSamplerState`）。换算函数收在纯判定头 `D3D9StateConvert.h` 的采样段，`D3D9Draw.cpp` 用 `static_assert` 与 SDK 头和 gallium 头逐组对齐：

| 纹理阶段状态 | gallium 去向 | 说明 |
|---|---|---|
| `ADDRESSU`/`ADDRESSV`/`ADDRESSW` | `wrap_s`/`wrap_t`/`wrap_r` | 五个取值按 D3D9 语义真换算：`WRAP`→`REPEAT`、`MIRROR`→`MIRROR_REPEAT`、`CLAMP`→`CLAMP_TO_EDGE`、`BORDER`→`CLAMP_TO_BORDER`（配 `BORDERCOLOR`）、`MIRRORONCE`→`MIRROR_CLAMP_TO_EDGE`；校验只收 1～5，枚举外回 `E_INVALIDARG`（`TextureAddressToPipe`，`D3D9State.cpp` 的 `D3DDDITSS_ADDRESS*` 分支） |
| `MINFILTER`/`MAGFILTER`/`MIPFILTER` | `min_img_filter`/`mag_img_filter`/`min_mip_filter` | `POINT`→`NEAREST`、`LINEAR` 与 `ANISOTROPIC`→`LINEAR`；mip 半边 `NONE`→`MIPFILTER_NONE`。`PYRAMIDALQUAD`/`GAUSSIANQUAD` 没在能力位里 advertise（`TextureFilterCaps=0x07030700`，见 `D3D9Adapter.cpp` 的 `D3D9FillCaps`），校验回 `E_NOTIMPL` 写原因 |
| `MAXANISOTROPY` | `max_anisotropy` | MIN/MAG 任一为 `ANISOTROPIC` 时收进 1～16，上限与能力应答的 `MaxAnisotropy=16` 一致（`SamplerAnisotropyToPipe`；panfrost 屏报 `max_texture_anisotropy=16` [参考: src/gallium/drivers/panfrost/pan_screen.c:1000]） |
| `MIPMAPLODBIAS` | `lod_bias` | DWORD 位型重解释成 float 直传；参考实现的取 4 取样私有标记（FourCC `'GET4'`）按 0 偏移处理、另经 `Fetch4Requested` 进着色器状态键；非有限位型（NaN 与无穷）按 0，不进采样器描述字（`SamplerLodBias`） [参考: src/gallium/drivers/panfrost/pan_cmdstream.c:216] |
| `MAXMIPLEVEL` | 采样视图的 `first_level`/`last_level` | SDK 语义"所用最大贴图（最高分辨率）那一级"的 LOD 索引，0 是最大 [SDK: shared/d3d9types.h:533]，两种情形：mip 过滤 `LINEAR`（三线性）时视图从该级到纹理最后一级（不再按它钳末级）；mip 过滤 `NONE` 只取基级、`POINT`（与枚举外）维持单级视图（设了 `MAXMIPLEVEL` 停在那级，没设时按全程最近选级）；级次超界收到最后一级（`SamplerViewFirstLevel`、`SamplerViewLastLevel`） |
| `BORDERCOLOR` | `border_color.f` | D3DCOLOR（ARGB）拆位，与 `D3DRS_BLENDFACTOR` 共用 `BlendColorToPipe`；`BORDER` 寻址生效时随采样使用，panfrost 把它写进采样器描述字 [参考: src/gallium/drivers/panfrost/pan_cmdstream.c:228-231] |
| `SRGBTEXTURE` | 采样视图格式换 sRGB | 任意非零按 TRUE（BOOL 语义保留原始 DWORD）；`util_format_srgb` 换出 sRGB 视图格式；格式没有 sRGB 变体（浮点与整型一类）时按线性采样并记一次原因行（阶段、格式）（`SamplerSrgbEnable`） |

### 采样器槽号

`SetTexture`/`SetTextureStageState` 的阶段号 0～15 是像素采样器，`D3DDMAPSAMPLER`(256) 与 `D3DVERTEXTEXTURESAMPLER0..3`(257..260) 是位移图与顶点纹理采样器 [SDK: shared/d3d9types.h:546-552]。顶点采样器序号 0..3 与槽号的双向换算、空档判定收在 `D3D9StateConvert.h`（`VertexTextureStageOfSamplerIndex`、`SamplerIndexOfVertexTextureStage`、`TextureStageValid`）；顶点纹理绑定循环按它换算。`D3DDMAPSAMPLER` 本身没有取样对象：本驱动无细分路径，位移图偏移状态（`D3DDDITSS_DMAPOFFSET`）非零记一次原因后只存取。16～255 是 SDK 未定义的空档：`SetTexture`/`SetTextureStageState` 收到时按元数据保留并记一次原因行（槽号），不改行为。

固定功能纹理组合（`COLOROP`、`ALPHAOP` 一族）由运行时转进着色器，驱动只存取；逐项口径见 `D3D9State.cpp` 里 `D3DDDITSS_COLOROP` 一族状态的分支。

## 生效时机

- 状态入口只做校验、记日志与存值（`D3D9State.cpp`），不直接调 gallium（裁剪矩形除外）。
- 混合、光栅化、深度模板三个 gallium 状态对象缓存在设备对象上（`D3D9Device` 的 `blend_state` 一族字段）：绘制每帧填缓存键（`BlendKey` 一族，收在 `D3D9StateConvert.h`），键相等复用、不等重建并换下旧对象；绘制结束只解绑不删，对象活到拆设备（`D3D9DestroyDrawState` 收回）。键的字段集合与建构函数消费的设备状态一一对应，建构函数只吃键、读不到设备：键少收一个消费中的状态编译不过。
- 视口、混合颜色、模板参考值、采样掩码直接设置；采样器状态与视图、顶点元素状态仍每帧重建。

## 一帧的绘制路径与帧时间

一帧的绘制从运行时工作线程进入 `D3D9DrawDiffuse`（四个 Draw 入口共用的实现），每次绘制按下面的次序走：

1. 按设备对象里的状态填 `BlendKey`、`RasterizerKey`、`DepthStencilKey`，键相等复用缓存的状态对象，不等才重建。
2. 取顶点着色器与像素着色器的变体（各四槽缓存，见[翻译出口](../../shaders/translate/design.md)的"顶点着色器的变体槽"与"像素着色器的变体槽"）；`DrawPrimitive2` 一类已变换顶点的绘制按视口、深度范围、像素着色器输入表与雾/COLOR0 标志取 POSITIONT 辅助顶点着色器（设备上 32 槽缓存，见同一文档的"POSITIONT 辅助顶点着色器的缓存"），按声明填顶点元素与顶点缓冲。
3. 建 VS/PS 常量（`D3D9CreateNineVsConstants`、`D3D9CreateNinePsConstants`）与采样器状态、采样视图，绑定混合、光栅化、深度模板、两个着色器、常量与纹理。几何着色器阶段：大点展开绑它的几何着色器；`WRAP0`～`15` 有非零掩码且条件成立时绑坐标环绕的几何着色器（设备上 32 槽缓存，见"坐标环绕"一节）；其余绑空。
4. `D3D9BindFramebuffer` 把渲染目标与深度模板面填成 `pipe_framebuffer_state` 并调 `set_framebuffer_state`。panfrost 按帧缓冲状态给批次分组：换一组渲染目标就换一个批次，同一组渲染目标的多笔绘制留在同一批。
5. `draw_vbo`（或 `util_draw_arrays_instanced`）交绘制；panfrost 在批次表满或 flush 时提交。
6. 解绑状态、纹理、顶点元素与帧缓冲，收回每绘制一份的对象。

一帧的批次与时间（开发板实测，x64 HDRLighting，`RK_UMD_BATCHLOG=1`）：每帧约 33 个批次，几乎都只有 1 次绘制；相邻两次提交相隔约 7.8 ms，提交到 GPU 完成约 0.3 ms，两次提交之间内核没有活动，进程 CPU 时间约 94% 是用户态。有 23 次绘制的那个批次与只有 1 次绘制的批次相隔一样长（约 7 ms），时间按批次增长、不按绘制次数增长。

每批次的固定开销落在哪一段，按绘制计时开关 `RK_UMD_D3D9_TIMING=1` 的两组行判（字段与判读见[实际程序的测试](../../testing/apps/testing.md#绘制计时)）：

- 前端每绘制写一行 `d3d9 timing: draw …`。`fb_us` 从 `D3D9DrawDiffuse` 入口算到 `set_framebuffer_state` 返回，因此它不只是帧缓冲绑定的耗时，还含本前端在绑定之前的全部工作（着色器状态更新与重翻、常量、顶点元素、顶点缓冲与上传）。开发板实测换到另一个帧缓冲的那次约 6.3～7.3 ms，同一帧缓冲上接着画的 6～24 us，与帧缓冲大小无关。
- panfrost 每提交一个批次写一行 `panfrost timing: batch …`，把这段时间分成 `front_us`（上一次绑定到这一次之间，即前端与运行时的工作）、`setfb_us`（绑定本体）、`cso_us`（其中建立着色器 CSO 的时间，个数按阶段分成 `cso_vs` 与 `cso_fs`）、`lookup_us`、`init_us`、`pool_us`、`csf_init_us`、`submit_us`、`wait_us`、`cleanup_us` 与缓冲对象的计数。批次自己的各段都在 `draw_us` 里，开发板实测合计约 0.5 ms；6.3～7.3 ms 落在 `front_us` 一侧，即两次绑定之间的工作，不在取批、建批、提交、等待与回收里。

批次路径本身不按批次新建大块内存：同一份计时运行的内核日志里，约 5,700 个批次只新建了 32 块 64 KB 与 25 块 32 KB 的批池与命令流缓冲对象，其余由 BO 缓存复用；批池初始化也不做 CPU 清零。因此每批的固定开销不是分配与清零，读数是 `front_us` 与 `cso_us` 的对照：`cso_us` 接近 `front_us` 时，开销在着色器 CSO 的建立与编译（前端重翻着色器会建新 CSO，panfrost 随即编译），否则在前端的其余每绘制工作与运行时一侧。要确认某一版构建上的分配，打开同一个开关即可；`fb_us`、`prep_us`、`draw_us` 与 `flush` 行的含义不变。


## 运行时拦下状态与着色器绑定的设备

有些程序的设备在整个运行期间收不到任何状态设置与着色器绑定：程序设置了着色器、声明与渲染状态，d3d9.dll 却把它们拦在自己一侧，一个都不送到驱动。开发板上两个 Unigine 基准只带 `-video_app direct3d9` 一个参数运行时出现过这一形态。这一节写现象、机理、驱动侧的处理与边界，逐调用跟踪开起来后按这里的顺序判读。

### 现象（开发板实测）

只给 `-video_app direct3d9` 时，引擎在安装根找不到 `unigine.cfg`，按缺省窗口运行，不加载基准的系统脚本与世界。按安装包启动脚本的整行参数运行时，Sanctuary 画出 3D 场景（约 14 帧每秒），说明绑定到达了驱动 [推断]；参数的取法见[实际程序的测试](../../testing/apps/testing.md)。下面是只给一个参数时的读数。

600 秒缺省日志里两个程序呈现正常（`presents 79104` 与 `82432`，程序输出没有 `can't present device`），第 300 秒的 Linkr 截图窗口全黑。60 秒逐调用跟踪（Tropics，`D3D10UMD_D3D9_TRACE=1`）的入口分布：`SetStreamSource` 5136 行、`Lock`/`Unlock` 3618/3606 行、`Present1` 963 行、`DrawIndexedPrimitive` 642 行、`SetViewport`/`SetZRange` 324 行、`Clear` 643 行、`CreatePixelShader` 10 行、`CreateVertexShaderFunc` 与 `CreateVertexShaderDecl` 各 2 行，而 `SetPixelShader`、`SetVertexShaderFunc`、`SetVertexShaderDecl` 都是 0 行。`SetPixelShader`、`SetVertexShaderFunc`、`SetVertexShaderDecl` 三个入口在函数第一行写逐调用行，之后才过设备状态门，因此 0 行等于 0 次调用，不是日志缺少此行。第一笔绘制（第 5448 行）的设备记录 `vs=00000000 ps=00000000 decl=00000000`。

对照同一份运行时（x86 的 `SysWOW64\d3d9.dll`）上的 `dxut-AntiAlias`：跟踪里 `SetPixelShader` 1649 行、`SetVertexShaderFunc` 1626 行、`SetVertexShaderDecl` 1140 行，每次绘制前都重新下发（句柄相同也发）。拦下与否取决于程序与它的设备，不是跟踪或函数表的问题。

### 机理

x64 `d3d9.dll` 10.0.26100.9549 的反汇编（板上是同一版本号的 x86 版，[推断] 机制相同）：

| 环节 | 位置 | 行为 |
|---|---|---|
| 状态设置 API 的门 | 状态设置 API 的入口读设备对象的状态标志字，判其中的位 1 | 位 1 置位时直接把 `0x8876086C`（`D3DERR_INVALIDCALL`）交回应用，不编码命令、不调 DDI 的状态设置成员 |
| Present 批包装的同款门 | Present 的批包装判同一位 | 位 1 置位时不走批执行、回 `D3DERR_INVALIDCALL` |
| 位的初始化 | 建设备对象时把这个标志字写成 2 | 设备对象建出时位 1 就是 1 |
| 位的清除 | 对这个标志字清掉位 1 | 在 Reset 类流程里清 |

流、索引、视口、Z 范围、清屏、绘制与呈现类入口不查这一位：板上这些调用全部到达驱动（见上面的入口分布），`Present1` 963 次全部 `hr=0x00000000`。于是形成这种状态：程序每帧绘制与呈现，运行时不把它的状态设置交给驱动，驱动按"没有绑过着色器"处理每一笔绘制，画面是清屏色（黑）。

位 1 由哪一次调用留在 1，板上日志定不了：日志只记录到达驱动的调用，运行时的内部状态没有记录。缺省日志里没有任何 `D3DERR_INVALIDCALL` 交回应用（Present 全部成功），因此该程序也没有机会据此发现自己的状态设置全部失败。

### 驱动侧的处理

驱动无法替运行时补上被拦下的绑定，也不替程序选一组着色器：程序视角的当前绑定只有运行时知道，按"最后创建"一类的近似选一组会画出错误的颜色与混合。开发板实测：按最后创建的一组绘制时，Tropics 与 Sanctuary 各 600 秒呈现约 8 万次，截图只有左下角的引擎标志（底色是不透明的绿）与光标处的绿块，没有 3D 场景。

因此，三个绑定都为空、又不满足任何一种替身条件的绘制按[没有着色器对的绘制](../../shaders/translate/README.md#没有着色器对的绘制)跳过，返回 `S_OK`。原因行带本设备收到的 `Create*` 与 `Set*` 次数，用于判定运行时有没有把绑定交给驱动：

- `create_vs`、`create_ps`、`create_decl` 大于 0，而 `set_vs`、`set_ps`、`set_decl` 都是 0：运行时从未把绑定交给驱动，即本节的形态。
- `set_*` 大于 0：运行时交过绑定，之后被解绑或删掉。
- 计数在入口处累加，含随后被状态门拒绝的调用；这些入口都在运行时的同一个提交线程上调用，计数不加锁。

### 三类 `unsupported` 的去向

只给一个参数的那几轮缺省日志里另有三个 `unsupported`，逐项查明：

| 日志行 | 是什么 | 在绘制路径上吗 | 处置 |
|---|---|---|---|
| `unsupported CPU-only resource for unsupported format=26 …` | 格式 26 = `D3DFMT_A4R4G4B4` 的资源在格式没有 pipe 映射时只建 CPU 数据 | 不在。跟踪日志里两处都在 4601～4651 行，第一笔绘制在 5448 行之后，属于引擎初始化 | 格式 26 映射到 `PIPE_FORMAT_B4G4R4A4_UNORM`（`D3D9Resource.cpp` 的 `D3D9FormatToPipe`），资源建 pipe 资源，格式 26 的资源不写这一行 |
| `unsupported volume blit without pipe copy …`（同一资源） | 上述资源的卷位块传输 | 同上，初始化期一次 | 资源有了 pipe 资源，`VolBlt` 经 pipe 拷贝完成；两端都是纯 CPU 资源时才返回 `E_NOTIMPL`，见[设备与状态](../README.md#DDI%20返回失败时运行时怎样处理) |
| `unsupported pipe resource has no D3DKMT allocation … format=114 bind=0x10000a` | 格式 114 = `D3DFMT_R32F` [SDK: shared/d3d9types.h:1459] 的渲染到纹理（`0x10000a` = `PIPE_BIND_SHARED|PIPE_BIND_RENDER_TARGET|PIPE_BIND_SAMPLER_VIEW`） | 在，但它不是黑屏的成因：资源建出来了（pipe 资源非空）、Clear 与绑定都正常 | 不修：渲染到纹理带采样用途时按 `D3D9Alloc.h` 的 `OWN_NO_SAMPLED_RT` 走屏建路径，没有 D3DKMT 分配是设计内行为（分配只在呈现与共享路径需要）；缺省日志的每一行都出现在同类资源创建处，不是失败 |

### 逐调用跟踪的入口覆盖

`D3D10UMD_D3D9_TRACE=1`（或详细开关）打开时，处置表里每个 `REAL` 入口都写一行：此前缺行的 `SetRenderState`、`SetTexture`、`SetTextureStageState`、`SetTransform`、`MultiplyTransform`、`SetMaterial`、`SetLight`、`CreateLight`、`DestroyLight`、`SetClipPlane`、`SetPalette`、`UpdatePalette`、`SetScissorRect`、`SetStreamSourceFreq`、`UpdateWInfo`、`ValidateDevice`、`GetInfo`、六个常量入口、`GenerateMipSubLevels`、`DeleteShader`、`DestroyDevice`、`SetPriority`、`VolBlt`、`BufBlt`、`TexBlt`、`VolBlt1`、`BufBlt1`、`TexBlt1`、`LockAsync`、`UnlockAsync`、`DestroyResource`、`DestroyQuery`、`QueryResourceResidency`、`DrawRectPatch`、`DrawTriPatch` 都补上了。`Create*`、`Lock`、`Unlock`、`Present1`、`Flush1`、`Draw*`、`SetViewport`、`SetZRange`、`SetStreamSource`、`SetIndices` 等原本就有。`NOTIMPL` 桩按"记一次原因后只计数"的口径保持一行（第一次），不逐调用写。

## 测试

| 测什么 | 在哪 | 怎么运行 |
|---|---|---|
| 渲染状态：八个取值枚举（`D3DBLEND`、`D3DBLENDOP`、`D3DCMPFUNC`、`D3DSTENCILOP`、`D3DCULL`、`D3DFILLMODE`、`D3DSHADEMODE`、`D3DCOLORWRITEENABLE`）每个取值到 gallium 的换算；枚举外取值、组合因子展开、颜色写掩码全组合、深度偏移置位与非有限按 0、浮点位型重解释（含板上未定形态 0xffffffff） | `src/gallium/frontends/d3d10umd/d3d9/D3D9StateConvert_test.cpp` 第 1～9 组 | mesa 单测（x64 主机档），登记在 `src/panfrost/lib/kmod/meson.build` |
| 采样状态：`D3DTEXTUREADDRESS` 与 `D3DTEXTUREFILTERTYPE` 每个取值（含未定义的 4、5 与 PYRAMIDALQUAD/GAUSSIANQUAD）的寻址与过滤换算、各向异性收 1～16、mip 偏移位型与 Fetch4 私有标记、`MAXMIPLEVEL` 到视图级次、采样器槽号（`D3DDMAPSAMPLER` 一族）双向换算与空档判定、sRGB 使能、边框色拆位；板上探针设过的 WRAP(1) 与 POINT(1) 按原样输入 | 同上第 10～17 组 | 同上 |
| 视口、点大小与状态对象缓存键：视口到 `pipe_viewport_state` 的算式（半像素、Y 翻转、Z 缩放、没设过收 1）；点大小 0 与负数按缺省、MIN/MAX 收缩、非有限位型按缺省；三个缓存键逐字翻转各核一次不等、枚举外取值进键；板上 `-states` 实收值（256x256 视口、`POINTSIZE=64.0f` 位型、alpha 相的 `ALPHATESTENABLE=1`/`ALPHAFUNC=7`/`ALPHAREF=128`）按原样输入，两帧键相等判缓存命中、任一字段变判重建 | 同上第 18～21 组 | 同上 |
| ps<3 像素着色器的输入清单：开发板实测的掩码（color 0x01、texcoord 0x0001）得 COLOR0、TEXCOORD0；开雾多一项雾、只读常量的着色器为空、掩码高位不进清单、容量不够截断 | 同上第 29 组 | 同上 |
| 混合状态描述的渲染目标范围：不是双源混合时 `max_rt` 为 3，板上 mrt 相的四个写掩码 0x0F 按原样输入；任一目标掩码不同才开独立混合，定义外的位不算不同 | 同上第 30 组 | 同上 |
| `SetRenderState` 的取值判定（`RenderStateValueCheck`）：`ZENABLE` 取 0、1、2、3、0x7FFFFFFF、0xFFFFFFFF；四个混合因子状态各取 `D3DBLEND` 的 0～17、18、0x7FFFFFFF；开发板实测的 `PATCHSEGMENTS`=0、槽 196 与 197=0xffffffff、`ALPHATESTENABLE`=1、`ALPHAFUNC`=7、`ALPHAREF`=128 按原样输入，处置是收下；`WRAP0`～`15` 的八个取值都是收下 | 同上第 34 组 | 同上 |
| 双源混合：两个因子的换算、生效因子（缺省替换、组合因子展开、alpha 因子跟随）、是否双源的判定、双源与四组写掩码组合下的 `max_rt`；探针双源相的状态（`SRCBLEND=ONE`、`DESTBLEND=SRCCOLOR2`）按原样输入，用换算得到的因子计算混合结果，等于 `oC0 + 底色 × oC1` | 同上第 35 组 | 同上 |
| 坐标环绕的纯判定：`WRAP` 状态号（两侧紧邻的号与保留槽 196、197 不是）；16 个状态各取 0、1、2、4、8、0xF、0x10、0xFFFFFFFF 的掩码与未定义位；像素着色器输入到掩码（开发板实测的 COLOR0、TEXCOORD0 清单按原样输入，另加 ps_3_0 的 `TEXCOORD0` 与 `TEXCOORD8`）；点、线段、三角形要不要经几何着色器；参考换算（探针环绕相的几何与电脑上 NVIDIA 的读回、差恰为 ±0.5、-0.9 对 0.9、掩码 0x1/0x2/0x4/0x8/0xF、线段）；缓存键的合并、相等、哈希与选槽 | `src/gallium/frontends/d3d10umd/d3d9/D3D9Wrap_test.cpp` | 同上 |
| 坐标环绕的几何着色器：四组键各生成一份 TGSI，逐指令解释后与参考换算逐分量对照（含探针环绕相的那组几何），再经 `tgsi_to_nir`、`nir_validate_shader`，核图元、顶点数、发射次数与每项 varying 在输入输出两侧的槽位，最后按 panfrost v10 的路拆成几段程序逐段编译；图元不是线段或三角形的键不生成 | `src/gallium/frontends/d3d10umd/d3d9/D3D9WrapGs_test.cpp` | mesa 单测（x64 主机档），登记在 `src/gallium/frontends/d3d10umd/meson.build` |
| 已变换顶点的固定功能规则：何时为运行时 `$FF` 像素着色器生成顶点阶段（四个条件逐个缺一）、声明缺漫反射取白与缺镜面取 0、顶点雾取镜面 alpha 的条件；TrackMania 实收的声明（`POSITIONT` + `COLOR0` + `TEXCOORD0` + `TEXCOORD1`）按原样输入 | `src/gallium/frontends/d3d10umd/d3d9/D3D9FfVertex_test.cpp` | 同上 |

板上未验证：坐标环绕的画面（探针的环绕相在电脑上只经过 NVIDIA 驱动，本驱动的实现靠上面两组主机单测，开发板是第一次对照）；双源混合的画面（电脑上的 NVIDIA 驱动不报这两位能力，探针的双源相在电脑上不运行，开发板是第一次对照）、`ZENABLE=USEW` 的画面；线框底边移到像素中心行之后的画面（点填充相已过）、`max_rt` 改为 3 之后的多渲染目标；深度模板面小于渲染目标的拒绝路径；采样侧的 `MIRRORONCE`/`BORDER` 画面（探针只用过 WRAP）、非零 mip 偏移、各向异性过滤、非零边框色、sRGB 采样（板上 `-states` 的 srgb 相测的是 `SRGBWRITEENABLE` 写出，归 `D9-SHD-SEM`）。探针状态相扩展后按相核对。

坐标环绕几何着色器看到的图元另有独立纯逻辑单测 `D3D9Unfilled_test.cpp`：`D3DPRIMITIVETYPE` 的六个取值与 `D3DFILLMODE` 的三个取值两两组合，点填充的三角形按点、线框与实心按三角形，点与线不受填充模式影响，另输入枚举外的值；登记在 `src/panfrost/lib/kmod/meson.build`。线框与点填充的展开由 panfrost 的单测 `pan_tess_compile`（`run_point_fill_gs_case`、`run_wireframe_gs_case`）与 `pan_depth_bias` 核对。

## 依赖的原因

- [设备创建与函数表](../create/README.md)（`D9-DEV-CREAT`）：状态入口是设备函数表的成员，设备对象与 gallium 上下文由建设备建出；设备没有建出时状态无处存放，也无法上板验证。
- [kmod Windows 后端](../../../umd-common/kmod-win/README.md)（`UMC-KMOD`）：panfrost 屏与回调传输决定状态对象落到哪块硬件；panfrost 消费哪些光栅化字段以它的 DRAW 打包为准。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D9-LOAD`）
被依赖：[资源与传输](../../resources/README.md)（`D9-RES`）、[着色器翻译](../../shaders/README.md)（`D9-SHD`）
<!-- docs-tree:deps:end -->
