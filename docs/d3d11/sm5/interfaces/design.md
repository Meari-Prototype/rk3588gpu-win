# 接口与动态链接的设计

本文件写槽 14 的布局、四条指令的翻译、`fcall` 的分派、相对下标的做法，以及约束与设计选择。

## 概述

D3D 的接口由三条声明与一条调用组成：

- `dcl_function_body fb#`：声明一个函数体。函数体本身排在程序的末尾，以 `label fb#` 开始、以 `ret` 结束。
- `dcl_function_table ft# = {fb…}`：一张函数表，按 `fcall` 的"表内下标"列出函数体。fxc 为每个调用点编一份函数体，因此表项就是各个调用点在该类型下的实现。
- `dcl_interface fp#[数组长度][表个数] = {ft…}`：一个接口。数组长度是类实例个数，表个数是运行时可以选的实现个数。
- `fcall fp#[array][function]`：调用第 `array` 个类实例选中的函数表的第 `function` 项。

哪张函数表被选中由运行时给：每个类实例一个 UINT（函数表下标），与一份指针数据（`this`），由 `*SetShaderWithIfaces` 送进来（[SDK: um/d3d10umddi.h:2328-2329]）。前端把它们放进隐藏常量缓冲槽 14，翻译时按布局取值。

## 槽 14 的布局（定稿）

`N` 是各接口声明数组长度之和。类实例号按接口声明顺序、接口内按数组下标递增编号；fxc 的 `this[i]` 与 `fcall` 的数组下标都按这套编号。

| vec4 下标 | 内容 |
|---|---|
| `0 … N-1` | 选择下标字。每字四个实例：`vec4[0].x` 是实例 0，`.y` 是实例 1，`.z` 是实例 2，`.w` 是实例 3，`vec4[1].x` 是实例 4，依此类推。用不到的分量写 0 |
| `N … 2N-1` | 指针数据。`vec4[N + i]` 是实例 `i` 的 `this`：`.x = uCBID`（常量缓冲槽）、`.y = uCBOffset / 16`（向量下标）、`.z = uBaseTex`、`.w = uBaseSamp` |

- 指针数据的四个字段次序按 fxc 编出的字节码定，不是 `D3D11DDIARG_POINTERDATA` 的位域声明次序（那里是 `uCBOffset`、`uCBID`、`uBaseSamp`、`uBaseTex`，[SDK: um/d3d10umddi.h:2123-2130]）：
  - 成员纹理：`this[i].zwzz` 之后 `t[r1.x + 0]`、`s[r1.y + 0]`，因此 `.z` 是纹理槽、`.w` 是采样器槽。
  - 类数据成员：`this[i].yxyy` 之后 `cb[r1.y + 0][r1.x + 0]`。常量缓冲操作数的 `index[0]` 是槽号、`index[1]` 是向量下标（[SDK: um/d3d11TokenizedProgramFormat.hpp:1589-1600]，本项目 `ShaderTGSI.c` 的常量缓冲分支也按这个顺序用），因此 `r1.y`（即 `this.x`）是槽号、`r1.x`（即 `this.y`）是向量下标。
