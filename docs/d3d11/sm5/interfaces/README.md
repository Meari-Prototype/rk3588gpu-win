---
id: D11-SM5-IFACE
title: 接口与动态链接
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_iface.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_sm5.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderIfaceCb.h
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
  - mesa:src/gallium/auxiliary/tgsi/tgsi_ureg.c
---
# 接口与动态链接

把 D3D 的类与接口翻成 TGSI：函数体、函数表、接口声明、`fcall` 与 `this`，按隐藏常量缓冲槽 14 里的选择下标分派。

## 职责

- 负责：`dcl_function_body`、`dcl_function_table`、`dcl_interface`（含接口数组）与 `fcall` 的翻译。函数体沿用[子程序](../subroutines/README.md)（`D11-SM5-SUBR`）的机制：每个函数体是一条 `BGNSUB`…`RET`…`ENDSUB`，调用是一条 `CAL`。
- 负责：`fcall` 的分派。TGSI 没有间接 `CAL`，因此读出该类实例选中的函数表下标，对接口声明里列出的每张函数表各发一支 `if (选中下标 == 这一支的序号)`，分支里一条 `CAL` 调用目标函数体。
- 负责：隐藏常量缓冲槽 14 的布局：每个类实例的选择下标与 `this` 指针数据。布局见[设计](design.md)。
- 负责：六个 `*SetShaderWithIfaces`（VS / PS / GS / HS / DS / CS）的绑定：按布局把选择下标与 `D3D11DDIARG_POINTERDATA` 写进槽 14 的隐藏常量缓冲，再按阶段绑着色器。不带接口的着色器不绑槽 14。
- 负责：`this[i]` 与 `this[reg + imm]` 操作数，读槽 14 里第 `N + i` 个 `vec4`。接口数组的下标来自寄存器时 fxc 编出相对下标，立即数部分是接口的类实例基址。
- 负责：类数据成员 `cb[this.x][this.y]`。槽号是运行时值，翻成 TGSI 的常量缓冲维度间接（常量缓冲操作数的 `index[0]` 变相对下标）。
- 负责：接口成员纹理与采样器的相对下标（`t[reg + imm]`、`s[reg + imm]`）。前端按基址补声明，`tgsi_to_nir` 落成 `nir_tex_src_texture_offset` 与 `nir_tex_src_sampler_offset`，运行时槽号 = 基址 + 寄存器值。
- 负责：坏字节码的回错：未声明的接口与函数体、没有 `label` 的函数体、越界的表内下标、数组下标与 `this` 下标、重复的函数体、函数表与接口声明、接口声明里列出的函数表不存在。原因写英文与编号，不断言。
- 不负责：三条声明与 `fcall` 在解析层的读入。裸 DWORD 字段的读入与操作数记号分开，代码在解析层（`D11-SM5-PARSE`）；接口这一组的裸字段与翻译一起加。
- 不负责：`BGNSUB`、`ENDSUB`、`CAL` 在 `tgsi_to_nir` 里的实现，归子程序模块。

## 翻译链

| D3D | TGSI（前端） | NIR（`tgsi_to_nir`） |
|---|---|---|
| `dcl_function_body fb#` | 记下函数体号。`label fb#` 处发 `BGNSUB`，`ret` 处发 `RET`，下一段或程序末尾发 `ENDSUB` | 一个 NIR 函数，内联进调用处 |
| `dcl_function_table ft# = {fb…}` | 记下函数表号与表项（按 `fcall` 的表内下标排列） | — |
| `dcl_interface fp#[数组长度][表个数] = {ft…}` | 分配类实例基址：按声明顺序累加数组长度 | — |
| `fcall fp#[array][function]` | 读槽 14 的选择字，逐支 `USEQ` + `UIF` + `CAL` + `ENDIF` | 内联后的 `if` 链，每个分支一份函数体 |
| `this[i]`、`this[reg + imm]` | `CONST[14][N + imm]` + 相对寄存器 | `load_ubo`（槽 14 是 TGSI 的维度 14、NIR 的 UBO 14），偏移是 `(N + imm + 寄存器) * 16` |
| `cb[this.x][this.y]` | 常量缓冲 + 向量下标的相对寄存器 + 维度间接 | `load_ubo` 的 UBO 号与字节偏移都是运行时值 |
| `t[reg + imm]`、`s[reg + imm]` | `SVIEW[imm]` + 相对寄存器、`SAMP[imm]` + 相对寄存器 | `nir_tex` 的纹理与采样器偏移 |
| `label fb#` | `BGNSUB`（与 SM4 的 `label` 同一条路） | 函数边界 |

