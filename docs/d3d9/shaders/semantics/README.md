---
id: D9-SHD-SEM
title: D3D9 专有语义
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderTranslate.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9StateConvert.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp
---
# D3D9 专有语义

D3D9 相对 D3D10/11 的专有语义：alpha 测试、用户裁剪面、雾、点精灵与点大小、半像素偏移、sRGB 读写。这些语义不在独立模块里实现，而是随翻译挂进着色器程序、随绘制状态采集参数；本文件写各语义的机制与现状。

## 职责

- 负责：上述语义的参数采集（绘制侧）与程序挂接（翻译尾段），以及语义键变化时触发[翻译出口](../translate/README.md)（`D9-SHD-XLAT`）重翻。
- 不负责：渲染状态的存放，归[渲染与采样状态](../../device/state/README.md)（`D9-DEV-STATE`）；固定功能着色器的识别，归[固定功能](../../device/fixed-function/README.md)（`D9-DEV-FF`）。

## 各语义的机制与现状

| 语义 | 机制 | 现状 |
|---|---|---|
| 雾 | 像素尾段 `shader_add_ps_fog_stage`：雾因子按模式计算——线性用终点与系数、指数与指数平方用密度，z 雾取位置的 z、w 雾取 1/w，顶点雾读插值输入（GENERIC 16）；雾色与雾参数在特殊常量槽 12、13，绘制时由 `D3D9StoreNinePsConstantSlot` 填入 | 已实现。雾开关取 `D3DRS_FOGENABLE`，模式取 `D3DRS_FOGTABLEMODE`，z 雾按投影方向判定（`D3D9Draw.cpp` 的 `D3D9ProjectionUsesZFog`）；参数进像素着色器的状态键 |
| Alpha 测试 | 像素尾段 `shader_add_ps_alpha_test_stage`：按 alpha 测试函数对 alpha 与参考值做反向比较，失败丢弃（`KILL_IF`）；参考值在特殊常量槽 14 | 已实现。`D3DRS_ALPHATESTENABLE` 与 `D3DRS_ALPHAFUNC` 经 `D3D9StateConvert.h` 的 `AlphaTestEmulation` 换算成 nine 翻译信息的 `alpha_test_emulation`（使能时按 D3DCMPFUNC 换算，关闭、没设过的 0、枚举外与 ALWAYS 都回"永真"，尾段编译为空），位段 `AlphaTestKeyBits` 单独存进着色器对象的 `translated_ps_alpha_key`，与翻译键一同比较，变化触发重翻。参考值 `D3DRS_ALPHAREF` 不触发重翻：每次绘制建常量缓冲时由 `D3D9StoreNinePsConstantSlot` 现取进槽 14 |
| 用户裁剪面 | 顶点尾段按 `D3DRS_CLIPPLANEENABLE` 的掩码逐面对 `oPos` 求点积，写入 `CLIPDIST` 输出（`D3D9NineShader.c` 的 clip_plane_emulation 尾段）；平面系数在顶点特殊常量槽 0～7，绘制时由 `D3D9StoreNineVsConstantSlot` 填入。panfrost 侧：像素着色器编译按光栅化状态 `clip_plane_enable` 的同一掩码，把"插值裁剪距离小于 0 就丢弃"注进片元（`nir_lower_clip_fs`） | 已实现。掩码进光栅化状态键与顶点着色器翻译键两处，任一处变化都触发重建 |
| 深度输出（`oDepth`） | 像素着色器写 `oDepth` 时先写一个临时寄存器（`tx_odepth_dst`，写掩码沿用字节码）；收尾代码 `tx_emit_epilogue`（有提前返回时做成子程序，否则直接接在主程序末尾）声明只写 `.z` 的 `POSITION` 输出，再 `MOV 输出.z, 临时寄存器.xxxx`，`tgsi_to_nir` 取 `POSITION.z` 作深度（`FRAG_RESULT_DEPTH`）。ps_1_x 的 `texm3x2depth`、`texdepth` 两处也写这个临时寄存器的 `.x` | 已实现。`oDepth` 是标量寄存器，参考要求写时用复制的源 swizzle（`.x`、`.yyyy` 一类）、不允许显式写掩码 `[参考: ext-src\ms-win32-d3d9-asm\dx9-graphics-reference-asm-ps-registers-output-depth.md:43]`，因此取临时寄存器的 `.x` 覆盖全部合法写法；字节码的写掩码只到 `.x` 时深度也拿得到写的值。改前直接写 `POSITION` 的 `.z`：写掩码只含 `.x` 时深度没有写，`mov oDepth, c0`（源不复制 swizzle）取到的是 `.z` 分量。深度只在收尾写一次，主程序条件块里的 `ret` 经同一个收尾子程序（见[翻译出口](../translate/README.md)）。单测 `D3D9NineShader_test.c` 的 `ps_odepth_mask_x`、`ps_odepth_full_identity`、`ps_odepth_replicate`、`ps_odepth_ret_in_if`（套件 `d3d10umd-d3d9`）核深度输出的值、深度写出的条数与落在收尾子程序里的条数 |
| 点精灵与点大小 | 顶点尾段把点大小输出钳到下限；panfrost 能力要求恒输出点大小时（`always_output_pointsize`）补写；点大小值在顶点特殊常量槽 8（`D3D9PointSize`）。点经点位置几何着色器展成四角见方：点内坐标按 `D3DRS_POINTSPRITEENABLE` 写进 `TEXCOORD` 0～7（使能时全部替换成点内坐标 (s,t,0,1)，关闭时透传顶点 UV），同时透传 `COLOR0`/`COLOR1`、`GENERIC` 8（ps<3 的 color1 槽）、`GENERIC` 16（雾）与 `CLIPDIST` 0/1；角点坐标换算在 `D3D9StateConvert.h` 的 `PointSpriteCornerSt` | 已实现。点大小上限与圆点形状的换算在绘制路径的点位置几何着色器（`D3D9Draw.cpp` 的 `D3D9CreatePointPositionGs`）；`POINTSPRITEENABLE` 的取值进绘制的光栅化状态键（`RasterizerKey.point_sprite_enable`） |
| 半像素偏移 | D3D9 的像素中心在整数窗口坐标；gallium 光栅化状态按 `half_pixel_center = 1` 建（`D3D9CreateRasterizerState`），视口平移补 +0.5（`ViewportToPipe` 的 translate = x + w/2 + 0.5） | 已实现并核对，见下文"半像素偏移的核对结论"。positionT 顶点的视口逆换算在翻译尾段（特殊常量槽 9、10 的缩放与平移） |
| sRGB 读写 | 写出经渲染目标的视图格式实现：`D3DRS_SRGBWRITEENABLE` 使能时帧缓冲 `cbufs[i]` 的格式换成 sRGB 变体（`util_format_srgb`），硬件写回时做线性到 sRGB 的换算；关闭时用线性格式（资源本来的格式）。清除与填充不经帧缓冲，清屏颜色由 `D3D9Resource.cpp` 的 `D3D9ColorToPipe` 按同一状态自己换算 | 已实现并核对，见下文"sRGB 写出的核对结论"。使能判定 `SrgbWriteEnable` 在 `D3D9StateConvert.h`（BOOL 语义，任意非零按 TRUE）；帧缓冲每次绘制重建，状态切换只影响下一次的视图格式，不进混合/光栅化/深度模板三个缓存键；格式没有 sRGB 变体（浮点与整型一类）按线性写并记一次原因行。开发板实测：`-states` 的 srgb 相设 `SRGBWRITEENABLE=1`，线性绿 64/255 按规范曲线写回 137，读回吻合（`st_read[3] match=yes`） |