- `uCBOffset` 的单位：DDI 的 `D3D11DDIARG_POINTERDATA.uCBOffset` 写"字节"（[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ns-d3d10umddi-d3d11ddiarg_pointerdata]），公共 API `ID3D11ClassLinkage::CreateClassInstance` 的 `ConstantVectorOffset` 写"四个分量向量的偏移，不是字节"（[网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11classlinkage-createclassinstance]）。shader 的 `cb[槽][向量]` 要的是向量下标，因此槽 14 的 `.y` 存 `uCBOffset >> 4`，由 `*SetShaderWithIfaces` 换算；低 4 位不为 0 时按公共 API 语义是坏输入，记日志并按向量截断。12 位字节偏移换算后是 0～255 个向量，即类数据最多落在常量缓冲的前 4 KiB。
- 选择下标按 4 个实例一个字打包，而不是每个实例一个 `vec4`：预留的 `2N` 个 `vec4` 里，`N` 个给指针数据（`16N` 字节），选择下标段也有 `N` 个 `vec4` 的容量、实际只用前 `4N` 字节。`N = 2048` 时预留 4096 个 `vec4`（64 KiB），实际用 40 KiB（8 KiB 选择下标加 32 KiB 指针数据），选择下标段剩下的 `12N` 字节（24 KiB）是 `vec4` 对齐的填充。常量缓冲的上限是 `D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT`（[SDK: shared/d3d11.h:890]，4096 个 `vec4`），2048 个实例占满整个常量缓冲。代价是动态数组下标要按位取出一个分量，做法见"动态数组下标"。
- 槽 14 在 TGSI 里是 `CONST` 的维度 14，`tgsi_to_nir` 发 `load_ubo(dim - 1)`，收尾的 `nir_lower_uniforms_to_ubo` 再加 1，NIR 与运行时看到的是 UBO 14。
- 第一次用到槽 14（`fcall` 或 `this`）时声明范围 `0 … 2N-1`。`tgsi_to_nir` 的 UBO 大小取自声明，间接读的 `range` 也是按它算的。

## 绑定（六个 `*SetShaderWithIfaces`）

运行时在绑着色器时把类实例数据送进驱动（`PFND3D11DDI_SETSHADER_WITH_IFACES`，[SDK: um/d3d10umddi.h:2328-2329]）：每个类实例一个 `UINT`（选中的函数表在接口声明里的序号）与一份 `D3D11DDIARG_POINTERDATA`（[SDK: um/d3d10umddi.h:2123-2130]）。六个入口（VS / PS / GS / HS / DS / CS）在 `Shader.cpp`，填表在 `Device.cpp` 的 `FillDeviceFuncs11_1`。

### 写槽 14

1. 从着色器翻译后的 TGSI 取 `N`：槽 14 声明成 `0 … 2N-1` 个 `vec4`，扫描结果里 `const_file_max[14]` 是最后一个 `vec4` 的下标，`N = (下标 + 1) / 2`。没有声明槽 14 的着色器不带接口，**不绑槽 14**，绑着色器这条路径与改动前相同。
2. 分配并清零 `2N` 个 `vec4`（`32N` 字节）。
3. 对每个类实例 `i`（`i < NumClassInstances`）：第 `i` 个字（字节偏移 `4i`）写 `pIfaces[i]`；`vec4[N + i]` 的 `.x`、`.y`、`.z`、`.w` 写 `uCBID`、`uCBOffset >> 4`、`uBaseTex`、`uBaseSamp`。没给到的实例留 0。
4. 数据写进一块 `PIPE_BUFFER` 资源（`PIPE_BIND_CONSTANT_BUFFER`、`PIPE_USAGE_DEFAULT`，`width0` 是字节数），绑到该阶段的槽 14（`pipe_constant_buffer.buffer_offset = 0`、`buffer_size = 32N`）。

写入与读取的范围一致：翻译声明的 `0 … 2N-1` 个 `vec4` 就是这块资源的长度，`tgsi_to_nir` 按声明计算出的 UBO 大小与间接读的 `range` 也落在其中。

### 缓冲的存放与生命

缓冲建成 `PIPE_BUFFER` 资源、直接绑到 pipe，不放在着色器对象或设备结构里：pipe 的常量缓冲状态持资源引用（`util_copy_constant_buffer`），下一次绑定替换时释放旧资源；设备销毁时随 pipe 一起释放。类链接的着色器绑定次数很少，每次绑定建一块几十字节到 64 KiB 的缓冲，代价可以接受。

替代做法都被否决：

