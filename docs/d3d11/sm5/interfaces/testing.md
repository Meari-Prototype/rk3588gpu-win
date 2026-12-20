# 接口与动态链接的测试

本文件写接口的单元测试、手写输入的来历、语料结果与开发板测试。用例在 `d3d10umd_shader_sm5` 里；SM4 一侧的用例在 `d3d10umd_shader` 里。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
mesa\build\d11-sm5.t1-t11-x64t\src\gallium\frontends\d3d10umd\d3d10umd_shader_sm5.exe
```

用例组是 `run_interface_tests()`，分四段：解析（`run_iface_parse_tests`）、整链（`run_iface_corpus_tests`）、类数据成员与接口数组（`run_iface_member_tests`）、回错（`run_iface_reject_tests`）。

### 整链怎么取到输出

离线测试没有绑定常量缓冲，而选择下标与 `this` 指针都在隐藏槽 14 里。`run_iface_chain()` 因此先把 `load_ubo` 换成已知常量（`iface_replace_ubos`），再折叠控制流（`iface_fold_control_flow`），最后读输出变量上 `store_deref` 的常量：

- 替换按（UBO 号，字节偏移）匹配：隐藏槽是 UBO 14，`cb0` 是 UBO 0。两者交替替换、每轮之后折叠，直到没有再能替换的：`iface_array` 的数组下标来自 `cb0[0].x`，先折出下标，槽 14 的选择字地址才成为常量；`this[r0.x + 0]` 与 `cb[this.x][this.y]` 也要折到常量下标之后才换得掉。
- 每一对换掉的（UBO 号，字节偏移）都记下来（`iface_matched`），用例按这一对核对 `this` 的字段解释与运行时槽号：换得掉说明翻译算出的槽号与向量偏移和期望相同，字段读错一位就换不掉。
- 折叠前把 `undefined` 换成 0（`iface_zero_undefs`）：TGSI 的临时寄存器在第一次写之前是 undefined，折叠要求确定的取值；输出值的折叠只依赖被写过的分量。
- 折叠用 `nir_opt_remove_phis`、`nir_opt_dead_cf`、`nir_opt_dce`、`nir_opt_constant_folding` 固定跑 8 轮，最后再校验一次 NIR。
- 常量折叠会把常量偏移并进 `texture_index`／`sampler_index`（`nir_opt_constant_folding.c` 的 `try_fold_tex_offset`），所以折叠后的下标就是运行时槽号。

### 整链用例

三条语料是 fxc 编出的真实字节码。判据里的 TGSI 计数是 `CAL`／`UIF`／`BGNSUB`／`ENDSUB` 的条数。

| 用例 | 输入 | 判据 |
|---|---|---|
| `iface_select#0` | `iface_select`（ps_5_0，一个接口两个实现，静态下标），槽 14 实例 0 的选择下标 = 0 | TGSI 2/2/2/2；NIR 1 个函数、0 条调用；换掉 1 次 `load_ubo`；输出折叠成 (0, 1, 0, 1)；panfrost 编过 |
| `iface_select#1` | 同上，选择下标 = 1 | 输出 (1, 0, 0, 1)；其余同上 |
| `iface_array[0]` | `iface_array`（接口数组两个元素，下标取自 `cb0[0].x`），`cb0[0].x = 0`，选择字 = (0, 1, 0, 0) | TGSI 2 条 `CAL`、2 条 `UIF`；换掉 2 次 `load_ubo`；输出 (0, 1, 0, 1)；panfrost 编过 |
| `iface_array[1]` | 同上，`cb0[0].x = 1`（实例 1 的选择下标是同一个字的 `.y`） | 输出 (1, 0, 0, 1)；其余同上 |
| `iface_member_texture#flat` | `iface_member_texture`（一个接口两个实现，第二个用类成员纹理），选择下标 = 0（不取数的实现） | TGSI 2/2/2/2；NIR 里没有取数指令；panfrost 编过 |
| `iface_member_texture#tex` | 同上，选择下标 = 1；指针数据 = (0, 3, 5, 2)，即 `uCBID = 0`、`uCBOffset = 3`（向量）、`uBaseTex = 5`、`uBaseSamp = 2` | 1 条取数指令，带纹理与采样器两个偏移源；折叠后 `texture_index = 5`、`sampler_index = 2`；panfrost 编过 |
| `iface_member_cb#a` | `iface_member_cb`（两个实现各有一个 `float4` 数据成员），选择 0；指针数据 `uCBID = 3`、`uCBOffset = 2`，`cb3[2] = (1,2,3,4)` | 第一张函数表（选择 0，`ft0`，类 B）返回 `2 * v`，输出 (2, 4, 6, 8)；换掉的载入里有 (UBO 3, 字节偏移 32)，证明 `this.x` 是槽号、`this.y` 是向量偏移；panfrost 编过 |
| `iface_member_cb#b` | 同上，选择 1 | 输出 (1, 2, 3, 4)；同样换掉 (3, 32) |
| `iface_array_member#cb0` | `iface_array_member`（接口数组两个元素，一个实现取类成员纹理、一个读数据成员），`g_i = 0`、选择 0；实例 0 的指针 `uCBID = 4`、`uCBOffset = 1` | 读数据成员的那支：换掉 (UBO 4, 16)，说明 `this[r0.x + 0]` 落在 `vec4[2]`；没有取数指令；panfrost 编过 |
| `iface_array_member#cb1` | 同上，`g_i = 1`；实例 1 的指针 `uCBID = 5`、`uCBOffset = 2` | 换掉 (UBO 5, 32)，说明相对 `this` 落在 `vec4[3]` |
| `iface_array_member#tex0` | 同上，`g_i = 0`、选择 1；实例 0 的指针 `uBaseTex = 7`、`uBaseSamp = 3` | 1 条取数指令，`texture_index = 7`、`sampler_index = 3` |
| `iface_instance4#0` | `iface_instance4`（六个类实例，调用在实例 4 与 5），选择字 `vec4[1] = (0,0,0,0)` | TGSI 4 条 `CAL`、4 条 `UIF`（两次调用各两支）；输出 (0, 2, 0, 2) |
| `iface_instance4#1` | 同上，`vec4[1] = (1,1,0,0)` | 输出 (2, 0, 0, 2) |
| `iface_fcall_relative` | 手写 token 流：4 个类实例、1 张表，`fcall fp0[r0[0].x][0]`，槽 14 选择字 = 0 | TGSI 1 条 `CAL`、1 条 `UIF`；输出折叠成 (0.5, 0.75) |