依赖（原因按未完成部分写在这里）：

- [翻译出口](../translate/README.md)（`D9-SHD-XLAT`）：语义以翻译尾段实现，出口不能出结果时语义无从验证。
- [渲染与采样状态](../../device/state/README.md)（`D9-DEV-STATE`）：语义参数来自渲染状态；alpha 测试的参数（使能、函数）已进翻译键，参考值经特殊常量槽逐绘制上传。

## 板上验证要点

### Alpha 测试

探针在 alpha 相设 `ALPHATESTENABLE=1`、`ALPHAFUNC=D3DCMP_GREATEREQUAL`、`ALPHAREF=128`，清屏成深灰 `0x00404040`，画一个顶点色直通的三角形。按代码计算的预期：

```
st_read[0] alpha: (128,100) got=0x0000ff00 want=0x0000ff00 (128,170) got=0x00404040 want=0x00404040 match=yes
```

- 像素 (128,100) 的 alpha 是 0xff，0xff ≥ 128 通过，保持绿（`0x0000ff00`）。
- 像素 (128,170) 的 alpha 是 0x40（64），64 < 128 被 GREATEREQUAL 丢弃（`KILL_IF`），读回清屏底色 `0x00404040`。
- `D3DCMP_GREATEREQUAL` 的取值是 7、`D3DCMP_ALWAYS` 是 8（`[SDK: shared/d3d9types.h:287-288]`）。