| 做法 | 否决原因 |
|---|---|
| 把数据放在 `Device` 里（照 `raster_cb_data` 的 `user_buffer` 做法） | 每个阶段要 64 KiB；还要改动 `State.h` 里公共的 `Device` 结构 |
| 放在着色器对象的私有区 | 私有区大小在 `CalcPrivateShaderSize` 定，那时着色器尚未翻译，算不出 `N`；按最大值预留会让每个着色器对象多占 64 KiB |
| 绑定后立即释放资源 | panfrost 在绘制时才读绑定的缓冲，`util_copy_constant_buffer` 也只在绑定期间持引用 |

### 拒绝与截断

| 情形 | 处理 | 日志写什么 |
|---|---|---|
| 类实例个数超过着色器声明的 `N` | 只写前 `N` 个；超出的不写（它们不属于布局，会落进填充区或指针数据段） | 入口名、`hShader`、收到的个数与 `N` |
| `uCBOffset` 的低 4 位不为 0 | 按向量截断（`>> 4`）；DDI 写字节、公共 API 写向量，正常输入总是 16 的倍数 | 类实例号与 `uCBOffset` 原值 |
| `uCBID` 大于 13 | 按原值写入；14、15 是隐藏槽与 `rasterizer` 的槽 | 类实例号与 `uCBID` 原值 |
| 资源无法创建、上传失败 | 不绑槽 14，着色器仍正常绑定（`CAL` 分支都不命中，接口方法不执行） | 入口名、字节数、类实例个数 |

选择下标超出 `0 … 表个数-1` 时不在这里拒绝：运行时保证它有效，翻译侧也没有对应的分支（见"约束"）。

### 外壳与域

外壳（HS）与域（DS）两个绑定入口与 VS / PS / GS / CS 走同一份装填与绑定（写槽 14 再按阶段绑）；外壳与域的绑定已接上（创建与绑定的口径见[外壳与域着色器的接口](../../tessellation/ddi/README.md)）。

## 解析

三条声明与 `fcall` 在字节码里是裸 DWORD，不是操作数记号（[SDK: um/d3d11TokenizedProgramFormat.hpp:2143-2245]）：

| 指令 | 记号后面 |
|---|---|
| `dcl_function_body` | 函数体号 |
| `dcl_function_table` | 函数表号、函数体个数、逐个函数体号 |
| `dcl_interface` | 接口号、期望的函数表长度、`TableLength`（低 16 位）与 `ArrayLength`（高 16 位）合在一个 DWORD、逐个函数表号 |
| `fcall` | 函数表内的下标、接口操作数（两个下标维：接口号、数组下标） |

- 函数表号与函数体号的个数优先按指令长度读，同时核字段里的个数，不一致时回错。原因：fxc 把接口静态化之后会发 `TableLength = 0` 却仍列出一个函数表号（`dcl_interface fp0[1][0] = {ft0}`），只按字段读会丢掉表。
- `dcl_interface` 的操作码记号第 11 位表示数组下标是不是动态的；翻译不用它，因为 `fcall` 的数组下标维自己带表示方式，这一位只记进解析结果供核对。
- `dcl_interface` 的 `TableLength` 与列出的函数表个数要一致；`TableLength = 0` 视为"未给"，不核（fxc 静态化接口时会发 0 却仍列一张表）。
- `fcall` 的裸下标在解析层放进 `opcode->function_call_index`，接口操作数按普通操作数读，两个下标维与其它指令同一条 `parse_operand_index` 路径。

## 四条指令的翻译

### 函数体、函数表、接口声明

- 函数体：只登记函数体号，重复时报错。函数体本身由 `label` 路径发 `BGNSUB`／`ENDSUB`（与 SM4 的 `label` 同一条路），`ret` 发 `RET`。
- 函数表：登记表号与表项。表项的下标就是 `fcall` 的函数表内下标。每个表项的函数体必须已经由 `dcl_function_body` 声明，否则回错写函数表号与函数体号。
- 接口声明：登记接口号、数组长度、函数表列表，并分配类实例基址（此前所有接口的数组长度之和）。重复声明、类实例总数超过上限时回错。
- 翻译收尾（`Shader_tgsi_iface_end`）：函数表列出的每个函数体都要有 `label`。缺 `label` 时回错写函数表号、调用点、函数体号。

