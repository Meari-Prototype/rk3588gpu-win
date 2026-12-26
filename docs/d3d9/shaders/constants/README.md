---
id: D9-SHD-CONST
title: 常量与声明
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9StateConvert.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader_test.c
---
# 常量与声明

D3D9 的三类着色器常量（浮点 `c`、整数 `i`、布尔 `b`）、顶点声明与流频率（实例化）。常量入口把取值存进设备数组，绘制时按翻译器的槽位布局填常量缓冲；顶点声明驱动翻译的输入映射与 positionT 判定；流频率驱动实例步进。

## 职责

- 负责：六个常量入口的取值存放与范围校验；常量槽布局与绘制时的常量缓冲填充；顶点声明对象的存取；流频率分频的存放。
- 不负责：常量槽数量与区间声明的产生，归[翻译出口](../translate/README.md)（`D9-SHD-XLAT`）；变换矩阵与灯光的存放，归[固定功能](../../device/fixed-function/README.md)（`D9-DEV-FF`）与[渲染与采样状态](../../device/state/README.md)（`D9-DEV-STATE`）。

## 三类常量

六个入口把取值复制进设备数组（`D3D9Private.h`），下标与个数先经范围校验，越界返回 `E_INVALIDARG`，第一次记原因行（入口名、`Register`/`Count`、上限），其余调用不刷屏（`D3D9State.cpp` 六个常量入口的 `D3D9WarnOncef`）：

| 入口 | 目标数组 | 容量 |
|---|---|---|
| `pfnSetVertexShaderConst` | `vs_float_constants` | 256 槽 × 4 分量 |
| `pfnSetVertexShaderConstI` | `vs_int_constants` | 16 槽 × 4 分量 |
| `pfnSetVertexShaderConstB` | `vs_bool_constants` | 256 位（校验按 256，见下） |
| `pfnSetPixelShaderConst` | `ps_float_constants` | 224 槽 × 4 分量 |
| `pfnSetPixelShaderConstI` | `ps_int_constants` | 16 槽 × 4 分量 |
| `pfnSetPixelShaderConstB` | `ps_bool_constants` | 256 位（校验按 256，见下） |

布尔容量口径：布尔数组的实际容量与范围校验都按 256（`vs_bool_constants`、`ps_bool_constants` 是 `BOOL[256]`，见 `D3D9Private.h`）；D3D9 布尔常量 16 个是运行时约定，驱动侧不按 16 收窄。

绘制时 `D3D9Draw.cpp` 的 `D3D9CreateNineVsConstants` / `D3D9CreateNinePsConstants` 按翻译器的槽位布局组装常量缓冲，经 `pipe->set_constant_buffer` 绑定：

- 布局按翻译器（`D3D9NineShader.h`）的约定：浮点槽在前，其后是整数与布尔（布尔 4 位一槽），再后是特殊槽——顶点侧为裁剪面系数 0～7、点大小 8、视口逆缩放 9、平移 10；像素侧为凹凸环境矩阵 0～11、雾色 12、雾参数 13、alpha 参考值 14。
- 槽位到区域的解码是纯函数：`D3D9StateConvert.h` 的 `NineVsSlotDecode` / `NinePsSlotDecode` 把槽号拆成浮点、整数、布尔、特殊槽四区域与区域内序号，布局外的槽回"无效"、不写（缓冲建出时已清零）。布局数字在纯头写死，`D3D9Draw.cpp` 用 `static_assert` 与 `D3D9NineShader.h` 的 `NINE_MAX_CONST_*` 对齐。
- 特殊槽由绘制侧按当前状态计算（裁剪面系数、点大小、视口换算、雾参数、alpha 参考值），不在常量入口的数组里。
- 整数与布尔按程序是否用本机整数决定存法：本机整数直接存，否则转成浮点模拟（`D3D9StoreNineIntConstant`、`D3D9StoreNineBoolConstant`；布尔原生存 `0xffffffff`、模拟存 `1.0f`）。
- 整数常量即循环计数：顶点着色器循环指令（`loop`/`rep`）的步数与边界来自 `i` 常量，翻译器按 `reladdr` 消费；驱动侧只存值，不做额外换算。本机整数支持时 `aL` 语义由 panfrost 的 NIR 路径承接 [推断]。
- 翻译的常量槽压缩重排（见[翻译出口](../translate/README.md)）改变槽号时，绘制按重排表取数组下标；局部常量按翻译产出的区间叠加。

## 顶点着色器的相对寻址读