### 用户裁剪面

顶点尾段产出 `CLIPDIST`（`D3D9NineShader.c` 尾段的 DP4 `oPos·plane`）。panfrost 消费裁剪距离的唯一路径是像素着色器编译按 `pipe_rasterizer_state.clip_plane_enable` 注入"插值裁剪距离小于 0 就丢弃"（`pan_shader.c` 的 `panfrost_build_fs_key` 与 `nir_lower_clip_fs`）。因此 `D3DRS_CLIPPLANEENABLE` 低 8 位经 `ClipPlaneMaskToPipe`（`D3D9StateConvert.h`）进 `RasterizerKey.clip_plane_enable`，再进 `pipe_rasterizer_state.clip_plane_enable`；掩码变化即异键，光栅化状态与顶点着色器翻译键都随之重建。

探针在 clip 相设 `CLIPPLANEENABLE=1`、平面 (1,0,0,0)、单位变换画全绿三角形，`NDC x=-0.246` 的内点 (96,165) 应被裁掉露清屏色。期望：

```
st_read[1] clip: (160,165) got=0x0000ff00 want=0x0000ff00 (96,165) got=0x00404040 want=0x00404040 match=yes
```

未确认，留上板：D3D9 规范固定功能下裁剪面系数在世界空间、随模型视图变换换算 [SDK: shared/d3d9.h 的 SetClipPlane 语义]；本驱动对 `oPos`（裁剪空间）直接求点积，世界到裁剪的换算由谁做（运行时预变换系数，还是驱动端换）没有从代码与板上证据定出。板上探针用单位变换，两种口径数值一致、分辨不出；非单位变换下是否正确留上板验证。

### 点精灵

panfrost 能力 `tgsi_texcoord=true`（`pan_screen.c` 的 `panfrost_init_screen_caps`）意味着前端纹理坐标用 TEXCOORD 语义，GENERIC 0/1 不是像素着色器纹理坐标的输入槽。因此点位置几何着色器按 `POINTSPRITEENABLE` 分派——使能时 TEXCOORD 0～7 写点内坐标 (s,t,0,1)（角点换算在 `PointSpriteCornerSt`，bit0 左右、bit1 上下，v=0 在上边），关闭时透传顶点 UV；同时透传 COLOR0/COLOR1、GENERIC 8（ps<3 的 color1 槽）、GENERIC 16（雾）与 CLIPDIST 0/1。点大小值本身不经此换算，仍由顶点尾段钳值输出、panfrost 消费 PSIZ。

diffuse 收到精灵坐标而非全零常量的精确配对机制属 panfrost GS 路径 varying 按槽位链接的内部细节（panfrost 的 `pan_assign_varyings`/`panfrost_emit_varying`，未匹配输入走 constant 描述字）[推断]。

探针在 point 相设 `POINTSPRITEENABLE=1`、2x2 四色纹理、阶段 0 `MODULATE`（纹理 × 顶点色），XYZRHW 顶点 diffuse 白、UV (0,0)，期望四读点各取一个纹素（红/绿/蓝/品红）。期望：

```
st_read[2] point: (112,112) got=0x00ff0000 want=0x00ff0000 (144,112) got=0x0000ff00 want=0x0000ff00 (112,144) got=0x000000ff want=0x000000ff (144,144) got=0x00ff00ff want=0x00ff00ff match=yes
```

点精灵与裁剪距离同开的离屏端到端由 `d3d9probe -pointclip` 覆盖（隐藏焦点窗口、固定点读回比对），判据与运行方法见 [testing.md](testing.md)。

## sRGB 写出与半像素偏移的核对结论

### sRGB 写出

`D3DRS_SRGBWRITEENABLE` 的取值是 194 [SDK: shared/d3d9types.h:440]，DDI 侧 `D3DDDIRS_SRGBWRITEENABLE` 同号 [SDK: um/d3dumddi.h:209]，SDK 把它限定在暴露 `D3DUSAGE_QUERY_SRGBWRITE` 的格式。