### fcall

```
iface = 按 index[0] 找接口声明
inst  = iface 的基址 + 数组下标（立即数，或 立即数 + 相对寄存器）
sel   = 槽 14 第 inst 个实例的选择下标
for k in 0 … 表个数-1:
    body = 函数表[接口的第 k 项][函数表内下标]
    if sel == k: CAL body
```

TGSI 没有间接 `CAL`，因此每个分支一条 `CAL`。分支的序号 `k` 是接口声明里函数表列表的下标，也就是运行时给的"函数表下标"；不是全局的函数表号。fxc 给每个接口的可用实现从 0 编号（`fp1` 用的 `ft2`、`ft3` 在这一套里是 0、1）。

数组下标先按这个接口的 `ArrayLength` 核（立即数部分对相对下标也核），不只看类实例总数：只看总数时 `fp0[5]` 在总数为 8 的着色器里会读到别的接口的实例。相对下标的运行时部分无法在编译期核，由运行时保证。

`iface_select` 的 TGSI（语料，静态下标、两个实现）：

```
DCL OUT[0], COLOR
DCL CONST[14][0..1]
DCL TEMP[0..1]
  0: USEQ TEMP[1], CONST[14][0].xxxx, IMM[0].xxxx
  1: UIF TEMP[1].xxxx :3
  2:   CAL :11
  3: ENDIF
  4: USEQ TEMP[1], CONST[14][0].xxxx, IMM[0].yyyy
  5: UIF TEMP[1].xxxx :7
  6:   CAL :15
  7: ENDIF
  8: MOV OUT[0].xy, TEMP[0].xyxx
  9: MOV OUT[0].zw, IMM[0].xxxz
 10: RET
 11: BGNSUB
 12:   MOV TEMP[0].xy, IMM[0].xzxx
 13:   RET
 14: ENDSUB
 15: BGNSUB
 16:   MOV TEMP[0].xy, IMM[0].zxxx
 17:   RET
 18: ENDSUB
```

- 每支的 `CAL` 标号是目标函数体 `BGNSUB` 的指令号，与 SM4 的 `call` 用同一张修补表（`Shader_tgsi_add_call`／`Shader_tgsi_add_label`）。两处的标号不同命名空间不冲突：SM4 的 `label` 与 SM5 的 `label fb#` 不会出现在同一条着色器里。
- `UIF` 的标号指向这一支的 `ENDIF`（`ureg_fixup_label`）。`tgsi_to_nir` 用结构化的 `if` 还原分支、不看标号；软件屏的 `tgsi_exec` 在条件为假时跳到标号，标号留 0 会跳回指令 0，条件栈越压越深直到断言（`tgsi_exec.c` 的 `CondStackTop`）。外壳的分叉/合并阶段与带下标的输出写也按同一做法修补标号。

### 动态数组下标

数组下标来自寄存器时（`fcall fp0[r0.x + 0][0]`），类实例号与分量都在运行时算：

```
  0: MOV TEMP[0].x, CONST[0][0].xxxx          ; fxc 先把 cb0 的下标读出来
  1: UADD TEMP[1], TEMP[0].xxxx, IMM[0].xxxx  ; 类实例号 = 基址 + 数组下标
  2: USHR TEMP[2], TEMP[1], IMM[0].yyyy       ; 字下标 = 实例号 / 4
  3: AND TEMP[3], TEMP[1], IMM[0].zzzz        ; 分量 = 实例号 % 4
  4: MOV TEMP[4], CONST[14][TEMP[2].x]        ; 一个 vec4 里四个实例的选择下标
  5: USEQ TEMP[5], TEMP[3], IMM[0].wwww
  6: UCMP TEMP[6], TEMP[5], TEMP[4].yyyy, TEMP[4].xxxx
  7: USEQ TEMP[5], TEMP[3], IMM[0].yyyy
  8: UCMP TEMP[7], TEMP[5], TEMP[4].zzzz, TEMP[6]
  9: USEQ TEMP[5], TEMP[3], IMM[0].zzzz
 10: UCMP TEMP[8], TEMP[5], TEMP[4].wwww, TEMP[7]
 11: USEQ TEMP[1], TEMP[8], IMM[0].xxxx
 12: UIF TEMP[1].xxxx :14
 13:   CAL :22
 14: ENDIF
 ...
```