`fcall` 的接口操作数有两个下标维：`index[0]` 是接口号（`fp#` 的 `#`），`index[1]` 是数组元素下标（立即数或相对寄存器）。操作码记号后面的裸 DWORD 是函数表内的下标，也就是该类函数表里第几项。fxc 把每个调用点单独编一份函数体，因此表项按调用点排列，与反汇编里的 `label fb#` 一一对应。

## 隐藏常量缓冲槽 14

应用可用的常量缓冲槽是 0～13（[SDK: um/d3d11.h:370] 的 `D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT`），槽 15 已给 `rasterizer`（[着色器翻译](../../../d3d-umd/shader-translation/README.md) 的"共用数据"），因此接口用 14。它是前端与 `*SetShaderWithIfaces` 之间的私有数据，应用看不到。

布局以 `vec4` 为单位，`N` 是各接口声明数组长度之和，按声明顺序、接口内按数组下标递增编类实例号：

| 槽 14 的 vec4 | 内容 |
|---|---|
| `[i]`（`i < N`） | 第 `i` 个类实例选中的函数表下标。四个分量各放一个实例的选择下标（`vec4[0].x` 是实例 0，`.y` 是实例 1，依此类推），其余分量保留为 0 |
| `[N + i]` | 第 `i` 个类实例的 `this` 指针数据：`.x = uCBID`（4 位，常量缓冲槽号）、`.y = uCBOffset / 16`（向量下标）、`.z = uBaseTex`（7 位）、`.w = uBaseSamp`（4 位） |

- 选择下标与指针数据的来源是 `D3D11DDIARG_POINTERDATA`（[SDK: um/d3d10umddi.h:2123-2130]）与 `*SetShaderWithIfaces` 的 UINT 数组（[SDK: um/d3d10umddi.h:2328-2329]）。
- 指针数据的字段次序按 fxc 的字节码定，不是 DDI 位域的声明次序：成员纹理用 `this.z` 当纹理槽、`this.w` 当采样器槽（`t[r1.x + 0]`、`s[r1.y + 0]`）；类数据成员用 `this.yxyy` 取，随后 `cb[r1.y + 0][r1.x + 0]` 的 `index[0]` 是常量缓冲槽、`index[1]` 是向量下标（[SDK: um/d3d11TokenizedProgramFormat.hpp:1589-1600] 与 `ShaderTGSI.c` 的常量缓冲操作数翻译），因此 `this.x` 是 `uCBID`、`this.y` 是向量偏移。
- **`uCBOffset` 的单位两处文档不一致**：DDI 的 `D3D11DDIARG_POINTERDATA.uCBOffset` 写"字节"（[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ns-d3d10umddi-d3d11ddiarg_pointerdata]，"the offset, in bytes"），公共 API 的 `CreateClassInstance(ConstantVectorOffset)` 写"四个分量向量的偏移、不是字节"（[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11classlinkage-createclassinstance]）。shader 里的 `cb[槽][向量]` 要的是向量下标，因此**槽 14 的 `.y` 存 `uCBOffset >> 4`，由 `*SetShaderWithIfaces` 换算**；低 4 位不为 0 时按 D3D 的公共 API 语义属于坏输入，绑定入口记日志并按向量截断。12 位的字节偏移换算后是 0～255 个向量（4 KiB），这是槽 14 布局能表示的类数据范围。
- 声明成 `CONST` 的维度 14，用到时由前端声明范围 `0 … 2N-1`。`tgsi_to_nir` 把它换算成 UBO 号 13，收尾的 `nir_lower_uniforms_to_ubo` 再加 1，运行时看到的就是槽 14。
- 类实例上限 2048：预留 `2N` 个 `vec4`（`N = 2048` 时 4096 个 `vec4`，即 64 KiB，正好占满一个常量缓冲）。实际用到的是选择下标的 `4N` 字节加指针数据的 `16N` 字节（`N = 2048` 时 8 KiB 加 32 KiB，共 40 KiB），选择下标段按 `vec4` 对齐剩下的 24 KiB 是填充。常量缓冲的上限是 `D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT`（[SDK: shared/d3d11.h:890]，4096 个 `vec4`），2048 个实例占满整个常量缓冲。