- 写出路径：`D3D9BindFramebuffer` 每次绘制重建帧缓冲时按状态逐目标定 `cbufs[i]` 的格式——使能换 sRGB 变体（`util_format_srgb`），关闭用资源的线性格式。gallium 的 cbuf 格式就是写入口径，硬件写回时做线性到 sRGB 的换算。
- 切换行为：帧缓冲每次绘制重建、绘制结束一律解绑，状态切换只影响下一次重建的视图格式（"切换只重建视图"）。本状态不进混合/光栅化/深度模板三个缓存键——键的字段集合与建构函数消费的状态一一对应（`D3D9StateConvert.h`），没有键消费它，与状态缓存机制无冲突。
- 格式没有 sRGB 变体（浮点与整型一类）：按线性写，原生驱动同样忽略；按"拒绝要写原因"记一次（目标序号与格式，`reason=render-target-format-has-no-srgb-view`）。
- 清除路径照旧：清屏不经帧缓冲，`D3D9ClearColorPipe` 自建线性格量的 `pipe_surface`，清屏颜色由 `D3D9ColorToPipe` 按同一状态做线性到 sRGB 的换算，无双份换算。
- 使能判定：`SrgbWriteEnable`（`D3D9StateConvert.h`），BOOL 语义保留调用者的原始 DWORD，任意非零按 TRUE，与采样侧 `SamplerSrgbEnable` 同口径；单测第 25 组逐值输入含开发板实收的 1。
- 开发板实测：`-states` 的 srgb 相设 `SRGBWRITEENABLE=1`，顶点绿通道线性 64/255 按 D3D9 规范曲线写回 137，读回吻合（`st_read[3] match=yes`）。

### 半像素偏移

- 约定：D3D9 的像素中心在整数窗口坐标。gallium 文档把 (0.5, 0.5) 像素中心（OpenGL 与 D3D10+）定为 `half_pixel_center = 1`、整数中心（D3D9 及更早）定为 0 [参考: docs/gallium/cso/rasterizer.rst:236-258]。
- panfrost 不消费该位（`src/gallium/drivers/panfrost` 全目录无读取），对 GL 绘制也不做补偿；mesa 的 GL state tracker 对一切 GL 绘制恒设 `half_pixel_center = 1`（[参考: src/mesa/state_tracker/st_atom_rasterizer.c:277]）而无需额外平移，说明 panfrost 的原生取样口径就是 (0.5, 0.5) 中心。
- 本前端的折法：光栅化状态恒 `half_pixel_center = 1`（Mali 原生行为，D3D10/11 前端 `Rasterizer.cpp` 同款），视口平移补 +0.5——`ViewportToPipe` 的 translate = x + w/2 + 0.5（`D3D9StateConvert.h`）。
- positionT（XYZRHW）的自洽性：翻译尾段用特殊常量槽 9、10 做逆换算——槽 10 的平移不含 +0.5（D3D9 窗口坐标口径，`D3D9Draw.cpp` 的 `D3D9StoreNineVsConstantSlot`），顶点逆换算回 NDC 后经带 +0.5 的视口正向换算，净效果是 D3D9 窗口坐标 (i, j) 的顶点落在 Mali 的 (i+0.5, j+0.5) 像素中心，与变换顶点路径一致。
- 开发板实测：`-tri` 17 项、`-ff` 13 项全过，`-states` 四相的读回点（(128,100)、(128,170) 等单点）颜色都按期望像素命中。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c` | `shader_add_ps_fog_stage`、`shader_add_ps_alpha_test_stage`、裁剪面与点大小的翻译尾段、`tx_odepth_dst`（深度的临时寄存器）与 `tx_emit_epilogue`（收尾子程序：深度的 `.x` 写进 `POSITION.z`） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderTranslate.cpp` | 状态参数进翻译请求（雾、裁剪面掩码、alpha 测试函数） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp` | `D3D9UpdateTranslatedShaderState`（参数采集与状态键）、`D3D9CreateRasterizerState`（半像素偏移、裁剪面掩码进 `clip_plane_enable`）、`D3D9CreatePointPositionGs`（点位置几何着色器：精灵坐标写 TEXCOORD 0～7、透传颜色与裁剪距离）、`D3D9BindFramebuffer`（渲染目标的 sRGB 视图格式与无变体的原因行）、`D3D9StoreNinePsConstantSlot`/`D3D9StoreNineVsConstantSlot`（特殊槽填值） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9StateConvert.h` | `ClipPlaneMaskToPipe`（CLIPPLANEENABLE 低 8 位掩码）、`PointSpriteCornerSt`（角点精灵坐标）、`SrgbWriteEnable`（SRGBWRITEENABLE 的 BOOL 语义） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp` | `D3D9ColorToPipe`（清除色的 sRGB 转换） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：点位置几何着色器（点精灵坐标、透传颜色与裁剪距离）与点精灵裁剪距离的设计。
- [testing.md](testing.md)：`d3d9probe -pointclip` 的负载、判据、电脑自检与开发板运行方法（D3D9 要在会话 1 运行）。