TGSI 的 swizzle 必须是常量，不能按运行时分量取一个分量，因此用三次 `UCMP` 从四个分量里挑。静态下标时直接一条 `MOV`／比较，省掉这一串。

### this[i] 与 this[reg + imm]

`this[i]` 是 `CONST[14][N + i]`，操作数的 swizzle 仍然生效（`this[0].zwzz` 就是 `.z`、`.w`、`.z`、`.z`）。取到的四个分量按布局是 `uCBID`、`uCBOffset`（向量）、`uBaseTex`、`uBaseSamp`，后续指令把它们当寄存器值用：`t[r1.x + 0]` 的 `.x` 就是纹理槽，`s[r1.y + 0]` 的 `.y` 是采样器槽，`cb[r1.y + 0][r1.x + 0]` 是常量缓冲槽与向量下标。

接口数组的下标来自寄存器时，fxc 编出 `this[r0.x + 0]`；第二个接口是 `this[r0.x + 2]`（立即数部分是接口的类实例基址）。翻译成 `CONST[14][N + 立即数]` 加相对寄存器，`tgsi_to_nir` 的字节偏移是 `(N + 立即数 + 寄存器值) * 16`。

### 类数据成员的常量缓冲

类数据成员读 `cb[this.x][this.y]`：常量缓冲操作数的两个下标维都是相对的。`index[1]`（向量下标）沿用原来的相对下标路径；`index[0]`（槽号）翻成 TGSI 的维度间接（`ureg_src_dimension_indirect`）：

- 维度寄存器的值写成 "槽号 - 1"，维度的静态部分写 1。`tgsi_to_nir` 把寄存器的值直接当 UBO 号，收尾的 `nir_lower_uniforms_to_ubo` 再加 1，得到槽号；`tgsi_exec` 一侧的常量缓冲号是 1 + (槽号 - 1)，也是槽号。这与 `nir_to_tgsi` 对动态 UBO 的 `first_ubo` 约定相同。
- 槽号 0 时寄存器是 `0xffffffff`，加回 1 仍是 0。
- `tgsi_to_nir` 的维度间接原来把整条 `vec4` 当 UBO 号，panfrost 的 NIR→BIR 会报 `Unexpected vector width`；改成按维度寄存器的 swizzle 取一个分量（与 `ttn_src_for_indirect` 的写法一致）。
- 槽号是 4 位的运行时值，编译期无法核对 D3D 的 0～13 范围；越界由运行时的绑定状态决定，`robust_descriptors` 会把描述符索引夹在表内。

### 接口成员纹理与采样器的相对下标

字节码里 `t[r1.x + 0]` 的资源操作数是 `TGSI_FILE_SAMPLER_VIEW` 的一维下标，表示方式为相对（或立即数加相对）。这类操作数在字节码里没有 `dcl_resource`，纹理维度与返回类型在取数指令的扩展记号和返回类型字段里。

前端：

1. 资源操作数带相对下标时，按基址（立即数部分，通常是 0）找采样视图。没有声明时按当前指令的扩展记号声明一个：目标取自 `RESOURCE_DIM`，四个返回类型取自 `RESOURCE_RETURN_TYPE`。
2. 同一槽上已有声明时比较目标与返回类型，形状相同就复用，不同就回错（同一个 D3D 槽不可能同时是两种资源）。
3. 采样器操作数带相对下标时，没有 `dcl_sampler` 就按基址声明一个。
4. TGSI 操作数 = 声明的槽 + 相对寄存器。运行时槽号 = 基址 + 寄存器值。

