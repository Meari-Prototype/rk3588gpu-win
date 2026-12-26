---
id: D9-SHD-XLAT
title: 翻译出口
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderTranslate.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp
  - mesa:src/gallium/drivers/panfrost/pan_shader.c
  - mesa:src/panfrost/lib/kmod/meson.build
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader_test.c
  - mesa:meson.build
---
# 翻译出口

D3D9 的着色器字节码（SM1～SM3）在 `D3D9ShaderTranslate.cpp` 交移植来的翻译器（`D3D9NineShader.c`，取自 Gallium Nine 删除前的 `nine_shader.c`）翻成 TGSI，再经本项目的翻译出口进 panfrost：`pipe->create_vs_state` / `create_fs_state` 收下 TGSI，panfrost 在 `panfrost_create_shader_state` 用 `tgsi_to_nir` 翻成 NIR，之后与 D3D10/11 前端共用同一条编译链。

## 职责

- 负责：字节码到 TGSI 的翻译、翻译产物的对象缓存与状态键重翻、翻译失败的诊断日志；翻译的版本门（SM3 为止）与常量槽压缩。
- 不负责：字节码的固定功能注释识别与首个不支持操作码的扫描，判定收在 `D3D9ShaderScan.h`，归[固定功能](../../device/fixed-function/README.md)（`D9-DEV-FF`）；D3D9 语义参数的采集，归[D3D9 专有语义](../semantics/README.md)（`D9-SHD-SEM`）；常量值与顶点声明的存放，归[常量与声明](../constants/README.md)（`D9-SHD-CONST`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 出口与建着色器 | `D9-SHD-XLAT-ENTRY` | 两个 ForState 入口、状态键缓存、失败诊断日志、`nine_translate_shader` 主体（版本门、常量槽压缩重编、常量区间、cso 创建） | `D3D9ShaderTranslate.cpp`；`D3D9NineShader.c` 的 `nine_translate_shader`、`nine_ureg_create_shader` |
| 操作数解析与翻译 | `D9-SHD-XLAT-PARS` | 令牌流的读取、源/目的操作数的解析（修饰符、swizzle、相对寻址）、到 ureg 源与目的的转换 | `D3D9NineShader.c` 的 `sm1_parse_*`、`tx_src_param`、`tx_dst_param` |
| 寄存器与流程结构 | `D9-SHD-XLAT-REGS` | 临时寄存器、地址寄存器、纹理坐标、循环与条件栈、谓词的分配；局部常量的收集 | `D3D9NineShader.c` 的 `tx_scratch`、`tx_temp_alloc`、`tx_bgnloop`、`tx_lconstf` 一族 |
| 操作码表与指令翻译 | `D9-SHD-XLAT-OPS` | 86 行操作码表（版本段与参数数）、通用翻译与各指令的专用翻译（算术、矩阵、比较、texld 族、流控） | `D3D9NineShader.c` 的 `inst_table`、`create_op_info_map`、`NineTranslateInstruction_*` |
| 声明、输出与翻译尾段 | `D9-SHD-XLAT-DECL` | 顶点声明的 usage 映射与输入查找、输出记录、插值模式；位置变换、点大小、雾、alpha 测试、裁剪面等尾段 | `D3D9NineShader.c` 的 `nine_d3d9_to_nine_declusage`、`nine_find_vs_input`、`nine_record_outputs`、`shader_add_*` |

## 翻译链

| 段 | 谁 | 说明 |
|---|---|---|
| D3D9 字节码 → TGSI | `nine_translate_shader` | 建着色器与绘制前重翻共用这一个入口 |
| TGSI 的产出 | ureg 收尾，`nine_ureg_create_shader` 的 `pipe_shader_state_from_tgsi` | 交 `pipe->create_vs_state` / `create_fs_state` |
| TGSI → NIR | panfrost `panfrost_create_shader_state` 的 `tgsi_to_nir` | 与 D3D10/11 前端同一个出口、同一份携带本项目补丁的 `tgsi_to_nir` |
| NIR → 编译 | `panfrost_shader_compile` | 与 GL、D3D10/11 共用 |