- `iface_member_texture#tex` 的 `5` 与 `2` 直接证明 `this` 的 `.z` 是纹理基址、`.w` 是采样器基址（布局见[设计](design.md)）。
- `iface_member_cb` 的 (3, 32) 与 `iface_array_member` 的 (4, 16)、(5, 32) 证明 `this.x` 是常量缓冲槽（`uCBID`）、`this.y` 是向量偏移；按偏移与槽号颠倒的布局（`.x` 偏移、`.y` 槽号）翻译时，这三个载入都换不掉。
- `iface_array` 两行是动态下标的用例：字下标（`>> 2`）与分量（`& 3`）都在运行时算，两次运行的选择下标在同一个字的不同分量；`iface_instance4` 两行是实例号跨 `vec4` 的用例（实例 4、5 在 `vec4[1]`）。
- `iface_array_member` 两行另外覆盖 `this[r0.x + 0]`：实例 0 与实例 1 的指针分别在 `vec4[2]` 与 `vec4[3]`（`N = 2`）。

### DDI 装填用例

`run_iface_ddi_tests` 直接调 `ShaderIfaceCbPack`（纯函数，声明在 `ShaderIfaceCb.h`、实现在 `Shader.cpp`），把类实例数、选择下标数组与 `D3D11DDIARG_POINTERDATA` 装成槽 14 的 2N 个 vec4。它核 DDI 一侧的装填；翻译一侧由上面的整链用例核，两边合起来覆盖"DDI 给的数据 → 槽 14 → NIR 读到"。