`tgsi_to_nir`：

1. `ttn_get_src` 不再对采样视图与采样器的相对下标回错（其余文件仍然回错）。
2. `ttn_sample` 在采样视图带相对下标时加一个 `nir_tex_src_texture_offset` 源，采样器带相对下标时加一个 `nir_tex_src_sampler_offset` 源，值都取自相对寄存器。声明仍按基址取，目标是声明处的目标，返回类型是声明处的返回类型。
3. `nir_lower_samplers` 把声明的 deref 换成 `texture_index`／`sampler_index`（基址），偏移源原样保留；panfrost 的 `pan_nir_lower_res_indices` 把偏移接上资源表。偏移是常量时，`nir_opt_constant_folding` 会把它并进下标（`nir_opt_constant_folding.c` 的 `try_fold_tex_offset`），测试里看到的 `texture_index` 就是运行时槽号。
4. 旧 TEX 指令（`TEX`、`TXB` 等）的相对下标仍回错 `indirect sampler / resource index`。`d3d10umd` 不发这些指令，主仓库的单测又按这条回错做判据，因此只让 D3D 风格的 `SAMPLE*` 接住。
5. `SAMPLE_POS` 与 `SAMPLE_INFO` 只看采样视图的基址与采样数，没有偏移源可接；采样视图带相对下标时回旧错 `indirect sampler / resource index`，避免静默取错资源。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 选中的函数表按运行时下标逐支比较、每支一条 `CAL` | TGSI 没有间接 `CAL`；`CAL` 可以出现在 `UIF` 里（`callc` 已经这样用） | 把函数体折叠成一个循环加间接跳转；把选择下标编成表地址 | `tgsi_to_nir` 的子程序支持只认 `CAL` + `BGNSUB` |
| 函数体沿用 `label`／`BGNSUB` 那条路 | 与 SM4 的子程序同一套标号修补，`tgsi_to_nir` 一侧不用第二次实现 | 另写一套"接口函数体"的 TGSI 编码 | `docs/d3d11/sm5/subroutines/design.md` |
| 选择下标打包成"4 个实例一个 `vec4`" | 常量缓冲占用小；静态下标时只读一个分量 | 每个实例一个 `vec4` | 槽 14 的容量与运行时给的 UINT 数组长度 |
| 动态下标用三次 `UCMP` 取分量 | TGSI 的 swizzle 必须常量；`UCMP` 是已有的整数三目 | 按分量写四条 `UIF` 分支再合并；把选择下标表改成每实例一个 `vec4` | `tgsi_ureg.h` 的 `ureg_UCMP` |
| 相对下标的资源按"声明槽 + 偏移源"落成 NIR | `nir_lower_samplers` 与 panfrost 的 `pan_nir_lower_res_indices` 都按这个形状处理；常量偏移还能并进下标 | 把运行时槽号直接当 `texture_index`（声明槽与运行时槽对不上）；改 panfrost | `tgsi_to_nir.c`、`pan_nir_lower_res_indices.c` |
| 成员纹理的目标与返回类型取自带扩展记号的取数指令 | 字节码里没有 `dcl_resource`，只有指令知道维度与返回类型 | 猜 2D、浮点 | `[SDK: um/d3d11TokenizedProgramFormat.hpp:2143-2245]` 的 SAMPLE 扩展记号 |
| 动态常量缓冲槽用维度间接、寄存器里放"槽号 - 1" | TGSI 没有别的动态常量缓冲写法；与 `nir_to_tgsi` 的 `first_ubo` 约定一致，`tgsi_to_nir` 与 `tgsi_exec` 两头都对 | 把槽号当 `Index`、静态部分写 0（`tgsi_exec` 会少 1）；在 UMD 侧把类数据移动到固定槽（要改运行时的绑定语义） | `nir_to_tgsi.c` 的 `ntt_emit_load_ubo`、`tgsi_to_nir.c` 的常量缓冲分支、`tgsi_exec.c` 的 `index2D` |
| `this` 的相对下标落到 `CONST[14][N + 立即数]` 的间接偏移 | 与 `tc[reg + imm]` 同一条 UBO 偏移路径，`tgsi_to_nir` 已支持 | 把指针数据段改成每实例一个数组变量（NIR 变量不能按运行时下标跨实例取） | `ttn_src_for_file_and_index` 的常量缓冲分支 |