## DDI 绑定

六个入口的签名相同（`PFND3D11DDI_SETSHADER_WITH_IFACES`，[SDK: um/d3d10umddi.h:2328-2329]）：设备、着色器、类实例个数、每个实例选中的函数表下标（`UINT` 数组）、每个实例的 `D3D11DDIARG_POINTERDATA`（[SDK: um/d3d10umddi.h:2123-2130]）。

| 阶段 | 入口 | 动作 |
|---|---|---|
| VS | `VsSetShaderWithIfaces` | 写槽 14，再走 `VsSetShader` |
| PS | `PsSetShaderWithIfaces` | 写槽 14，再走 `PsSetShader` |
| GS | `GsSetShaderWithIfaces` | 写槽 14，再走 `GsSetShader` |
| CS | `CsSetShaderWithIfaces` | 写槽 14，再走 `CsSetShader` |
| HS | `HsSetShaderWithIfaces` | 写槽 14，再走 `HsSetShader`（外壳与域的建与绑定见[外壳与域着色器的接口](../../tessellation/ddi/README.md)） |
| DS | `DsSetShaderWithIfaces` | 写槽 14，再走 `DsSetShader` |

- 写槽 14 的前提是着色器声明了槽 14（翻译时用到 `fcall` 或 `this`）。类实例个数 `N` 从翻译后的 TGSI 取：槽 14 声明成 `0 … 2N-1` 个 vec4，因此 `N` 是最后一个 vec4 下标加一的一半。没声明槽 14 的着色器不绑槽 14，绑着色器这条路径与改动前相同。六个阶段的着色器对象都保留翻译后的 TGSI 到 `DestroyShader`，计算着色器也不在建成后释放，因此 `CsSetShaderWithIfaces` 同样求得出 `N` 并写槽 14。
- 每个类实例写两处：选择下标的第 `i` 个字（`vec4[i / 4]` 的第 `i % 4` 个分量，字节偏移 `4i`）与 `vec4[N + i]` 的四个分量（`uCBID`、`uCBOffset >> 4`、`uBaseTex`、`uBaseSamp`）。没给到的实例留 0。
- 缓冲是 `2N` 个 `vec4`（`32N` 字节），写进一块 `PIPE_BUFFER` 资源（`PIPE_BIND_CONSTANT_BUFFER`、`PIPE_USAGE_DEFAULT`）再绑到该阶段的槽 14。资源的生命由 pipe 的常量缓冲状态持有：下一次绑定替换时释放，不跟着色器对象或设备一起释放，因此不需要另存缓冲。
- 类实例个数超过着色器声明的 `N` 时只写前 `N` 个并写原因：超出声明个数的选择字不属于布局，会落进 `vec4` 的填充区或指针数据段。运行时不会这样送，这是对上错着色器的防御。
- `uCBOffset` 的低 4 位不为 0 时按向量截断并写原因（DDI 写字节、公共 API 写向量，见[设计](design.md)）。
- `uCBID` 落在应用槽 0～13 之外时写原因：4 位字段能取到 14、15，那两个槽是隐藏的接口数据与 `rasterizer`。

## 回错

原因都用英文，一条着色器只留第一条。

