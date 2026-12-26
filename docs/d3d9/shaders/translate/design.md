# 翻译出口的设计

本文件写翻译链的接法、翻译器的内部结构与常量槽压缩，以及设计选择。

## 概述

翻译分五段接力：入口层（`D3D9ShaderTranslate.cpp`）校验字节码、组装翻译请求 `nine_shader_info`、调 `nine_translate_shader`、把产物拆进着色器对象；翻译器内部按"解析操作数 → 分配寄存器 → 按操作码表逐条翻译 → 记录声明与输出"的次序遍历令牌流，产出 ureg 程序；出口把 ureg 交给 `pipe->create_vs_state` / `create_fs_state`，panfrost 的 `tgsi_to_nir` 接手后半段。所有微模块共用翻译器上下文 `shader_translator`：版本、处理器类型、寄存器表、局部常量表与操作码信息表。

依赖：[设备创建与函数表](../../device/create/README.md)（`D9-DEV-CREAT`）与[用户态公共层 › Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）。翻译入口由着色器建删 DDI 调用，gallium 上下文由建设备建出；TGSI 的下半段（`tgsi_to_nir` 与编译）由 panfrost 提供，编译链不可用时翻译出口无法上板验证。

## D9-SHD-XLAT-ENTRY 出口与建着色器

### 触发条件

建着色器 DDI（`pfnCreateVertexShaderFunc`、`pfnCreatePixelShader`）按缺省状态翻译一次。绘制前状态键变化时重翻；顶点着色器与像素着色器的键已经在各自的变体槽里时直接换回那一份，不重翻（见下文"顶点着色器的变体槽"与"像素着色器的变体槽"）。

前端另有三类不经过翻译器的着色器对象：为已变换顶点生成的 POSITIONT 顶点着色器（`D3D9Draw.cpp` 的 `D3D9CreatePositionTPsInputFixedFunctionVs`、`D3D9CreatePositionTDiffuseFixedFunctionVs`）与点精灵的几何着色器（`D3D9CreatePointPositionGs`）。前者按视口、深度范围、输入表与雾/COLOR0 标志缓存在设备上（见下文"POSITIONT 辅助顶点着色器的缓存"），点精灵的几何着色器仍每笔点绘制新建。第三类是坐标环绕的几何着色器（`D3D9WrapGs.h` 的 `WrapGsBuild`），只在 `WRAP0`～`15` 有非零取值时用到，按键缓存在设备上，见[渲染与采样状态](../../device/state/README.md#坐标环绕)。

### 流程

1. 入口校验：对象类型与字节码长度按 4 字节对齐；版本令牌的处理器段（`0xfffe` 顶点、`0xffff` 像素）不符返回 `E_INVALIDARG`。
2. 组装 `nine_shader_info`：状态参数（雾、positionT、裁剪面掩码、投影计数、采样器类型、fetch4 一族）、固定功能识别结果、常量基址。
3. `nine_translate_shader`：版本门（SM3.0 为止）→ `parse_shader` 遍历令牌流 → 未用间接常量访问时做常量槽压缩重编（第二遍按重排表翻译）→ 局部常量收集 → 常量区间声明 → `nine_ureg_create_shader` 产出 CSO。
4. 入口把 CSO、状态键、常量区间、局部常量、输入映射与采样器信息拆进 `D3D9Object` 的 `translated_*` 字段；这一份是这个对象的当前变体。键变化时先查变体槽：命中就把槽里那份换回当前字段、当前这份存回同一槽（不碰 pipe），未命中才把当前这份挪进槽、重新翻译。
5. 失败时 `D3D9LogShaderTranslateFailure` 按限频写诊断行（前 8 次都写、之后每 64 次一次），建着色器路径把失败交回运行时。

### 失败诊断的依据

`first_unsupported` 来自 `D3D9ShaderScan.h` 的 `FindFirstUnsupportedOpcode`：操作码不在 86 行表里、或在表里但版本段不盖本版本时上报；扫描在截断、参数化操作码长度字段为 0 这类无法推进的流上停，停点不作为不支持的操作码上报。`tgsi2nir` 原因来自 `tgsi_to_nir_last_error`，只有 NIR 侧拒收（`create_*_state` 返回空）时才有值。

### 顶点着色器的变体槽

同一个顶点着色器对象按翻译键同时留四份结果。翻译键由三段组成：雾、强制 POSITIONT（当前顶点声明里有 `POSITIONT`）、用户裁剪面掩码；键与槽的选择在 `D3D9StateConvert.h` 的 `VertexShaderTranslateKey` 与 `VertexShaderVariantSlot`。当前在用的那一份放在 `D3D9Object` 的 `translated_vs_*` 字段，其余放在 `vs_variants` 数组（`D3D9Private.h` 的 `D3D9TranslatedVsVariant`），槽的键记在 `vs_variant_keys`，空槽的键是 `VS_KEY_EMPTY`（0 是合法键，不能用 0 表示空）。未命中时先找空槽，四个槽都占满时按 `vs_variant_recycle` 轮转覆盖最旧的一槽，被覆盖的那一份解绑并删除 CSO。翻译失败时对象不动。

除翻译键外，变体还按当前像素着色器的 GENERIC 换槽表区分（见下文"varying 的 GENERIC 槽"）：表存在 `translated_vs_varying_map` 与变体的 `varying_map` 里，键相同而表不同的槽不算命中。顶点着色器要用像素着色器翻译时填出的表，`D3D9UpdateTranslatedShaderState` 因此先翻像素着色器、再翻顶点着色器。POSITIONT 辅助顶点着色器的缓存键同样带这张表（`PositionTVsKey` 的 `varying_map`）。

需要多份的原因：两个 HDR 示例一帧里同一个顶点着色器按顶点声明在两种键之间交替 11 次（`position_t=1` 的全屏后勤绘制、`position_t=0` 的场景网格）。只留一份时每次切换都重翻，删掉旧 CSO 再建新的；panfrost 建一次顶点着色器 CSO 会编两份程序（主变体与下面那份给几何着色器用的软件变体），日志 `software variant … compiled` 行的编号 60 秒内涨到 `#7104`；能确证的是这个编号随帧数持续增长，不是精确编译次数，帧率掉到每秒 2～4 帧。

D3D9 没有几何着色器阶段。日志里的 `software variant for a following geometry shader` 是 panfrost 在**建顶点着色器 CSO 时无条件**编的（`pan_shader.c` 的 `panfrost_create_shader_state`），与之后绑不绑几何着色器无关；本前端只在两种绘制上绑几何着色器：点精灵（`D3D9Draw.cpp` 的 `D3D9CreatePointPositionGs`，只在 `MESA_PRIM_POINTS` 时进入）与坐标环绕（`D3D9GetWrapGs`，只在 `WRAP0`～`15` 有非零取值时进入）。所以减少这份无用的编译只能靠少建 CSO，也就是上面的变体槽。

### POSITIONT 辅助顶点着色器的缓存

`DrawPrimitive2` 一类入口交来的是运行时已变换的顶点（`runtime_transformed_vertices`）。当前声明带 `POSITIONT` 且像素着色器可用时，`D3D9DrawDiffuse` 不看应用绑的顶点着色器，按像素着色器实际读的输入生成一份只做屏幕坐标换算与透传的顶点着色器（`D3D9CreatePositionTPsInputFixedFunctionVs`；声明只有 POSITIONT 与 COLOR0 且没绑纹理时用 `D3D9CreatePositionTDiffuseFixedFunctionVs`）。生成的 TGSI 只取决于视口（`X`、`Y`、`Width`、`Height`）、深度范围（`MinZ`、`MaxZ`）、输入用途表、是否输出顶点雾与 COLOR0 是否在声明里。

这组取值做成缓存键 `d3d10umd_d9state::PositionTVsKey`（`D3D9StateConvert.h`），设备上留 32 槽；命中复用，未命中才建一份，槽满时按 `PositionTVsVariantSlot` 轮转覆盖最旧的一槽，被覆盖的那一份先解绑再删除；留在槽里的活到拆设备（`D3D9Draw.cpp` 的 `D3D9DestroyDrawState` 收回），绘制结束只解绑。槽数取 32 的依据是开发板实测的键集合：稳态一帧的视口有 640x480、160x120、64x64、16x16、4x4、1x1、162x122、82x62、80x60 九种，160x120 的 11 笔后勤绘制又按像素着色器的输入表分成几组。

开发板实测（x64 `HDRLighting`）：打开计时约 35 秒里新建约 1,472 个顶点着色器 CSO，每帧约 23 笔全屏后勤绘制各建一份、画完即删，每份约 7.7 ms；换帧缓冲那一次绘制的 `fb_us` 中位数 7,709 us，`cso_us` 合计 11.9 s。同一组键再次出现时命中、不再生成；键集合超过 32 槽时按轮转覆盖，被覆盖的键再出现时重建。

### 像素着色器的变体槽

像素着色器的翻译键由绘制前比较的七组字段组成：主键（雾使能与模式、zfog、投影、平面着色、ps1x 采样类型）、alpha 测试位段、采样类型覆盖与掩码、fetch4 的三个位段。键与槽的选择在 `D3D9StateConvert.h` 的 `PixelShaderTranslateKey` 与 `PixelShaderVariantSlot`。

同一个像素着色器对象按这组键同时留四份结果：当前在用的那一份放在 `D3D9Object` 的 `translated_ps_*` 字段，其余放在 `ps_variants` 数组（`D3D9Private.h` 的 `D3D9TranslatedPsVariant`），槽的键记在 `ps_variant_keys`，空槽的 `occupied` 为 0（主键 0 是合法键）。命中时两份互换，不访问 pipe、不重建 CSO；未命中时先找空槽，四个槽都占满时按 `ps_variant_recycle` 轮转覆盖最旧的一槽，被覆盖的那一份解绑并删除 CSO。翻译失败时对象不动。

开发板实测（x64 `HDRLighting`）：同一个像素着色器在 alpha 测试开关的两种键之间切换；加变体槽之前实测，每次切换都重翻、删建 CSO（每份约 7.7 ms）；同一份逐调用日志里 `alpha_test=1 alpha_func=5` 与 `alpha_test=0 alpha_func=8` 交替出现。后勤绘制的采样类型覆盖 `0x2/0x1`、`0x12/0x3`、`0x492/0xf` 也各是一份变体。

## D9-SHD-XLAT-PARS 操作数解析与翻译

### 流程

1. `parse_instruction` 按操作码表的参数数读目的与源操作数；谓词化的指令多读一个谓词操作数。
2. `sm1_parse_dst_param`/`sm1_parse_src_param` 拆令牌：寄存器文件、下标、写掩码、修饰符、相对寻址标志；立即数由 `sm1_parse_immediate` 读出。
3. `tx_src_param` 应用源修饰符（`NEG`、`BIAS`、`SIGN`、`COMP`、`X2`、`ABS`、`DW`/`DZ` 等，PS 1.4 与 SM3 各有自己的可用集）并按写掩码收窄 swizzle；谓词操作数的 `NOT` 修饰（`!p0`）只取反一次；`tx_dst_param` 应用目的修饰符（饱和、移位、质心）。
4. 相对寻址的操作数经 `ureg_src_indirect` 挂上地址寄存器。

### 令牌流的上界

翻译器按运行时交来的字节码长度读令牌：入口把对象的字节数填进 `nine_shader_info` 的 `byte_size`，翻译器据此计算缓冲末尾。读到末尾仍没有 END 令牌、注释块的长度字段越过末尾、SM2 起的指令长度字段越过末尾、`def` 一族的立即数被截断时，翻译失败（`D3DERR_INVALIDCALL`），不读缓冲之外的内存。SM1 的指令没有长度字段，按操作码表的参数数读，同样不越过末尾。运行时在建着色器之前已经校验过字节码，合法程序不会走到这些判定；判定只防坏字节码读越界。

## D9-SHD-XLAT-REGS 寄存器与流程结构

### 流程

1. 临时寄存器 `tx_temp_alloc` 按指令下标复用；每条指令结束后 `num_scratch` 清零，指令内的 `tx_scratch` 临时不跨指令存活。
2. 地址寄存器 `tx_addr_alloc` 对应 `a0`；纹理坐标 `tx_texcoord_alloc` 按声明的 usage 落位。
3. 流程结构：`tx_bgnloop`/`tx_endcond` 维护循环与条件栈（深度上限 64），循环计数与步长经 `tx_get_loopctr`/`tx_get_loopal` 读取，`aL` 是全着色器一个临时寄存器（见下文"子程序 › `aL`"）；谓词化的指令经 `predicate_tmp`/`predicate_dst` 一对临时寄存器实现。
4. 局部常量 `tx_lconstf`/`tx_set_lconstf` 一族收集 `def`/`defi`/`defb`；间接常量访问开启时局部浮点常量由 `nine_shader_info` 传出，绘制时叠加进常量缓冲。常量槽压缩重编前与翻译结束时，局部浮点、整数、布尔常量表与子程序调用表一并释放。

### 寄存器号与嵌套深度的上限

操作数的寄存器号按寄存器文件与着色器版本核对（`sm1_reg_limit`），`dcl` 声明的寄存器号同样核对；超出时翻译失败，不越过翻译器的寄存器数组。上限按 D3D9 各版本的寄存器个数，且不超过翻译器数组的容量：

| 寄存器文件 | 上限（个） |
|---|---|
| `a0`（顶点）与 `t#`（像素，与 `a0` 同一文件号） | 顶点 1；像素 2.0 起 8、1.4 为 6、更早为 4 |
| `v#` | 顶点 16；像素 3.0 为 10、更早为 2 |
| `oPos`、`oFog`、`oPts` | 3 |
| `oD#`、`oC#` | 4（数组容量） |
| `o#`（顶点 3.0）与 `oT#`（更早） | 3.0 为 12、更早为数组容量 8 |
| `c#` | 本次翻译允许的浮点常量数（像素 3.0 为 224） |
| `i#`、`b#` | 16 |
| `s#` | 顶点 4、像素 16 |
| 子程序标号 `l#` | 2048 |

循环与条件嵌套超过 64 层、没有开头的 `endloop`/`endrep`、`else`/`endif` 同样翻译失败。运行时校验过的字节码不会超出这些上限；判定只防坏字节码越过数组。断言在发布构建里不生效，因此这些位置用判定，不用断言。

### 子程序

D3D9 的 `label l#` 开始一个子程序，`call l#` 与 `callnz l#, b#/p0` 调用它，子程序以 `ret` 结束；指令语义按移植来源（Gallium Nine 删除前的 `nine_shader.c`）。翻译成 TGSI 的子程序：

1. `label l#` 发 `BGNSUB`（前一个子程序还开着时先发 `ENDSUB`），记下标号对应的 TGSI 指令号；
2. `call`/`callnz` 发 `CAL` 并把（标号、指令号）记进调用表，`callnz` 外包条件；
3. 翻译结束时收最后一个 `ENDSUB`，按调用表把每条 `CAL` 的目标回填成对应 `BGNSUB` 的指令号（`ureg_fixup_label`）；
4. `ret` 按位置分四种：
   - 后面紧跟 `end`：不发（子程序由 `ENDSUB` 收尾，主程序由收尾写出）；
   - 子程序里：发 `RET`，返回调用方；
   - 主程序最外层、后面紧跟 `label`：主程序到此结束，不发 `RET`；这个着色器用了收尾子程序时，在这里发一条到收尾子程序的 `CAL`（主程序的最后一条指令必须发在第一个 `BGNSUB` 之前）；
   - 主程序的其他出口（在条件块或循环里，或最外层但后面不是 `label` 的 `ret`）：先发到收尾子程序的 `CAL`，再发 `RET`，并记下这个着色器用了收尾子程序。

标号超过上限、同一标号定义两次、`label` 出现在循环或条件块里、调用的标号没有定义时，翻译失败。`tgsi_to_nir` 把每个 `BGNSUB` 建成一个 NIR 函数、`CAL` 建成调用；调用不存在的 `BGNSUB` 时它会回错（`CAL to label …, which has no BGNSUB`），回填保证不会走到这一步。

### 收尾子程序

主程序的每个出口都要走一遍翻译尾段（[声明、输出与翻译尾段](#d9-shd-xlat-decl-声明输出与翻译尾段)的雾、alpha 测试与颜色输出、点大小、positionT 与裁剪面）：ps_3_0 的颜色在尾段才从临时寄存器写进 `oC0`，在条件块里的 `ret` 处提前 `RET`，`tgsi_to_nir` 存输出后返回，颜色根本写不到。尾段也不能复制一份接在条件块里：`tgsi_to_nir` 只在第一个 `BGNSUB` 处记一次主程序的构建器，主程序的指令必须排在第一个 `BGNSUB` 之前。所以把尾段做成一个子程序，由主程序在每个出口调用：

1. 尾段本体在 `tx_emit_epilogue`（`shader_add_ps_fog_stage`、`shader_add_ps_alpha_test_stage`、颜色与顶点各输出的写出），只有这一份；
2. 第一次遇到主程序这些提前出口的 `ret` 时置 `epilogue_used`；有它时 `tx_finish_subroutines` 关掉最后一个 D3D 子程序之后发 `BGNSUB`、调 `tx_emit_epilogue`、`ENDSUB`，再回填调用表里全部 `CAL`；
3. 收尾子程序用内部标号 `NINE_EPILOGUE_LABEL`（等于 `NINE_MAX_LABELS`，D3D 字节码的 `l#` 号取不到它），占 `label_insn` 扩出来的一格，与 `l#` 一样经调用表回填；
4. 没有条件块或循环里的 `ret` 的着色器不建收尾子程序，尾段照旧直接接在主程序末尾，翻出的 TGSI 与加这条处理之前逐条相同；
5. `tgsi_to_nir` 一侧的配套改动：主程序的最后一条指令是到收尾子程序的 `CAL`，`nir_inline_functions` 内联后把这个节点删掉，之前记下的构建游标悬空，末尾的 `ttn_add_output_stores` 会写空指针；`ttn_compile_init` 在内联与 `nir_remove_non_entrypoints` 之后把游标挪回主程序体末尾。

### `aL`

`aL` 是 `loop aL, i#` 的循环计数，子程序在循环里被调用时读到的是调用方的计数。它在整个着色器里只有一份（D3D9On12 的 `vsconv.cpp` 同样只分配一个 `aL` 临时寄存器，读它的两处都读这一个），不是每层循环一个：

1. 全着色器的 `aL` 是 `tx_get_al` 建的临时寄存器（`ureg_DECL_temporary`，第一次用到时声明一次），当前计数在 `.y`；`D3DSPR_LOOP` 源与经它做的相对寻址（`c[aL + n]`、`v[aL + n]`）都读它；
2. `loop aL, i#` 在 `BGNLOOP` 之前把全着色器的值存进本层新增的保存寄存器，每轮在出口判断（`BRK` 所在的条件块）之后把本层 `aL.y` 抄进全着色器的 `.y`：循环体与它调用的子程序读到的都是当前迭代的计数；
3. `endloop` 之后（含 `break` 出循环的路径）把保存值抄回全着色器。存的是进入循环前的值而不是外层循环当前的寄存器，外层循环在调用方（子程序里的循环）时同样恢复得对；
4. 每层的循环计数 `rL` 与 `aL` 仍是本层的局部临时寄存器，`rep`/`endrep` 没有 `aL`，不碰它。

不在任何循环里调用的子程序读 `aL` 读到的是最近一次写入的值或未初始化的寄存器：D3D9 没有定义这种情况，翻译不判失败。

## D9-SHD-XLAT-OPS 操作码表与指令翻译

### 流程

1. `inst_table` 共 86 行，每行记操作码、TGSI 对应、顶点与像素各自的版本段、参数数与翻译函数；`create_op_info_map` 按当前版本建"操作码值 → 表行"的索引。
2. 操作码不在表里、或版本段不覆盖当前版本时翻译失败（`D3DERR_INVALIDCALL`），不跳过这条指令：跳过会建出少一条指令的着色器，SM1 的指令又没有长度字段，跳不过它的参数令牌。扫描按同一判据上报首个不支持的操作码，写进失败日志。
3. 通用翻译 `NineTranslateInstruction_Generic` 覆盖一元、二元、三元与标量算术；矩阵乘（`m3x2`～`m4x4`）按行拆成多次 `Mkxn` 翻译；`MIN`/`MAX` 共用一个模板。
4. 专用翻译覆盖纹理取数族（`TEXLD` 的投影与偏置变体、`TEXLDL`、`TEXLDD`、PS 1.x 的 `TEX`）、比较选择（`CMP` 的 NaN 口径按有序比较后选择实现）、流控与子例程。

## D9-SHD-XLAT-DECL 声明、输出与翻译尾段

### 流程

1. 顶点输入按声明的 usage 查找（`nine_find_vs_input`），usage 到内部声明码的映射在 `nine_d3d9_to_nine_declusage`；像素输入按输出记录对齐。
2. 输出记录 `nine_record_outputs` 记下每个输出的 usage，供后续阶段与顶点处理（process_vertices）的流输出信息使用。
3. 插值模式按语义取：位置与法线线性、颜色按颜色插值、其余透视。
4. 翻译尾段按状态参数挂接：顶点侧的位置变换（positionT 的逆视口换算）、点大小钳制与 `always_output_pointsize`、裁剪面测试；像素侧的雾混合（线性、指数、指数平方、顶点雾）与 alpha 测试丢弃。语义细节见[D3D9 专有语义](../semantics/README.md)。

### varying 的 GENERIC 槽

vs_3_0 的输出与 ps_3_0 的输入按（用途、下标）配对。用途与下标换成 TGSI 语义的式子在 `D3D9Varying.h` 的 `d3d9_varying_semantic`，翻译器（`sm1_declusage_to_tgsi`）与前端生成的着色器（`D3D9Draw.cpp` 的 `D3D9NineDeclUsageToTgsi`）共用：POSITION0、COLOR0、PSIZE 与 TEXCOORD0～7（屏支持 TEXCOORD 语义时）有专用语义，其余是 GENERIC，下标 POSITION/POSITIONT 为 10 × 下标 + 7，COLOR 为 10 × (下标 − 1) + 8，TEXCOORD 为下标，FOG 为 16，BLENDWEIGHT、BLENDINDICES、NORMAL、TANGENT、BINORMAL、TESSFACTOR、DEPTH 为 10 × 下标 + 19～25。式子的下标可到 175（DEPTH15），`tgsi_to_nir` 只有 32 个 GENERIC 槽（`VARYING_SLOT_VAR0`～`VAR31`），不小于 32 的声明整条回错。会落到 32 及以上的有 POSITION 与 POSITIONT 下标 ≥ 3、COLOR ≥ 4、BLENDWEIGHT、BLENDINDICES、NORMAL ≥ 2，TANGENT、BINORMAL、TESSFACTOR、DEPTH ≥ 1。

一对着色器真正用到的 varying 不超过像素着色器的输入数（ps_3_0 只有 v0～v9），槽号因此按像素着色器的输入分：

1. 像素着色器按 DCL 的先后登记 GENERIC 输入（`d3d9_varying_map_add_input`）：式子的下标小于 32、没被先登记的输入占用、也不是别的用途的保留槽时照用；否则从 31 往下取第一个空槽，把（用途、槽）记进换槽表 `translated_ps_varying_map`。
2. 顶点着色器的 GENERIC 输出、生成的 POSITIONT 顶点着色器与大点、坐标环绕几何着色器的输出按同一张表取槽（`d3d9_varying_output_slot`）：表里有的取表里的槽；不在表里的照式子；下标不小于 32、落在表里分出去的槽上、或占了别的用途的保留槽的输出说明像素着色器不读，写进临时寄存器、不声明输出。

保留槽是翻译器自己写的固定下标：0（TEXCOORD0，屏不支持 TEXCOORD 语义时）、8（COLOR1，vs_3_0 没写 COLOR1 时补 0）、15（大点几何着色器读的点大小副本）、16（雾）。式子落在这几个槽上的别的用途（TEXCOORD8 在 8、TEXCOORD15 在 15）同样经表换槽，不再与保留槽重叠。像素着色器没有这几类输入时表为空，各项槽号与式子相同，翻出的 TGSI 与不换槽时相同。`nine_d3d9_to_nine_declusage` 对 TESSFACTOR、DEPTH 保留下标，各下标的槽不同。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 日期 | 依据 |
|---|---|---|---|---|
| 翻译器取自 Gallium Nine 删除前的 `nine_shader.c`，输出 TGSI | SM1～SM3 的指令语义与 86 行操作码表已在该实现里齐全；自写翻译器要重核全部指令语义 | 依 D3D10/11 前端的方式自写 SM1 翻译 | 2026-09-26 | 移植来源 `ref/virtio-win-mesa` 的同名文件（[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/d3d9/D3D9NineShader.c]） |
| TGSI 经 `tgsi_to_nir` 进 NIR，与 D3D10/11 同一条编译链 | panfrost 只需一条 NIR 输入路；`tgsi_to_nir` 已携带本项目的补丁 | 翻译器直出 NIR | 2026-10-27 | `pan_shader.c` 的 `panfrost_create_shader_state` |
| 常量槽压缩重编 | 未用间接访问时把用到的浮点槽重排成连续区间，常量缓冲占用最小；两遍翻译复用同一解析器 | 保留原始槽号（浪费常量缓冲） | 2026-09-26 | 移植来源的 `nine_translate_shader` 重编段 |
| 失败日志写版本与首个不支持的操作码 | 字节码翻译失败时，光有返回码查不出是哪条指令；版本加操作码能直接对回指令表 | 只写返回码 | 2026-10-27 | `D3D9ShaderTranslate.cpp` 的 `D3D9LogShaderTranslateFailure` |
| 失败日志前 8 次全写、之后每 64 次一次 | 绘制路径按状态键反复重翻同一着色器，逐次写会刷屏；前 8 次全写保证首发现场可查 | 每次都写 | 2026-10-27 | 与 D3D10/11 前端 `ShaderCreateFailed` 同口径 |
| 状态键重翻而不是每状态一份 CSO（顶点与像素着色器各另有四槽变体缓存） | 一个程序的状态组合在会话内有限（雾、裁剪面、alpha 测试等），单 CSO 换键开销小；多 CSO 的键集合难设上限。改为四槽后仍不设上限，最旧的槽轮转覆盖 | 每状态组合缓存一份 CSO | 2026-10-27 | `D3D9Draw.cpp` 的 `D3D9UpdateTranslatedShaderState` |
| 顶点着色器同时留四份变体，命中时互换而不重建 CSO | 同一个顶点着色器在 POSITIONT 的全屏绘制与 POSITION 的网格之间一帧交替 11 次；只留一份时每次切换都重翻、删建 CSO，panfrost 建一次 CSO 就重编主变体与给几何着色器用的软件变体两份程序（开发板每秒 2～4 帧） | 保持单键单 CSO | 2026-11-10 | 开发板实测：`software variant … compiled` 行编号 60 秒内涨到 `#7104`（不是精确编译次数），逐调用日志里同一个 `shader=0x120A900` 的 `position_t=1`/`0` 交替、`cso=` 在两个地址间来回 |
| POSITIONT 辅助顶点着色器按状态键缓存 32 槽 | 全屏后勤绘制走 `DrawPrimitive2`，前端按视口、深度范围、像素着色器输入表与雾/COLOR0 标志生成顶点着色器，此前每笔新建、画完即删；同一组取值每帧重复 | 每笔新建再删除 | 2026-11-10 | 开发板实测：x64 `HDRLighting` 约 35 秒新建约 1,472 个顶点着色器 CSO，每帧约 23 笔后勤绘制各一份、每份约 7.7 ms；批次计时 `cso_us` 合计 11.9 s |
| 像素着色器同时留四份变体，命中时互换而不重建 CSO | 同一个场景像素着色器在 alpha 测试开关的两种键之间切换；加变体槽之前实测，每次切换都重翻、删建 CSO（每份约 7.7 ms）；后勤绘制的采样类型覆盖也各是一份变体 | 保持单键单 CSO | 2026-11-10 | 开发板实测：逐调用日志里 `alpha_test=1 alpha_func=5` 与 `alpha_test=0 alpha_func=8` 交替、`cso=` 在两个地址间来回；批次计时 `cso_us` 合计 11.9 s |
| GENERIC 下标按像素着色器的输入换进 0～31（无参考，nine 上游没有这一步） | `tgsi_to_nir` 只有 32 个 GENERIC 槽，式子给出的下标可到 175；一对着色器用到的项不超过 ps_3_0 的十个输入，按像素着色器的 DCL 分槽、顶点一侧照表取，不常见的组合也能链接，常见的组合槽号不变 | 改成全局固定的压缩式子（14 种用途 × 16 个下标装不进 32 个槽）；把下标不小于 32 的声明当失败 | 2026-11-15 | `D3D9Varying.h`；`tgsi_to_nir.c` 的 GENERIC 槽数 |
| `always_output_pointsize` 按 panfrost 能力开关 | panfrost 的点图元需要程序写点大小；不开时无点程序多一条无用输出 | 恒输出点大小 | 2026-10-27 | `nine_translate_shader` 读取的 `driver_caps.always_output_pointsize` |
| TGSI→NIR 坐标族源（TXD 的梯度、纹理偏移）的长度按 instr 字段现算 | `nir_tex_instr_create` 用 `gc_alloc` 建 src 数组、不清零，`nir_tex_instr_src_size` 按槽里的 `src_type` 判型，而坐标族源的 `ddx`、`ddy`、`offset` 三个槽在取长度时未赋值——读到堆垃圾：恰为 texture/sampler_handle 的枚举值时长度返回 0，`nir_component_mask` 对 0 分量数断言、进程结束；其余取值把源截错长度、NIR 校验不过。垃圾随堆布局变，同一份 TGSI 两次翻译与两个架构的结果都可以不同 | 经 `nir_tex_instr_src_size` 取长度 | 2026-11-08 | `tgsi_to_nir.c` 的 `ttn_tex_coord_like_size`；`nir.c` 的 `nir_tex_instr_src_size` 与 `nir_tex_instr_create` |