顶点着色器的字节码按运行时计算出的下标读浮点常量：`c[a0.x + n]`，vs_2_0 起还可用循环计数 `c[aL + n]` `[参考: ext-src\ms-win32-d3d9-asm\dx9-graphics-reference-asm-vs-registers-relative-addressing.md:25-31]`。Asm Shader Reference 规定常量寄存器的越界读返回 (0, 0, 0, 0) `[参考: ext-src\ms-win32-d3d9-asm\dx9-graphics-reference-asm-vs-registers-constant-float.md:35]`。常量缓冲把整数常量、布尔常量与顶点侧特殊槽排在浮点常量之后（`NINE_CONST_I_BASE`、`NINE_CONST_B_BASE`、`NINE_MAX_CONST_VS_SPE_OFFSET`，见 `D3D9NineShader.h`）：下标不设界时会读到这些区域，负下标读到缓冲之前。D3D9On12 的着色器转换器把浮点常量放在单独一个常量缓冲里，相对寻址时按 256 项绑定、不钳制下标，越界由 D3D11 常量缓冲的规定读回 0 `[参考: ext-src\ms-d3d9on12\D3D9On12\ShaderConverter\ShaderConv\context.cpp:4500-4506]`（"Out of bounds access to ConstantBuffers returns 0 in all components" `[参考: ext-src\d3d11-functional-spec\D3D11_3_FunctionalSpec.htm:7323]`）。

翻译器在 `tx_const_rel_src`（`D3D9NineShader.c`）里分三步，只在顶点着色器且不走软件顶点处理时生效：

1. 下标 = 地址分量的取整结果 + 参数里的常量号。`a0` 的取整由 `ARL`/`ARR` 完成（vs_1_1 向下取整，其余就近取整），`aL` 取当前循环计数。
2. 下标夹到 `[0, 255]`（`num_constf_allowed - 1`）后装进地址寄存器再读，越界时也不发出越过浮点常量区的读。
3. 读出的值与 0 之间用选择指令取：本机整数用 `UCMP`（比较结果的位型是全 0 或全 1），非本机整数用 `CMP`。不用乘法置零：越界位置上可能是 NaN 位型的整数常量，乘 0 仍是 NaN。

界内的读结果与改动前相同。像素着色器不允许对浮点常量相对寻址；软件顶点处理（`swvp_on`）时浮点、整数与布尔常量本来就分在不同的缓冲维度，两条路径都不经过这段。

## 顶点声明

- `pfnCreateVertexShaderDecl` 把运行时传入的 `D3DDDIVERTEXELEMENT` 数组加一个 `0xff` 结尾元素存成声明对象；`pfnSetVertexShaderDecl` 把声明记到设备。
- 声明驱动两处判定：翻译的顶点输入映射（`D3D9NineShader.c` 的 `nine_find_vs_input` 按 usage 查找输入）；positionT 判定（`D3D9Draw.cpp` 的 `D3D9ActiveVertexDeclHasPositionT` 发现 `D3DDECLUSAGE_POSITIONT` 元素时，顶点着色器按 positionT 状态键重翻）。
- FVF：驱动只收显式声明；FVF 到声明的转换属 D3D 运行时的行为，发生在调用本入口之前 [推断]。

## 流频率（实例化）

`pfnSetStreamSourceFreq` 把分频值连同两个标志位存进设备的流表：`D3DSTREAMSOURCE_INDEXEDDATA`（`1<<30`）与 `D3DSTREAMSOURCE_INSTANCEDATA`（`2<<30`）[SDK: shared/d3d9types.h:799-800]。SDK 头只有这一节的标题"Values for SetStreamSourceFreq's Setting parameter"，没有逐标志的语义注释；两个标志的语义按参考实现对照 [推断]：`INSTANCEDATA` 标记实例数据流，分频数值 N 是"每个顶点连用 N 个实例"（参考实现的实例流分频按该标志取值 [参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp]）；`INDEXEDDATA` 设在 stream 0，分频数值是本次绘制要画的实例数（参考实现的实例数判定同口径）。

解码是纯函数（`D3D9StateConvert.h`，`D3D9Draw.cpp` 用 `static_assert` 与 SDK 头对齐）：

| 纯函数 | 输出 | 未定义取值的确定结果 |
|---|---|---|
| `StreamFreqValue` | 去两个标志位后的分频数值 | — |
| `StreamFreqIsIndexedData` / `StreamFreqIsInstanced` | 标志位判定 | 两标志同置都报真 |
| `StreamFreqInstanceDivisor` | 实例流的元素 `instance_divisor`（gallium 语义同分频） | 无标志回 0（非实例流）；数值 0 收 1，不产出除零 |
| `StreamFreqInstanceCount` | stream 0 的 `INDEXEDDATA` 数值当实例数 | 无标志回 1；数值 0 按 0 传给 gallium（什么都不画） |

绘制时两处消费：实例流的顶点元素带 `instance_divisor`（`D3D9FillTranslatedVsVertexElements`）；实例数进 `pipe_draw_info.instance_count`。索引与非索引路径都传实例数：非索引路径经 `util_draw_arrays_instanced` 传入（`util_draw_arrays` 把实例数固定成 1，stream 0 带实例化标志的 `DrawPrimitive` 会丢实例数）。板上未收到过 `pfnSetStreamSourceFreq`，实收形态在上板后按 `d3d9probe -const` 的实收值回填。

## 多流与用户内存顶点绘制