| 情形 | 原因（示例） |
|---|---|
| `fcall` 的接口号没有声明 | `interface call refers to fp0, which is not declared` |
| 接口声明的表项不存在 | `interface 0 lists function table 3, which is not declared` |
| 表内下标超出该函数表的项数 | `fcall function index 1 is out of range for function table 0 (1 functions)` |
| 接口没有列出任何函数表却调用了它 | `interface 0 has no function table to call` |
| 函数体、函数表或接口声明重复 | `function body 0 is declared more than once` |
| `this[i]` 的 `i` 不小于类实例数 | `this[1] is out of range for 1 class instances` |
| 函数表列出未声明的函数体 | `function table 0 lists function body 5, which is not declared` |
| 函数表列出的函数体没有 `label` | `fcall site 0 (interface 0, function table 0, function index 0) calls function body 0, which has no label`；未被调用的表项是 `function table 0 lists function body 0, which has no label` |
| `fcall` 的数组下标超出该接口的数组长度 | `interface 0 has 2 class instances; index 5 is out of range` |
| `dcl_interface` 的 `TableLength` 与列出的函数表个数不一致 | `opcode D3D11_SB_OPCODE_DCL_INTERFACE (146) in ps_5_0: interface 0 declares TableLength 2 but lists 1 function tables` |
| 类实例总数超过上限 | `interface 0 adds 4 class instances; at most 2048 are supported` |
| 相对下标的资源没有 `dcl_resource`，指令也没带资源维度或返回类型 | `resource 0 is read with a relative index without a dcl_resource; the instruction must carry the resource dimension and the return type` |
| 同一资源槽已有形状不同的声明 | `resource 0 is declared as texture target 2 and read with a relative index as target 5` |
| DDI：类实例个数超过着色器声明的个数 | `PsSetShaderWithIfaces #0: hShader=… class instances=2 exceed the 1 declared by the shader, only the first 1 are written to slot 14` |
| DDI：`uCBOffset` 不是 16 的倍数 | `… class instance 0 uCBOffset=7 is not a multiple of 16, truncating to vector 0` |
| DDI：`uCBID` 超出应用槽 0～13 | `… class instance 0 uCBID=14 is outside the application slots 0..13, the hidden interface data or the rasterizer slot shares that slot` |
| DDI：隐藏缓冲无法创建或无法写入 | `… REJECT resource_create failed for 32 bytes (1 class instances), slot 14 is unbound`；上传失败时是 `REJECT cannot upload 32 bytes (1 class instances), slot 14 is unbound` |

- 运行时的选择下标理论上总在 `0 … 表个数-1` 以内。超出时没有任何分支命中，函数体不执行；D3D 的运行时不会这样送，因此不另设回错。
- 旧 TEX 指令（`TEX`、`TXB` 等）的相对下标仍按原样回 `indirect sampler / resource index`。`d3d10umd` 不发这几条指令；主仓库的单测把这条回错当判据，因此只让 D3D 风格的取数指令（`SAMPLE*`）接住相对下标。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_iface.c` | 接口状态；四条指令的翻译；槽 14 的声明与取值；`fcall` 的分派；`this[i]` |
| 同目录 `ShaderTGSI.c` | 资源与采样器操作数的相对下标；按样本指令的扩展记号补声明采样视图；`this` 操作数的分派；CAL/BGNSUB 登记表开放给本模块 |
| 同目录 `ShaderTGSI_sm5.c` | 四条指令交给本模块 |
| 同目录 `ShaderParse.c`、`ShaderParse.h` | 三条声明与 `fcall` 的裸 DWORD 字段 |
| 同目录 `ShaderSM5_test.c` | 本模块的用例与语料期望 |
| 同目录 `ShaderIfaceCb.h`、`Shader.cpp` | 槽 14 的装填（纯函数 `ShaderIfaceCbPack`，输入 N、类实例数、选择下标与指针数据，输出 2N 个 vec4 与原因）；六个 `*SetShaderWithIfaces` 的绑定（`IfaceCbBind`，外壳与域两项落到同文件的 `HsSetShader` / `DsSetShader`） |
| 同目录 `Device.cpp` | 六个 `*SetShaderWithIfaces` 填进 11.1 设备函数表（`FillDeviceFuncs11_1`） |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | 采样视图与采样器相对下标落成偏移源 |
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_ureg.c` | `CONST` 的维度 + 相对下标、`UIF`/`CAL` 的修补标号（已有） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：槽 14 的布局、四条指令的翻译、分派与相对下标的做法、约束与设计选择。
- [testing.md](testing.md)：用例、判据、手写输入的来历、语料结果与开发板测试。