| 输入 | 判据 |
|---|---|
| `N = 1`，类实例数 1，字段全 0 | 选择字 0、`vec4[1]` 四个分量全 0；没有原因 |
| `N = 1`，类实例数 1，`uCBID = 15`、`uCBOffset = 4080`、`uBaseTex = 127`、`uBaseSamp = 15` | `.x/.y/.z/.w = 15/255/127/15`；原因含 `uCBID=15`、`0..13`、`class instance 0` |
| `N = 1`，`uCBOffset = 0x0FF7`（4087，非对齐） | `.y = 255`；原因含 `uCBOffset=4087`、`not a multiple of 16`、`truncating to vector 255` |
| `N = 1`，`uCBOffset` 非对齐且 `uCBID = 14` | 两条原因都在，用 `"; "` 分隔 |
| `N = 1`，类实例数 0 | 缓冲全 0，没有原因 |
| `N = 2`，类实例数 2，选择 0/1，指针 (1,16,2,3)、(4,32,5,6) | `words[0..1] = 0/1`，`vec4[2]`、`vec4[3]` 依次对上 |
| `N = 2`，类实例数 3 | 只写前 2 个，`words[2]` 保持 0（不盖掉 `vec4[2].x`）；原因含 `class instances=3`、`exceed the 2 declared by the shader`、`only the first 2` |
| `N = 2048`，类实例数 1 | 选择字在 `words[0]`，`this` 在 `vec4[2048]`（`words[8192]`），最后一个 `vec4` 的四个分量全 0 |
| `N = 2048`，类实例数 2048 | `words[2047] = 2047`，`vec4[4095]`（缓冲最后 16 字节）= (1,2,2,3) |
| `N = 2048`，类实例数 2049 | 只写前 2048 个，`vec4[2048].x` 仍是实例 0 的 `uCBID = 5`（第 2049 个选择字不盖掉指针数据）；原因含 `class instances=2049`、`exceed the 2048 declared by the shader`、`only the first 2048` |

- 字段上界按 WDK 头的位宽取（`uCBID` 4 位、`uCBOffset` 12 位、`uBaseTex` 7 位、`uBaseSamp` 4 位），见[设计](design.md)的"绑定"一节；`N = 2048` 是槽 14 的类实例上限。
- 这些取值没有开发板实测的来历：功能等级 10_1 时运行时不送带类链接的着色器；探针 `sm5_iface` 只送全 0 的指针数据。上界与分布按 SDK 头的位宽取，与运行时的真实送入值（全 0）并存。

### 回错用例

手写 D3D token 流，跑的还是运行时真会送进驱动的那套编码：

| 用例 | 输入 | 判据 |
|---|---|---|
| `iface_fcall_out_of_range` | 表里 1 个函数体，`fcall` 要第 1 项 | 翻译回错，原因含 `function index 1` 与 `out of range` |
| `iface_fcall_undeclared` | `fcall fp0`，没有 `dcl_interface` | 回错，原因含 `fp0` 与 `not declared` |
| `iface_no_table` | 接口声明 0 张表，仍然 `fcall` | 回错，原因含 `no function table` |
| `iface_duplicate_body` | 两条 `dcl_function_body fb0` | 回错，原因含 `function body 0` 与 `more than once` |
| `iface_this_out_of_range` | 接口 1 个类实例，读 `this[1]` | 回错，原因含 `this[1]` 与 `out of range` |
| `iface_table_undeclared_body` | `dcl_function_table ft0 = {fb5}`，没有 `dcl_function_body fb5` | 回错，原因含 `function table 0`、`function body 5` 与 `not declared` |
| `iface_body_without_label` | 函数体与函数表都声明、`fcall` 也调用了，程序里没有 `label fb0` | 回错，原因含 `fcall site 0`、`function table 0`、`function body 0` 与 `no label` |
| `iface_call_array_index` | 接口 `fp0[2]`，`fcall fp0[5][0]` | 回错，原因含 `interface 0`、`2 class instances` 与 `index 5` |
| `iface_bad_table_length` | `dcl_interface` 的 `TableLength = 2` 却只列 1 张表 | 解析层回错，原因含 `declares TableLength 2` 与 `lists 1 function tables` |
| `iface_sample_pos_indirect`、`iface_sample_info_indirect` | ureg 直接造 TGSI：`SAMPLE_POS`／`SAMPLE_INFO` 的采样视图带相对下标 | `tgsi_to_nir` 回 NULL，原因含 `indirect sampler`（只有 `SAMPLE*` 接住相对下标） |