- 固定功能不在驱动里生成：运行时把固定功能转成 D3D9 着色器交给驱动，驱动只翻译着色器；识别的判定见[固定功能](../../device/fixed-function/README.md)（`D9-DEV-FF`）。
- 编译结果进磁盘缓存：TGSI 翻成 NIR 之后的二进制按 NIR 哈希与变体键存进 mesa 的磁盘缓存，命中时不再编译。D3D9 的 `CreateDevice` 在建出 panfrost 屏之后打开缓存；存放、上限与按驱动版本失效见[磁盘着色器缓存](../../../umd-common/shader-compiler/disk-cache/README.md)（`UMC-CC-DISK`）。
- 绘制时翻译好的顶点与像素着色器缺一个就跳过这一笔（`D3D9Draw.cpp` 的 `D3D9SkipDrawWithoutShaderPair`），记一次原因并返回 `S_OK`；不能回 `E_NOTIMPL`，否则运行时会把这个失败记成设备错误、下一次 `Present` 直接交回应用且不调驱动的呈现入口，见"没有着色器对的绘制"与[设备与状态](../../device/README.md#ddi-返回失败时运行时怎样处理)。
- 翻译的版本门在 SM3.0：更高的版本号返回 `D3DERR_INVALIDCALL`；程序类型与请求不符同样拒绝。

## 状态键重翻

建着色器时按缺省状态翻一次，CSO 与状态键记在着色器对象（`D3D9Object` 的 `translated_*` 字段）。绘制前 `D3D9UpdateTranslatedShaderState`（`D3D9Draw.cpp`）从渲染状态收集参数、计算状态键，键与对象上记录的不同时按新状态重翻：

| 着色器 | 状态键成分 | 说明 |
|---|---|---|
| 顶点 | 雾开关、positionT、裁剪面掩码 | 位置变换与裁剪面测试进尾段 |
| 像素 | 雾开关、雾模式、z 雾、投影计数、平直着色、ps1.x 采样器类型 | 采样器类型覆盖与 fetch4 的三组掩码另行比较，变化也重翻 |

重翻先释放旧 CSO 与常量区间再存新的；翻译产物（局部常量、输入映射、采样器目标）同批更新。

### CSO 的绑定与释放次序

D3D9 的绘制入口在每次绘制里绑定顶点/像素着色器，绘制结束（成功或失败）都解绑；着色器 CSO 归 `D3D9Object` 所有，重翻与删除着色器对象时释放。两条约束必须同时成立：

- **重翻前先解绑再删旧 CSO**：设备当前绑的就是被重翻的着色器时（`device->vertex_shader_func` / `pixel_shader` 等于该对象），先 `bind_vs_state(NULL)` / `bind_fs_state(NULL)` 再 `delete_*_state`。否则 panfrost 的 `ctx->prog[]` 指向已释放的变体，下一次绘制按 `prog[st]->info` 取纹理数或发描述符时读到释放后的内存。
- **删着色器对象时清设备句柄**：`D3D9DeleteShader` 同时服务 `DeleteVertexShaderFunc`、`DeleteVertexShaderDecl` 与 `DeletePixelShader`。删的对象正是设备当前记录的顶点/像素着色器或顶点声明时，先把设备字段清空并解绑 CSO，再释放。运行时不保证先解绑，效果框架释放着色器的次序尤其如此。

绘制失败路径（纹理绑定失败）在返回前把已绑的顶点/像素/几何着色器与三个状态对象一并解绑；只解绑部分对象会让上下文保留悬空 CSO。panfrost 一侧在 `panfrost_delete_shader_state` 再兜一层：被删 CSO 仍挂在某个阶段的 `uncompiled[]` / `prog[]` 上时清空该阶段并写一行 `deleting shader … still bound to stage …`（前 4 次）。

## 没有着色器对的绘制

`D3D9DrawDiffuse`（`D3D9Draw.cpp`）在每次绘制前按状态键重翻，再按七种替身条件决定顶点着色器：运行时转出的固定功能对着色器、POSITIONT 的几种（含运行时的 `$FF` 像素着色器配已变换顶点，见[渲染与采样状态](../../device/state/README.md#已变换顶点（POSITIONT）)）、运行时处理过的顶点。没有翻译好的顶点着色器、七个条件都不成立，或没有翻译好的像素着色器时，这一笔没有可用的 VS/PS 对。

以前的处理是返回 `E_NOTIMPL`。开发板实测（Tropics，日志 `22-tropics-trace-umd.log`）：60 秒内 217 笔 `DrawIndexedPrimitive` 全部回这个码，驱动一次 `Present`、`Present1` 都没收到，程序每帧打印 `can't present device 0x80004001`。原因是 d3d9.dll 的工作线程把失败码记成设备错误，下一次 `Present` 直接把它交回应用，见[设备与状态](../../device/README.md#ddi-返回失败时运行时怎样处理)。

处理：跳过这一笔，返回 `S_OK`，写原因行。日志行（字段取值随程序不同）：

```
unsupported D3D9 draw without a translated VS/PS pair owner=d3d9-draw reason=no-translated-vs-ps-pair action=skip-draw skipped=<n> primitive=4 vertices=4 indexed=1 vs=… ps=… decl=… create_vs=<n> create_ps=<n> create_decl=<n> set_vs=<n> set_ps=<n> set_decl=<n> set_render_state=<n> set_texture=<n>
```

| 字段 | 含义 |
|---|---|
| `skipped` | 本设备跳过的绘制笔数（含这一笔） |
| `primitive` | `D3DPRIMITIVETYPE` 取值 |
| `vertices` | 本笔的顶点数 |
| `vs`、`ps`、`decl` | 设备当前记录的顶点着色器、像素着色器与顶点声明句柄；为空时打印全 0，表示驱动没有收到绑定 |
| `create_*` | 本设备收到的 `CreateVertexShaderFunc`、`CreatePixelShader`、`CreateVertexShaderDecl` 次数 |
| `set_*`、`set_render_state`、`set_texture` | 本设备收到的 `SetVertexShaderFunc`、`SetPixelShader`、`SetVertexShaderDecl`、`SetRenderState`、`SetTexture` 次数 |

- 本设备第 1、2、4、8……次跳过时各写一行，长时间运行也只有几十行；相邻两行的计数可以看出是否随帧变化。
- 跳过的一笔不产生像素，画面缺这一块。
- 驱动不替程序选一组着色器：程序视角的当前绑定只有运行时知道，按近似选一组会画出错误的颜色与混合。

这不是缺固定功能：接口档 0x4002 下运行时把固定功能转成带 `$FF` 注释的着色器交给驱动（见[固定功能](../../device/fixed-function/README.md)），驱动的识别日志会写 `runtime fixed-function shader ($FF)`。开发板的 60 秒逐步跟踪与 600 秒关键行日志里都没有这一行，说明第一笔绘制不是固定功能：程序在绘制之前只创建了 1 个 vs_2_0、5 个 ps_2_0 与 1 个顶点声明，`SetVertexShaderFunc` / `SetPixelShader` / `SetVertexShaderDecl` 一次都没有发出。

绑定入口没被调用不是程序没设置：程序设置了，d3d9.dll 把状态与着色器绑定类 API 拦在自己一侧（设备对象的状态位），不调驱动的入口。机理与反汇编依据见[渲染与采样状态](../../device/state/README.md#运行时拦下状态与着色器绑定的设备)。原因行里 `create_*` 大于 0 而 `set_vs`、`set_ps`、`set_decl` 都是 0 时，就是这一形态。

## 翻译失败的日志

`nine_translate_shader` 失败时（建着色器与绘制前重翻共用，`D3D9ShaderTranslate.cpp` 的 `D3D9LogShaderTranslateFailure`），日志一行写全对象、字段、取值与返回码：

```
D3D9 shader translation failed #1: stage=VS shader=0x… version=1.1 hr=0x8876082c first_unsupported=opcode 90 (DP2ADD) at token 3 tgsi2nir=n/a
```

| 字段 | 含义 |
|---|---|
| `stage` | `VS` / `PS` |
| `version` | 版本令牌里的主、次版本；解析不出时写 `?` |
| `hr` | 翻译器的返回码（`D3DERR_INVALIDCALL`、`E_OUTOFMEMORY`、`D3DERR_DRIVERINTERNALERROR` 等） |
| `first_unsupported` | 首个不支持的操作码（值、名字、令牌下标）；扫描不出写 `none`（扫描判定在 `D3D9ShaderScan.h`） |
| `tgsi2nir` | 返回码是 `D3DERR_DRIVERINTERNALERROR`（翻译出口的 `create_*_state` 返回空，即 panfrost 的 `tgsi_to_nir` 拒收）时携带 `tgsi_to_nir` 的原因；其余写 `n/a` |

- 限频与 D3D10/11 前端的 `ShaderCreateFailed` 同口径：前 8 次都写，之后每 64 次写一次。绘制路径按状态键反复重翻同一个着色器，逐次写会刷屏。

## 日志清单

| 日志行 | 场景 |
|---|---|
| `translated D3D9 VS with Nine …` / `translated D3D9 PS with Nine …` | 翻译成功，写版本、令牌数、雾与裁剪面键、CSO 地址（跟踪级） |
| `D3D9 shader translation failed #n: …` | 翻译失败，字段见上表 |
| `failing D3D9 vertex shader creation because Nine translation failed …` | 建着色器的 DDI 把失败交回运行时（`D3D9State.cpp`） |
| `unsupported D3D9 draw without a translated VS/PS pair …` | 绘制时没有翻译好的着色器对，这一笔跳过、返回 `S_OK`；本设备第 1、2、4、8……次跳过时各写一行，带 `Create*` 与 `Set*` 的调用计数（字段见"没有着色器对的绘制"） |
| `d3d9ddi: runtime fixed-function draw on transformed vertices: generated POSITIONT VS …` | 运行时的 `$FF` 像素着色器配已变换顶点、没有顶点着色器的绘制，前端生成了顶点阶段；每个进程只写第一次（见[渲染与采样状态](../../device/state/README.md#已变换顶点（POSITIONT）)） |
| `translated TGSI …` | 详细开关（`RK_UMD_VERBOSE=1` 或开关文件）打开时，把每份翻译出的 TGSI 逐行写进 X1 日志。用于断言落在 `tgsi_to_nir` 的 NIR 校验里时，在本机重新运行翻译，读出校验说明；关着时不写 |

## 测试

- 字节码扫描判定的单测在 `D3D9ShaderScan_test.cpp`（注册在 mesa `src/panfrost/lib/kmod/meson.build`，x64 主机档运行），归[固定功能](../../device/fixed-function/README.md)（`D9-DEV-FF`）的文档记述。
- `tgsi_to_nir` 取数指令的单测在 `tgsi_to_nir_test.c`（同一处注册，x64 主机档运行）：用例一输入板上 `ParallaxOcclusionMapping` 像素着色器实际翻出的 TGSI 全文（出处见用例上的标注），用例二用 TXD 打在 2D 数组目标上的合成程序钉死坐标族源长度；两个用例都要求文本还原成令牌、翻译成功、NIR 过校验、TXD 梯度源长度与非数组同坐标等长、数组少一层一致。
- varying 的 GENERIC 槽（`D3D9Varying.h`，见 [design.md](design.md#varying-的-generic-槽)）的单测是 `D3D9StateConvert_test.cpp` 第 36 组（同一处注册，x64 主机档运行）：SM3 声明里落到 32 及以上的组合逐个核式子的下标；ps_3_0 的输入全部用这类用途（另加与 COLOR1 同落在 8 的 TEXCOORD8、式子为 31 的 NORMAL1）时，像素着色器一侧的槽在 0～31 以内互不相同、不占保留槽，顶点一侧按同一张表取到同样的槽，像素着色器不读的输出丢掉；空表时各项与式子相同。本机没有能经本前端重放的 D3D9 着色器语料，翻译与链接在开发板上由 d3d9probe `-tri` 的第 4 组核对：一对 vs_3_0/ps_3_0，像素着色器以 `dcl_tangent1`、`dcl_binormal1`、`dcl_depth1`、`dcl_texcoord8` 读顶点着色器写出的四个常量，两侧寄存器号的次序不同；四项全部按用途与下标配对时读回白，`tri_read4` 通过，日志没有 `GENERIC has 32 slots`（负载见 [d3d9probe](../../testing/d3d9probe/README.md)）。
- 翻译器本体的单测是 `d3d10umd_d3d9_nine_shader`（`D3D9NineShader_test.c`，注册在 mesa `src/gallium/frontends/d3d10umd/meson.build`，套件 `d3d10umd-d3d9`，要有 gallium panfrost 的 x64 主机档）。用例手写 SM1～SM3 令牌，按驱动的取法填 `nine_shader_info`（`byte_size` 为字节码长度），翻译后再经 `tgsi_to_nir` 建 NIR 并过校验：
  - 子程序：`call l0` 与 `callnz` 的单层、嵌套调用翻成 BGNSUB/ENDSUB，CAL 指向对应 BGNSUB 的指令号；调用未定义的标号、同一标号定义两次时回 `D3DERR_INVALIDCALL`。
  - 条件块里的 `ret`：`ps_ret_in_if_true` 与 `ps_ret_in_if_false`（`mov oC0, c0`、`if b0`、`ret`、`endif`、`add oC0, c0, c0`）核对收尾子程序的形状（一对 BGNSUB/ENDSUB、条件块里与主程序末尾各一条 CAL、一条 RET）与条件成立、不成立时的颜色输出 0（`c0` 与 `c0 + c0`）；`ps_ret_in_if_alpha` 取 alpha 测试 `PIPE_FUNC_NEVER`，核对 `KILL` 恰有一条且落在收尾子程序里。
  - 子程序里的 `aL`：`vs_al_in_sub` 在 `loop aL, i0` 里调用读 `c[aL + 0]` 的子程序，核对装地址寄存器的指令的源是主程序循环体里写过 `.y` 的临时寄存器。
  - 字节码长度：没有 END 令牌、`def` 的立即数被截断、注释块或指令长度越过字节码末尾时回 `D3DERR_INVALIDCALL`。
  - 寄存器与流程：`s15` 通过、`s40` 回错；24 层 `if` 通过、65 层回错；单独的 `endif` 回错；`i100`、`b100`、`c2047` 回错，`c223` 通过。
  - 谓词取反：`mov r0, c1` 之后 `(!p0) mov r0, c2`，`p0` 为真时颜色输出是 `c1`、为假时是 `c2`（按 `tgsi_to_nir` 折叠后的常量核对）。
  - 带 `defi`、`defb` 的像素着色器读外部常量 `c5`：常量槽压缩重编的第二遍解析成功，颜色输出读常量缓冲。
  - 不认识的操作码与本版本没有的操作码（ps_3_0 带未定义的操作码 0xf0、ps_2_0 用 `dsx`、ps_1_1 带 0xf0）回 `D3DERR_INVALIDCALL`。
- 末行 `d3d9 nine shader: all checks passed`。翻译在实际程序上的正确性仍由探针子命令与实际程序在开发板上验证（构建、绘制、读回比对）。

## 排障

| 现象 | 原因 | 处理 |
|---|---|---|
| 日志有 `translation failed` 且 `first_unsupported=opcode N` | 着色器使用了该版本不支持的操作码，或不是 D3D9 字节码 | 看 N 与版本；核对 `pfnCreateVertexShaderFunc` 收到的字节码 |
| `translation failed` 且 `tgsi2nir=` 携带原因 | D3D9 字节码翻成了 TGSI，panfrost 的 `tgsi_to_nir` 拒收 | 原因串指向具体的 TGSI 特性，按它补出口支持 |
| `tgsi2nir=` 的原因是 `… declared with semantic GENERIC[n..n]: GENERIC has 32 slots` | GENERIC 下标没有经换槽表换进 0～31（`D3D9Varying.h`）；正常的翻译不会再出现 | 看是哪个阶段：顶点着色器的输出要按当前像素着色器的表取槽，生成的着色器要经 `D3D9NineDeclUsageToTgsi` |
| `translation failed` 且 `first_unsupported=none` | 翻译器在非操作码路径上失败：寄存器下标超出本版本的个数、循环或条件嵌套超过 64 层或不配对、子程序标号未定义或重复、字节码在 END 之前结束；或字节码截断，扫描提前停 | 看 `hr`：`E_OUTOFMEMORY` 查内存，`D3DERR_INVALIDCALL` 按[设计](design.md#D9-SHD-XLAT-REGS%20寄存器与流程结构)的上限表核对字节码，截断时核对收到的字节码长度 |
| 进程以 `c0000409` 结束，栈解到 `dump_errors` → `nir_validate_shader` → `ttn_compile_init` → `tgsi_to_nir` | Nine 翻出的 TGSI 被 `tgsi_to_nir` 建成 NIR 后校验不通过；`dump_errors` 把校验说明写 stderr（GUI 进程读不到）后 `abort()`，翻译出口收不到返回值，`translation failed` 一行也没有。校验说明错误落在 txd 的 ddx/ddy 长度（`src->ssa->num_components == num_components`）时，与下一行同因：坐标族源的长度读到了未赋值槽，按整层坐标截长而校验要求数组取数少一层；当前实现按 instr 字段现算长度 | 用 `-Env RK_UMD_VERBOSE=1` 重新运行，取 X1 日志里的 `translated TGSI …` 行，在本机用同一份 `tgsi_to_nir` 重新运行，按校验说明改 Nine 的输出；错误落在 txd 的 ddx/ddy 长度时核对是否已带上 `ttn_tex_coord_like_size` 的修复 |
| 进程以 `c0000409` 结束，断言行是 `nir_num_components_valid(num_components)`（`nir.h`），栈解到 `nir_trim_vector` → `ttn_emit_instruction` | `ttn_tex` 给 TXD 的梯度取长度时经 `nir_tex_instr_src_size` 读未赋值的槽：`nir_tex_instr_create` 用 `gc_alloc` 建 src 数组、不清零，槽里的 `src_type` 是堆垃圾，恰为 `nir_tex_src_texture_handle` / `nir_tex_src_sampler_handle` 的枚举值时长度按 0 处理，`nir_trim_vector` 里的 `nir_component_mask` 对 0 分量数断言。垃圾取其它值时不走断言，把梯度截成别的长度、校验不过（上一行）；同一份 TGSI 两次翻译与两个架构结果不同，就是因为读的是未初始化内存，取值随堆布局而定 | 无需现场处理：坐标族源（TXD 的梯度、纹理偏移）的长度已改为按 instr 字段现算（`tgsi_to_nir.c` 的 `ttn_tex_coord_like_size`），单测 `tgsi_to_nir_txd` 核对；旧构建的驱动重编后复测 |
| 日志有 `without a translated VS/PS pair`，`vs` 与 `ps` 为空 | 驱动没有收到着色器绑定，也不满足任何一种替身条件；不是固定功能（那会先有 `$FF` 识别日志） | 这一笔已跳过、`Present` 不受影响。看同一行的计数：`create_*` 大于 0 而 `set_*` 都是 0 时，运行时没有把绑定交给驱动，按[渲染与采样状态](../../device/state/README.md#运行时拦下状态与着色器绑定的设备)判读；`set_*` 大于 0 时，绑定交过、之后被解绑或删掉 |
| 程序每帧报 `can't present device 0x80004001`，驱动日志里 `Present`/`Present1` 一次都没有 | 某个会被每帧调用的 DDI 返回了 `E_NOTIMPL`（绘制、Rename 等），运行时把它记成设备错误，下一次 `Present` 直接交回并把错误清零 | 按设备文档的"DDI 返回失败时运行时怎样处理"对照日志找第一个失败入口；本前端对"不支持"改为记一次并跳过 |
| 用户态驱动在 `panfrost_update_shader_state` / `panfrost_emit_texture_descriptors` 里访问冲突，崩溃码 `c0000005` | 释放了仍绑着的着色器 CSO，`ctx->prog[]` 指向已释放的变体，按垃圾 `info` 取纹理数。修后的驱动在删到仍绑着的 CSO 时写 `deleting shader … still bound to stage …`；这一行是修后才有的，旧构建的驱动不写它，旧日志没有这一行不能当作没走到这条路径的依据，按崩溃偏移与指令字节判 | 按 CSO 的绑定与释放次序那两条约束核对重翻与删除路径 |
| `ntdll` 报堆损坏（`c0000374`），故障模块是 `ntdll.dll` | 根因没有定名，之后两轮完整回归没有再出现。与 CSO 的那一条不是同一处证据链 | 见本文[未定根因的崩溃](#未定根因的崩溃) |

### 未定根因的崩溃

DirectX SDK 的示例在开发板上出现过四类崩溃，根因都不在"释放仍绑着的着色器 CSO"这一条上。之后两轮 D3D9 完整回归（驱动包 30.0.1109.350 与 30.0.1111.109，这几个示例两个架构各渲染满 900 帧）全部通过、崩溃事件 0，四类都没有再出现，但根因没有定名，见[应用回归的验证记录](../../testing/apps/testing.md)。下面逐项写当时的读数、已排除的假设与定名还缺的读数。四类里只有 `BasicHLSL` 打开详细日志那一项把崩溃处的指令字节与当前构建的同一条指令逐字节对上了，其余三项没有做逐字节核对，结论按 [推断] 记。

**`HDRPipeline` x64 的 `0xc13e7`：未定名**

- 开发板实测：故障模块 `rk3588gpu_umd_x64.dll` 26.0.8.0，崩溃码 `c0000005`，偏移 `0xc13e7`，退出码 -1073741819，启动后 68 秒记录到崩溃事件，脚本记的整轮运行是 85 秒（含启动轮询与结束等待，不是崩溃时刻）；同一窗口的内核日志没有 fault，也没有 TDR，即内核侧没有报错。
- 该偏移解到过 `pipe_buffer_map_range+0x27`，这个名字不能沿用。它出自与板上模块不是同一次构建的符号文件：同一份符号把 `BasicHLSL` 的偏移解到了错误的函数，按指令字节对回源码才发现真正的函数是 `panfrost_set_batch_masks_blend`（见下文“`BasicHLSL` 打开详细日志时的 `0x3e1e4c`”一项）。`0xc13e7` 处没有做同样的核对，那里只有一条 `mov eax, dword ptr [rdx+40h]`，不是函数入口，也没有能与源码对上的循环结构，无法用字节确认符号给出的函数名。
- 要定名还需：与板上模块同一次构建的符号文件，或一份崩溃转储（从栈上读出调用者）。

**`BasicHLSL` 打开详细日志时的 `0x3e1e4c`：读混合状态对象**

- 开发板实测：打开详细日志时崩溃在驱动内，崩溃码 `c0000005`，偏移 `0x3e1e4c`；详细日志关闭时同一示例在 `ntdll.dll` 里报堆损坏，见下文“`BasicHLSL`、`PostProcess` 的 `ntdll` 堆损坏”一项。
- 该偏移处的指令字节与当前构建的 `panfrost_set_batch_masks_blend` 内的同一条指令相同，落在函数内的 `0x2c` 偏移处：按 `batch->key.nr_cbufs` 遍历，逐个读 `ctx->blend` 的 `info[i].enabled`，再取 `batch->key.cbufs[i].texture`（`pan_helpers.c` 的 `panfrost_set_batch_masks_blend`）。
- 已排除：不是着色器 CSO。这条指令读的是混合状态对象与批次键，与 `ctx->prog[]`、着色器变体无关；释放 CSO 那个原因的表现是绘制路径按已释放变体的 `info` 取纹理数，崩溃点落在 `panfrost_update_shader_state` 与 `panfrost_emit_texture_descriptors` 里（见排障表）。
- [推断] 剩下的解释是 `ctx->blend` 在更新批次状态时为空或已失效，且批次键里还有渲染目标：`panfrost_set_batch_masks_blend` 的循环由 `batch->key.nr_cbufs` 定界，函数本身不检查 `ctx->blend` 是否为空，调用它的是 `pan_cmdstream.c` 的 `panfrost_update_state_3d`，只在 `ctx->dirty` 含 `PAN_DIRTY_BLEND` 时调用。绘制入口在每次绘制结束时把混合态解绑成 `NULL`，并把帧缓冲设成空（`D3D9Draw.cpp`）；紧随其后的批次状态更新因 `nr_cbufs` 为 0 不进循环，正常绘制走不到这条路径。要在混合态为空或已失效之后，仍带着渲染目标更新一次批次状态，读 `info[i]` 才会出错。
- 要定根因还需：一份崩溃转储，读 `ctx->blend` 与 `batch->key.nr_cbufs` 的取值；并看详细日志在崩溃前的最后几条，确认崩溃发生在绘制、清屏还是资源操作之后。

**`BasicHLSL`、`PostProcess` 的 `ntdll` 堆损坏（`c0000374`）：未定根因**

- 开发板实测：`BasicHLSL` x86 退出码 -1073740940、故障模块 `ntdll.dll` 10.0.26100.9444、偏移 `0x18`；x64 退出码 -1073740940、`ntdll.dll` 10.0.26100.9457、偏移 `0x0`；`PostProcess` x64 退出码 -1073740940、`ntdll.dll` 10.0.26100.9457。三次的内核日志都没有 fault，也没有 TDR。
- 已排除：不是释放仍绑着的着色器 CSO。那条证据链由三处偏移定下——`Instancing` x64 `0x44c61b`、`Instancing` x86 `0x41a48b`、`SkinnedMesh` x86 `0x418f0e`——三处的指令字节都对上了 `panfrost_update_shader_state` 与 `panfrost_emit_texture_descriptors` 里的同一条指令，崩溃码是 `c0000005`；三次堆损坏的崩溃码是 `c0000374`、偏移落在 `ntdll.dll` 里，故障模块不是驱动，堆损坏不在这条证据链上。UMD 日志不能用来排除这条原因：`deleting shader … still bound to stage …` 一行是修后的驱动才写的，这三次运行用的构建里没有这段代码，日志里没有这一行不代表没有走到那条路径。
- 是同一处还是两处的重复，现有读数不足以判断：`BasicHLSL` 的 x86 与 x64 两组读数（`ntdll.dll` 版本与偏移都不同）不可比，每个架构各只有一次堆损坏的读数，`PostProcess` 只取到 x64 的一次。要判断是否同一处，需要在同一架构上重复运行、取多次崩溃读数。
- 要定根因还需：能在堆被写坏那一刻看到内存的读数。两种取法：给示例开页堆（PageHeap）重新运行，让越界写在发生时立即报；或取一份崩溃转储，读被写坏的堆块与相邻分配。现在只有退出码、故障模块与偏移；UMD 日志以 `verbose=0` 运行，驱动侧的分配与释放也没有记录。D3D9 前端新增开关 `RK_UMD_HEAPCHECK=1`，在设备 DDI 入口与出口各校验一次进程堆，第一次失败写 DDI 名、调用序号与上一次通过的项后 abort（机制见[设备创建与函数表](../../device/create/README.md#进程堆校验rk_umd_heapcheck1)）；用它运行这一项比页堆更直接。

**`ParallaxOcclusionMapping` 的 `c0000409` 与 `c0000005`：未定根因**

- x86 开发板实测：崩溃码 `c0000409`（`STATUS_STACK_BUFFER_OVERRUN`），偏移 `0x8ce70`，退出码 -1073740791，应用日志另有事件 1001、类型 BEX。
- x86 的偏移 `0x8ce70` 只在当前构建的 x86 驱动上解过一次：解到 `x1abort_sigabrt+0x30`，该处指令是 `int 29h`（快速失败），其后为 `int 3` 填充。板上那次运行用的是没有做 CSO 解绑修复的构建，两次构建的偏移不相等（核对过的一组是板上 `0x3e1e4c` 对上当前构建的 `0x3e2d1c`），这一处没有做同样的指令字节核对，解名按 [推断] 记。按当前构建的这个读数，进程由 CRT 的 `abort` 结束，不是驱动在这里访问越界 [推断]。
- x86 已排除：不是访问冲突（码是 `c0000409`，不是 `c0000005`）；不是释放 CSO 那个原因（该原因的现象见排障表）；不是内核侧的设备丢失或超时（内核日志没有 fault，也没有 TDR）。
- x86 要定根因还需：与板上模块同一次构建的符号（先用指令字节核对 `0x8ce70` 落到哪一处），`abort` 之前的输出（断言文本、`MESA: error:` 一类的行），以及一份崩溃转储——从快速失败处往下的栈能读出调用 `abort` 的那一处。
- x64 开发板实测：崩溃码 `c0000005`，故障模块 `rk3588gpu_umd_x64.dll`，退出码 -1073741819；崩溃记录里这一项的偏移被截断成 `0x0`，没有可解的偏移，因此与 x86 那项不是同一处。崩溃事件分别在启动后 9 秒（x86）与 4 秒（x64）记录，脚本记的整轮运行都是 22 秒（含启动轮询与结束等待）。
- x64 要定根因还需：事件 1000 的完整参数或 WER 报告里的偏移；有偏移才能按前面的办法解。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderTranslate.cpp` | 两个 ForState 入口、对象字段更新、失败诊断日志 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c` | 翻译器本体：操作码表、解析、指令翻译、常量压缩、cso 创建 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.h` | 翻译请求与产物的结构（`nine_shader_info`）、常量槽数 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9Draw.cpp` | `D3D9UpdateTranslatedShaderState`（状态键重翻）、`D3D9SkipDrawWithoutShaderPair`（没有着色器对的绘制跳过） |
| `src/gallium/drivers/panfrost/pan_shader.c` | `panfrost_create_shader_state` 的 `tgsi_to_nir` 与编译 |
| `src/panfrost/lib/kmod/meson.build` | 单测注册（x64 主机档）：扫描、`tgsi_to_nir` 取数、varying 槽 |
| `src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader_test.c` | 翻译器本体的单测，注册在同目录 `meson.build`（`d3d10umd_d3d9_nine_shader`） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[设备与状态](../../device/README.md)（`D9-DEV`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：翻译链的接法、常量槽压缩、失败诊断的口径，设计选择。

## 术语

| 术语 | 定义 |
|---|---|
| ureg | TGSI 程序的构建接口；翻译器逐条指令向它发 TGSI |
| 常量槽压缩 | 首遍扫描记录用到的浮点常量槽，第二遍把槽重排成连续区间，减少常量缓冲占用 |
| 局部常量 | `def`/`defi`/`defb` 指令定义的常量；间接访问时随程序携带、绘制时叠加进常量缓冲 |
| 相对寻址 | 操作数下标经地址寄存器 `a0` 计算；迫使常量访问采用间接路径，关闭槽压缩 |