- 多流：`streams[16]` 流表（`D3D9Private.h`）由 `pfnSetStreamSource`、`pfnSetStreamSourceUm`、`pfnSetStreamSourceFreq` 按流号填写；绘制按声明元素用到的流逐流绑顶点缓冲，实例流不吃顶点偏移。
- 绘制 2 号入口的字节偏移只作用 stream 0 的非实例流（判定在纯函数 `StreamDrawOffsetAppliesTo`）：`D3DDDIARG_DRAWPRIMITIVE2.FirstVertexOffset` 的 SDK 注释是 "Offset in bytes in the stream 0"，`D3DDDIARG_DRAWINDEXEDPRIMITIVE2.BaseVertexOffset` 是 "Stream 0 offset of the vertex which corresponds to index 0"，可为负但加索引后必须为正 [SDK: um/d3dumddi.h:343-361]。该偏移只作用 stream 0 的非实例流，多流配绘制 2 时第二顶点流不带该偏移。
- `pfnDrawPrimitive2` / `pfnDrawIndexedPrimitive2` 已实现：2 号入口带运行时处理过的顶点（软件顶点处理时运行时换算好再交驱动）；`DrawIndexedPrimitive2` 校验索引大小（2/4 字节）与 `StartIndexOffset` 对齐，索引重排表（`index_remap`）不支持，回 `E_NOTIMPL` 并记一次原因行。
- 用户内存顶点：`pfnSetStreamSourceUm` 把系统内存指针存进流表，绘制时走 `pipe_vertex_buffer` 的用户指针路径；有序上下文工人开启时经上传缓冲换走（`D3D9UploadWorkerUserVertexBuffers`）。

依赖（原因写在下面）：

- [翻译出口](../translate/README.md)（`D9-SHD-XLAT`）：常量槽布局、压缩重排表与常量区间都由翻译产出；声明数组的输入映射也在翻译里消费。翻译链不能出结果时常量与声明无法上板验证。
- [设备创建与函数表](../../device/create/README.md)（`D9-DEV-CREAT`）：常量与声明入口是设备函数表的成员，常量数组在设备对象里，由建设备建出。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp` | 六个常量入口、`D3D9CreateVertexShaderDecl`、`D3D9SetVertexShaderDecl`、`D3D9SetStreamSourceFreq` |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Private.h` | 常量数组、声明对象与 16 路流表的存放 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9StateConvert.h` | 流频率解码（`StreamFreq*`）、槽位布局解码（`NineVs/NinePsSlotDecode`）与顶点偏移适用流判定（`StreamDrawOffsetAppliesTo`）的纯函数 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp` | `D3D9CreateNineVsConstants`、`D3D9CreateNinePsConstants`（常量缓冲组装与特殊槽）、`D3D9ActiveVertexDeclHasPositionT`、`DrawPrimitive2`/`DrawIndexedPrimitive2`、流频率消费（实例数与元素 `instance_divisor`） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.h` | 槽位布局常量（`NINE_MAX_CONST_*`）、浮点常量之后各区的起始（`NINE_CONST_I_BASE`、`NINE_CONST_B_BASE`、`NINE_MAX_CONST_VS_SPE_OFFSET`） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c` | `tx_const_rel_src`（顶点着色器相对寻址读的下标计算、夹取与选择）、`nine_float_constant_src`（浮点常量槽与 `slots_used`） |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader_test.c` | 相对寻址读的单测（`vs_plain_pos`、`vs_rel_oob_high`、`vs_rel_in_range`、`vs_rel_negative`） |

## 测试

- 单测 `D3D9StateConvert_test.cpp`（登记在 `src/panfrost/lib/kmod/meson.build`，x64 主机档）的第二十六～二十八组：流频率解码逐值（SDK 合法形态、数值 0 带标志、两标志同置、`0xffffffff` 与哨兵形态 `0x7fffffff`）、槽位布局四区域边界槽与布局外 VOID、顶点偏移适用流的逐流号判定。
- 相对寻址读的单测在 `D3D9NineShader_test.c`（套件 `d3d10umd-d3d9`）：`vs_rel_oob_high`（下标 256）、`vs_rel_in_range`（下标 255）、`vs_rel_negative`（下标 −1）三例都核 TGSI 的结构——地址寄存器里装的下标来自夹取指令、常量读与 0 之间有一条 `UCMP` 或 `CMP`、`tgsi_to_nir` 成功；`vs_rel_in_range` 另核位置输出没有被折成常量（界内照旧读常量缓冲）。译出来的下标链读地址寄存器，`tgsi_to_nir` 不把这类运算折成常量，因此三例核结构、不核位置输出的数值；同一段字节码不经地址寄存器的 `vs_plain_pos` 能折成常量（0.25、0.5、0.75、1.0），用来证明读不到常量不是位置的写出方式造成的。
- 板上未收到过 `pfnSetStreamSourceFreq` 与 `DrawPrimitive2`/`DrawIndexedPrimitive2`，三组单测按 SDK 逐值输入；实收形态在上板后回填。
- 常量入口的越界拒绝：范围判定在 `D3D9Common.cpp` 的 `D3D9CheckConstantRange`（回真值给入口用），六个入口在 `D3D9State.cpp` 据此回 `E_INVALIDARG` 并记一次原因行；无专门单测。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

只有本文件。