### 解析用例

`run_iface_parse_tests` 用六条语料核解析结果，`run_opcode_table_tests` 用一条各字段互不相同的合成指令核两条声明与 `fcall`：

| 用例 | 判据 |
|---|---|
| `iface_select` 第二条 `dcl_function_body` | 函数体号 1 |
| `iface_select` 第二条 `dcl_function_table` | 表号 1、1 个函数体、函数体号 1 |
| `iface_select` 的 `dcl_interface` | 接口号 0、非动态、`TableLength = 2`、`ArrayLength = 1`、两张表号 0 与 1 |
| `iface_select` 的 `fcall` | 表内下标 0、接口号 0、数组下标立即数 0 |
| `iface_array` 的 `dcl_interface` | 动态下标位置位、数组长度 2 |
| `iface_array` 的 `fcall` | 数组下标维是相对 |
| `iface_member_texture` 的 `sample` | 带资源维度（2D）与返回类型的扩展记号；资源操作数是 `t[reg + imm]`；这份语料没有 `dcl_resource` |
| `iface_member_cb` 的 `this` 与 `cb` | `this[0]` 是立即数下标；`cb` 的两个下标维都是相对，`index[0]` 是槽号、`index[1]` 是向量下标 |
| `iface_array_member` 的 `fcall`、`this` | 数组下标的第二个下标维是相对；子程序体里 `this[r0.x + 0]` 的下标是相对 |
| `iface_instance4` 的 `fcall` | 两次调用的数组下标是立即数 4 与 5（跨到第二个选择字） |
| 合成指令（操作码全表） | 函数体号 5；表号 3、两个函数体 7 与 9；接口号 1、动态、`TableLength = 2`、`ArrayLength = 3`、两张表号 4 与 6；`fcall` 表内下标 1、接口号 0、数组下标 2 |

`run_opcode_table_tests` 现在 236 个操作码里 213 个"读懂"、7 个回错（保留项与调试指令）、16 个反馈类、4 个表外；接口的四条从"按第二部分回错"改成"读懂并核字段"。

## 手写输入的来历

- 六条 `iface_*` 语料是 fxc 编出的真实字节码（见[测试基座与语料](../test-corpus/README.md)），覆盖静态与动态数组下标、函数表分派、`this` 指针、类成员纹理、类数据成员（`cb[this.x][this.y]`）与实例号大于 3。
- 回错用例与 `iface_fcall_relative` 用手写 token 流：这些形状 fxc 编不出来（未定义的接口与函数体、缺 `label` 的函数体、越界的表内下标与数组下标、重复声明、`this[1]` 越界、`TableLength` 不一致都是坏字节码），而动态数组下标的语料又只有一条、且下标来自常量缓冲；手写流补这些输入，编码仍是 WDK 头里的形状。
- 选择下标的取值（0、1、(0,1,0,0)、(0,0,0,0)、(1,1,0,0)）与指针数据 (0,3,5,2)、(3,2,0,0)、(4,1,0,0)、(5,2,0,0)、(0,0,7,3) 是测试给的输入，不是开发板上收到的值：功能等级缺省报 11_1，运行时会送带接口的着色器；`RK_UMD_FL11=0` 时退到 10_1，那时不送。开发板上另有探针的 `-sm5` 组覆盖带接口的着色器，并重放 SM4 的 dwm 着色器，见下。
- DDI 绑定的输入由 D3D 运行时给：电脑上的探针 `fl11probe -sm5` 的 `sm5_iface` 用 `CreateClassInstance` 建两个零成员实例（`ConstantVectorOffset`、`TextureOffset`、`SamplerOffset` 都是 0，所以 `D3D11DDIARG_POINTERDATA` 的四个字段全 0），先后用两个实例各画一次；这两个值是运行时实际送的，不是设想值。其余字段的取值（非 0 的 `uCBID`、`uCBOffset`、`uBaseTex`、`uBaseSamp`）由上面的翻译用例在槽 14 里直接给，见[设计](design.md) 的"绑定"。