## 容量

SDK 给出四个上限 `[SDK: um/d3d11.h:939-945]`：接口声明 253（`D3D11_SHADER_MAX_INTERFACES`）、类型（函数体）65,535（`D3D11_SHADER_MAX_TYPES`）、调用点 4,096（`D3D11_SHADER_MAX_INTERFACE_CALL_SITES`）、实例 65,535（`D3D11_SHADER_MAX_INSTANCES`）。本模块的取值：

| 量 | SDK | 本模块 | 收窄理由 |
|---|---|---|---|
| 接口声明 | 253 | 32 | 每条声明占接口状态里的一项，函数表列表按声明的个数另行分配；字节码总长只有 64 KiB |
| 函数体 | 65,535 | 256 | 每个函数体在字节码里至少 3 个 DWORD；fxc 为每个（调用点 × 类型）编一份，256 已覆盖很大的类链接程序 |
| 函数表 | —（16 位字段） | 64 | 函数表号在字节码里是 16 位字段；与函数体一样用定长数组存放，64 已够用 |
| 每个函数表的函数体、每个接口的函数表 | — | 不另设 | 两个列表按声明的个数在翻译期分配；解析层按指令长度读（长度可以放在操作码记号之后的 DWORD 里） |
| 类实例 | 65,535 | 2,048 | 槽 14 每实例占 2 个 `vec4`，常量缓冲上限 4,096 个 `vec4`（[SDK: shared/d3d11.h:890]），2048 个实例正好占满 |
| 调用点 | 4,096 | 4,096 | 与 SDK 相同。一条 `fcall` 是一个调用点，与它的接口有几张函数表无关；超出时回错写 fcall 序号、接口号与函数表个数，例如 `fcall 4096 on interface 0 (1 function tables): more than 4096 interface call sites; each fcall counts once` |
| `CAL` | — | 不另设 | 一条 `fcall` 为它的接口的每张函数表各发一条 `CAL`，修补表（`Shader_xlate.calls`）按需翻倍 |
| 标号 | — | 4,096 | `Shader_xlate.labels` 定长 |

超出时写原因丢整条着色器，不截断。

接口翻译状态（`struct iface_xlate`）在每次翻译开始时分配（`Shader_tgsi_iface_begin`），函数表与接口的列表、调用点表随声明与 `fcall` 分配，翻译结束时由 `Shader_tgsi_iface_release` 一起释放。状态不放在线程局部的定长表里：那样装入 UMD 的进程里每个线程都要占一份。调用点表按 `fcall` 记（接口与表内下标），收尾核对时按接口逐张函数表展开，查每个目标函数体都有 `label`。

## 约束

- 函数体、函数表与接口声明必须在用到它们之前出现（D3D 的声明段在前）。接口声明的基址在声明时按顺序分配，因此 `this` 与 `fcall` 用的是声明完的编号。
- 选择下标超出 `0 … 表个数-1` 时没有任何分支命中，函数体不执行。D3D 的运行时不会这样送，不另设回错。
- `this` 的运行时下标与常量缓冲槽号超出范围时无法在编译期核对：D3D 的运行时与绑定状态保证它们有效，panfrost 的 `robust_descriptors` 把描述符索引夹在表内。
- 递归仍由子程序一侧回错（`recursive CAL to subroutine label …`）。接口的函数体之间可以互相调用，但 D3D 不允许递归。