## 语料结果

`d3d10umd_shader_sm5` 的汇总行：

```
corpus: 76 passed, 1 planned reject, 0 planned abort, 0 unexpected
```

- 六条 `iface_*` 整链通过：翻译、`tgsi_to_nir`、`nir_validate_shader` 与 panfrost v10 编译都过。其中 `iface_array_member` 与 `iface_member_cb` 走的是动态常量缓冲槽（维度间接）。
- 只解析时 `corpus parse to end: 71 clean, 0 planned parse reject of 71`。
- 剩下的 1 条按计划回错是 `reject_double`（双精度），详见[测试基座与语料](../test-corpus/testing.md)。

## 绑定的电脑上验证

六个 `*SetShaderWithIfaces` 没有单元测试入口：它们走 D3D 运行时，由电脑上的探针驱动。设 `RK_UMD_FL11=1` 后用同一版 x64 用户态驱动跑：

```
mesa\tests\out\x64\fl11probe.exe -swdll mesa\out\<构建目录>\x64\libgallium_d3d10.dll -sm5
```

`<构建目录>` 取 `mesa\out` 下本次 x64 用户态驱动的目录名（形如 `20261105-133242-x4umd`，目录里的 `source.txt` 写明 `src` 与 `arch`）。

- `sm5_iface`：同一张带类链接的像素着色器用 `CRed`、`CGreen` 两个类实例各画一次，两个 64x64 目标分别与 WARP 及期望的纯红、纯绿逐位相同。通过说明运行时确实调到了 `PsSetShaderWithIfaces`，选择下标 0、1 与指针数据（全 0）按槽 14 的布局被着色器读到。
- `-cs`、`-uav` 同一次运行，结果与计算着色器和可读写资源自身的测试相同（接口的实现不经过计算与可读写资源的路径）。
- 软件屏（`-swdll`）跑的是 TGSI 解释器。`sm5_call` 在 `-swdll` 下会让解释器在 `tgsi_exec.c` 的 `CondStackTop` 断言（解释器的问题，与接口无关），这里照实记录，探针不为此改动。

## SM4 与旧单测

- `d3d10umd_shader` 全过（`PASSED: 0 failure(s)`）。旧用例 `ind_sampler` 仍要求 `tgsi_to_nir` 对旧 `TEX` 指令的相对采样器下标回错 `indirect sampler`；这里只让 D3D 风格的 `SAMPLE*` 接住相对下标，所以这条用例的判据不变（原因见[设计](design.md) 的"接口成员纹理与采样器的相对下标"）。
- 59 个开发板取的 dwm 着色器（SM4）重放，`bin_hash` 与基线逐条相同（`diff` 无输出，59 行）。

## 开发板测试

功能等级缺省报 11_1，运行时会送 SM5 字节码，接口在报 11_x 的进程里执行；`RK_UMD_FL11=0` 时退到 10_1，那时收不到。上板另核 SM4 的现存路径不变：59 个 dwm 着色器重放，`bin_hash` 与基线逐条相同。六个 `*SetShaderWithIfaces` 是真实现，电脑上由探针的 `sm5_iface` 验证；开发板上由探针的 `-sm5` 组覆盖带类接口的着色器。
