# 测试基座与语料的测试

本文件写主机单元测试、语料的当前结果、重新生成语料的步骤、开发板测试和验证记录。

## 单元测试

两个目标同在 meson 的 `d3d10umd` 套件：`d3d10umd_shader` 运行 4.x 的用例与离线普查，`d3d10umd_shader_sm5` 运行 SM5 的用例与全部语料。两个目标只在 `-Dbuild-tests=true` 且含 gallium panfrost 的档里编；上板的 arm64 档是 `-Dbuild-tests=false`，DLL 组成不变。

组名用文档号 `D11-SM5-CORP`。

1. 编测试档并运行套件。

   ```
   pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites d3d10umd -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d3d10-x64t
   ```

   结果：`d3d10umd_shader` 与 `d3d10umd_shader_sm5` 都是 `OK`，末行 `meson test 退出码 0`。

2. 只运行语料所在的程序。

   ```
   meson test -C mesa\build\d3d10-x64t d3d10umd_shader_sm5
   ```

   结果：`1/1 d3d10umd - mesa:d3d10umd_shader_sm5 OK`。

| 用例组 | 覆盖什么 |
|---|---|
| `sm4_vs_const` | SM4 顶点着色器写四个常量，核 `SV_Position` 被常量折叠成 0.25、0.5、0.75、1 |
| 语料 77 条 | 每条从 `ShaderSM5_corpus.h` 取 SHDR 或 SHEX 段的字，经过整链；结果与期望表逐条比对 |
| 解析类 | 操作数类型、分量选择、下标表示、资源与 UAV 声明、声明字段、扩展记号、操作码表 |
| 值级 | 位运算与转换的常量折叠值；19 条双精度与 2 条调试指令的回错原因 |
| 探针类 | 导数、gather、取数偏移、插值、覆盖与深度输出；计算阶段的线程组、线程编号与 `sync`；组内共享内存；UAV 的读取与写入；原子与计数器 |
| 整链的边界 | 只解析到末尾；外壳、域与 `cs_4_0` 回错；解析原因并进翻译原因 |

- 整链通过还要求 panfrost 的二进制非空，且链里没有 `CHECK` 失败。外壳与域语料经 `poly_nir_lower_tcs`、`poly_nir_lower_tes` 改写成计算程序、读缓冲的顶点程序之后再编（见[外壳的测试](../hull/testing.md)与[域的测试](../domain/testing.md)）。
- 语料里的字段与手写流核的是同一套解析字段。手写流只补语料里没有的非法与边界形状。
- `run_uav_tests` 对 `vs_bufinfo` 另核 NIR 的两条缓冲 `txs`（槽位 0、1），以及 TGSI 里 `SVIEWINFO` 后接 `UMUL 4`、`UDIV 2`。`ps_uav_raw_read` 的两条 `image_size` 槽位分别核 2 与 1。

### 用例与判据

| 用例 | 核什么 | 判据 |
|---|---|---|
| `run_parse_only_tests` | 77 条语料逐条只解析，不翻译 | `Shader_parse_opcode` 返回 false 后，游标停在 `header.size`。解析原因为空的算干净解析；原因非空时这条语料在期望表里必须是非通过，且原因含 `unsupported opcode`。输出 `corpus parse to end: 76 clean, 1 planned parse reject of 77` |
| `run_extended_token_tests` | 5 条语料里含扩展记号的指令：`sample_load_offset` 的 `ld`、`sample_gather_offset` 的 `gather4`、`sample_buf_dims` 的 `bufinfo`、`cs_raw_buffer` 的 `ld_raw`、`vs_buffers` 的 `ld_structured` | 扩展记号个数（3、3、2）、立即数偏移（(1, −1, 0) 与 (1, 0, 0)）、资源维度（2D、缓冲、原始缓冲、结构化缓冲）、返回类型与结构化步长 16 逐个相等 |
| `run_program_type_tests` | 只有版本与总长两个 DWORD 的空程序：`hs_5_0`、`ds_5_0`、`cs_4_0`、`cs_4_1`、`cs_4_2` | `hs_5_0`、`ds_5_0` 翻译失败：`hs_5_0` 的原因含 `hull shader` 与 `dcl_output_control_point_count`（空程序没有控制点阶段，也没有输出控制点个数），`ds_5_0` 含 `domain shader` 与 `dcl_tess_domain`；`cs_4_0`、`cs_4_1` 翻译通过，`cs_4_2` 回错且原因含 `compute shader 4.2` 与 `4.0, 4.1 and 5.0 only` |
| `run_pixel_value_tests` | 与探针 `-sm5` 同形的 3 条语料（见下文）与片元位置像素中心的 6 个组合 | 把 `load_frag_coord` 换成某个像素的整数坐标后折叠，输出值或 `tg4` 的坐标与偏移逐位等于按像素中心算出的期望值。取值见[TGSI 到 NIR 的补充的测试](../t2n/testing.md)与[位运算与类型转换](../bits/README.md)的“测试”一节 |
| `run_if_label_tests` | 能翻译的 72 条语料，以及手写的 SM4 嵌套 `if`/`else` 加 `retc`、`discard` | TGSI 里每条 `UIF` 的标号等于同层 `ELSE` 或 `ENDIF` 的指令号，每条 `ELSE` 的标号等于同层 `ENDIF` 的指令号；手写程序有 4 个条件块且整链通过；只有 `endif` 的程序回错，原因含 `endif without a matching if`。输出 `if labels: 72 corpus files, 103 conditional blocks` |
| `run_corpus_tests` | 77 条语料各起一个子进程运行整链 | 与期望表逐条比对；汇总行为 `corpus: 76 passed, 1 planned reject, 0 planned abort, 0 unexpected` |

- `reject_double` 也解析到末尾。双精度的回错放在翻译层，解析层仍然读操作数与表项。
- `run_parse_error_reason_tests` 核解析失败的原因并进翻译原因：表外操作码的原因里有 `unknown opcode 236` 与阶段名 `ps_5_0`；`abort` 的原因里有 `D3D11_SB_OPCODE_ABORT` 与 `(207)`。

### 语料与当前结果

最近一次 `d3d10umd_shader_sm5` 的汇总行是 `corpus: 76 passed, 1 planned reject, 0 planned abort, 0 unexpected`。77 条语料里 76 条整链通过（其中 18 条外壳与 4 条域的逐项结果另由各自的 `run_hs_chain`／`run_ds_chain` 核）、1 条按计划回错，没有中止。

- 第一批 36 条里 35 条整链通过，只有 `reject_double` 按计划回错。
- 第二批 28 条：`call_*` 3 条整链通过；`ds_*` 4 条与 `hs_*` 16 条走完翻译、`tgsi_to_nir`、`poly_nir_lower_tes`/`poly_nir_lower_tcs` 与 panfrost 编译；`iface_array`、`iface_select`、`iface_member_texture` 3 条整链通过。`gs5_*` 3 条整链通过。
- 后加的 `hs_tri_maxtess` 带 `dcl_hs_max_tessfactor`，与其余 `hs_*` 一样整链通过。第二批 28 条加上它共 29 条。
- 另有 3 条与 DXSDK 计算、细分示例同一种写法：`cs_40_groupshared`（cs_4_0）、`hs_quad_patch_array` 与 `hs_tri_patch_yzw`（补丁常量上的 `dcl_indexrange`），都整链通过。
- 计算着色器的字节码能通过整个翻译循环，不被程序类型检查拦下；12 条 `cs_*` 语料里 11 条是 `cs_5_0`、`cs_40_groupshared` 是 `cs_4_0`，全部整链通过。
- 与探针 `-sm5` 同形的 3 条整链通过，另由 `run_pixel_value_tests` 在指定像素上核值：

| 语料 | 阶段 | 结果 | 覆盖什么 |
|---|---|---|---|
| `bits_msad4_window` | PS | 整链通过 | 与探针 `sm5_bits` 同一个 `msad4` 算式，`t = (uint)SV_Position.x`；fxc 拼 4 个窗口后发一条逐分量的 `msad` |
| `call_probe_branch` | PS | 整链通过 | 与探针 `sm5_call` 同一份 HLSL：`if_nz` 里写全输出再 `ret`，`if` 之后再写一遍；x 分量是 `SV_Position.x * 2` |
| `sample_gather_po_c_pixel` | PS | 整链通过 | 与探针 `sm5_gather` 同一份 HLSL：`GatherCmpRed` 的坐标与寄存器偏移都由 `SV_Position` 算出 |

| 语料 | 阶段 | 结果 | 覆盖什么 |
|---|---|---|---|
| `bits_bfe_bfi` | PS | 整链通过 | 位域提取与插入 |
| `bits_count_reverse` | PS | 整链通过 | 计数位、找最高位与最低位、位反转 |
| `bits_f16` | PS | 整链通过 | 半精度与单精度互转 |
| `bits_msad` | PS | 整链通过 | 四组字节差的和 |
| `cs_append_consume` | CS | 整链通过 | 追加与消耗计数器落在着色器缓冲槽 |
| `cs_atomics` | CS | 整链通过 | 结构化与有类型 UAV 上的原子 |
| `cs_atomics_imm` | CS | 整链通过 | 原始、结构化与有类型目标上的 `imm_atomic_*` |
| `cs_atomics_plain` | CS | 整链通过 | 原始与有符号目标上的 `atomic_*` |
| `cs_40_groupshared` | CS | 整链通过 | cs_4_0：结构化缓冲读、`u0` 结构化写、组内共享内存与 `sync_g_t`（NBodyGravityCS11 `CSMain` 的写法） |
| `cs_groupshared` | CS | 整链通过 | 组内共享内存读写与写回结构化 UAV |
| `cs_numthreads1024` | CS | 整链通过 | 1024 线程组与结构化 UAV 写入 |
| `cs_raw_buffer` | CS | 整链通过 | 原始 UAV 的读写 |
| `cs_rwtexture` | CS | 整链通过 | 有类型 2D 与 3D UAV 的写入 |
| `cs_tgsm_32k` | CS | 整链通过 | 32 KiB 组内共享内存 |
| `cs_tgsm_atomics` | CS | 整链通过 | 组内共享内存上的 `atomic_*` 与 `imm_atomic_*` |
| `cs_thread_ids` | CS | 整链通过 | 四类线程编号与结构化 UAV 写入 |
| `ps_coverage` | PS | 整链通过 | 覆盖输入 |
| `ps_depth_ge` | PS | 整链通过 | 保守深度输出 |
| `ps_depth_le` | PS | 整链通过 | 保守深度输出 |
| `ps_depth_div` | PS | 整链通过 | 算术指令写深度输出：`div oDepth, v1.z, v1.w`。取自 Unigine Superposition 两个像素着色器的写法，同一形状用自写 HLSL 覆盖 |
| `ps_depth_dot` | PS | 整链通过 | 算术指令写深度输出：`dp3_sat oDepth, v1.xyzx, v2.xyzx`，点积读源的全部分量、饱和照原指令 |
| `ps_earlydepth` | PS | 整链通过 | 提前深度标志 |
| `ps_eval_centroid_sample` | PS | 整链通过 | 质心与采样位置插值 |
| `ps_eval_snapped` | PS | 整链通过 | 1/16 像素偏移的插值 |
| `ps_eval_snapped_reg` | PS | 整链通过 | 寄存器偏移的插值 |
| `ps_uav_raw_read` | PS | 整链通过 | 原始与结构化 UAV 的读取与两种 `bufinfo` |
| `ps_uav_read` | PS | 整链通过 | 有类型 UAV 的读取 |
| `ps_uav_write` | PS | 整链通过 | 有类型 UAV 的写入 |
| `reject_double` | PS | 回错 | 双精度指令，按操作码名与编号回错 |
| `sample_buf_dims` | PS | 整链通过 | 有类型缓冲的 `bufinfo` |
| `sample_deriv` | PS | 整链通过 | 粗、细两种导数 |
| `sample_gather_cmp` | PS | 整链通过 | 比较值参与的 gather |
| `sample_gather_components` | PS | 整链通过 | 三个通道的 gather |
| `sample_gather_offset` | PS | 整链通过 | 立即数偏移的 gather |
| `sample_gather_po` | PS | 整链通过 | 寄存器偏移的 gather |
| `sample_gather_po_c` | PS | 整链通过 | 比较值加寄存器偏移的 gather |
| `sample_load_offset` | PS | 整链通过 | 立即数偏移的取数 |
| `vs_buffers` | VS | 整链通过 | 顶点阶段读结构化与原始缓冲 SRV |
| `vs_bufinfo` | VS | 整链通过 | 原始与结构化 SRV 的 `bufinfo`，两种换算 |

- `reject_double` 的原因由单测核对为 `double-precision opcode D3D11_SB_OPCODE_FTOD (202) is not supported: the GPU has no FP64`。
- 回错是按计划的：每组指令都在对应的模块里翻译，没翻到的项按操作码名与编号回错。
- 每条语料覆盖什么另见 `sm5corpus/` 各文件的第二行注释。目标操作码在生成前用 `fxc /Fc` 核对确实出现，没有被优化掉。

第二批 28 条与后加的 `hs_tri_maxtess` 按当前实际结果登记，后续翻译完成后改写期望表。

| 语料 | 阶段 | 结果 | 覆盖什么 |
|---|---|---|---|
| `call_sm4` | PS | 整链通过 | SM4 的函数调用；fxc 内联，字节码里没有 `call` |
| `call_sm4_cond` | PS | 整链通过 | 分支里的函数调用；内联后剩 `if` 与两条等价流 |
| `call_sm5` | PS | 整链通过 | SM5 的分支调用；两个函数被内联，只有 `if`/`else` |
| `ds_isoline` | DS | 整链通过 | 等值线域的域坐标、补丁常量与控制点插值 |
| `ds_quad` | DS | 整链通过 | 四边形域的双线性插值、四条边因子与两个内部因子 |
| `ds_tri` | DS | 整链通过 | 三角域的重心插值、边因子与内部因子 |
| `ds_tri_cp32` | DS | 整链通过 | 32 个输入控制点，读首尾两个 |
| `gs5_instance` | GS | 整链通过 | `[instance(4)]` 与 `SV_GSInstanceID`，`dcl_gsinstances` |
| `gs5_streams` | GS | 整链通过 | 两个点流：`dcl_stream` 与两条 `emit_stream`；`active_stream_mask = 0x3` |
| `gs5_tristream_restart` | GS | 整链通过 | 三角形流的 `RestartStrip`，`cut_stream`；poly 走动态索引形状 |
| `hs_cp1` | HS | 整链通过 | 输入与输出控制点各 1 个 |
| `hs_cp16` | HS | 整链通过 | 16 个控制点；分叉阶段实例数 2（`dcl_hs_fork_phase_instance_count`） |
| `hs_cp32` | HS | 整链通过 | 32 个控制点；分叉阶段实例数 2、`vForkInstanceID` |
| `hs_isoline_integer` | HS | 整链通过 | 等值线域、整数划分：两条边因子 |
| `hs_isoline_frac_odd` | HS | 整链通过 | 等值线域、奇分数划分：边因子读输入控制点 |
| `hs_isoline_frac_even` | HS | 整链通过 | 等值线域、偶分数划分 |
| `hs_isoline_pow2` | HS | 整链通过 | 等值线域、2 的幂划分：两条边因子从立即常量缓冲写满，fxc 把条件展平 |
| `hs_quad_integer` | HS | 整链通过 | 四边形域、整数划分：四条边因子与两个内部因子写满 |
| `hs_quad_frac_odd` | HS | 整链通过 | 四边形域、奇分数划分：两个内部因子不同 |
| `hs_quad_frac_even` | HS | 整链通过 | 四边形域、偶分数划分 |
| `hs_quad_patch_array` | HS | 整链通过 | 四边形域：补丁常量 `.x` 数组按分叉实例下标写，`dcl_indexrange o6.x 7` 盖到下一阶段才声明的 `o7`、`o9`、`o11`（SubD11 `SubDToBezierHS4444` 的情形） |
| `hs_quad_pow2` | HS | 整链通过 | 四边形域、2 的幂划分：四条边因子从立即常量缓冲写满、两个内部因子写常量，fxc 把条件展平 |
| `hs_tri_integer` | HS | 整链通过 | 三角域、整数划分：fxc 省掉直通的控制点阶段，要隐式直通 |
| `hs_tri_frac_odd` | HS | 整链通过 | 三角域、奇分数划分：`SV_PrimitiveID` 进内部因子 |
| `hs_tri_frac_even` | HS | 整链通过 | 三角域、偶分数划分：控制点阶段自乘 |
| `hs_tri_maxtess` | HS | 整链通过 | 三角域、整数划分：`[maxtessfactor(64.0)]` 发 `dcl_hs_max_tessfactor` |
| `hs_tri_patch_yzw` | HS | 整链通过 | 三角域：边因子占 `o0.x`～`o2.x`，补丁常量打包在 `o0.yzw`～`o3.yzw`，`dcl_indexrange o0.yzw 4`（PNTriangles11 外壳的打包），两种范围各自展开 |
| `hs_tri_pow2` | HS | 整链通过 | 三角域、2 的幂划分：三条边因子从立即常量缓冲写满、内部因子写常量，fxc 把条件展平 |
| `iface_select` | PS | 整链通过 | 一个接口两个实现，静态下标，`dcl_interface` 与 `fcall` |
| `iface_array` | PS | 整链通过 | 接口数组，常量缓冲下标，`dcl_interface_dynamicindexed`；动态下标按字与分量取选择下标 |
| `iface_array_member` | PS | 整链通过 | 接口数组 + 类成员：`this[r.x + 基址]`、`cb[this.x][this.y]` 与类成员纹理 |
| `iface_instance4` | PS | 整链通过 | 类实例 4 与 5：选择下标跨到第二个 `vec4` |
| `iface_member_cb` | PS | 整链通过 | 类数据成员：`this.yxyy` 之后 `cb[r.y + 0][r.x + 0]` |
| `iface_member_texture` | PS | 整链通过 | 类成员的 `this` 数据与类成员纹理、采样器基址（`t[reg + imm]`、`s[reg + imm]`） |

- 整链里 `ds_*` 4 条与 `hs_*` 18 条都记作普通通过（`CORPUS_PASS`）：语料子进程跑完整链，逐项结果另由 `run_hs_chain`／`run_ds_chain` 核。`iface_*` 三条也整链通过（翻译、`tgsi_to_nir`、`nir_validate_shader` 与 panfrost 编译）。
- 只解析时 77 条全部读到底（`corpus parse to end: 76 clean, 1 planned parse reject of 77`）。
- `iface_member_texture` 不再撞 `this` 相对下标的断言：`this` 按槽 14 的布局取值，相对下标的资源与采样器按偏移落成 NIR。77 条语料现在没有中止项。
- `hs_cp16`、`hs_cp32` 的 `dcl_hs_fork_phase_instance_count 2` 是 fxc 按补丁常量函数的输出自动发出的，见下面"fxc 编不出的形状"。

### fxc 编不出的形状

编第二批语料时用 `fxc /Fc` 核对了每条的目标操作码，有五项 HLSL 写不出，语料里只能覆盖 fxc 实际发出的部分，其余由手写 token 流覆盖：

| 想要的形状 | fxc 10.1 的实际行为 | 语料里的替代 |
|---|---|---|
| 分叉阶段的实例数 | `[instance(n)]` 在 HLSL 里没有定义，写在函数上只有 `warning X3554: unknown attribute instance` | fxc 按补丁常量函数的输出自动发 `dcl_hs_fork_phase_instance_count`（三角 3、四边形/等值线 2 起），`hs_cp16`/`hs_cp32` 是 2 |
| 合并阶段的实例数 | 同上；`SV_ForkInstanceID`、`SV_JoinInstanceID` 不是 HLSL 语义（`error X4502`） | 只能手写 token 流 |
| `call`、`callc` | `[call]` 属性被忽略（`warning X3554`），函数一律内联；`/Gec`、`/Gfp`、`/Od` 与循环体都试过，字节码里没有 `call` | `call_*` 四条覆盖内联后的等价流；`call`、`callc` 由手写流核 |
| 没有控制点阶段 | `[outputcontrolpoints(0)]` 会被当成输入控制点数，仍发一条空的 `hs_control_point_phase` | `hs_tri_integer` 的控制点阶段是直通赋值，fxc 把它省掉，正好覆盖没有控制点阶段 |
| TessFactor 部分写 | 补丁常量函数里按条件写因子会被展平成无条件写满，值挪进立即常量缓冲；真的少写一个因子时报 `error X4580: Output variable PatchConstant contains a system-interpreted value (SV_TessFactor) which must be written in every execution path of the shader` | 三条 `hs_*_pow2` 覆盖的是展平后的写满形状；部分写由手写 token 流补 |

### 离线普查

77 条语料编出的 DXBC 也是普查工具的输入。把 `ShaderSM5_corpus.h` 的数组或 fxc 的 `/Fo` 输出写成 `.dxbc`，放进 `tmp\sm5corpus-dxbc\`，逐个输入 `d3d10umd_shader_test`。

```
& mesa\build\d3d10-x64t\src\gallium\frontends\d3d10umd\d3d10umd_shader_test.exe (Get-ChildItem tmp\sm5corpus-dxbc\*.dxbc).FullName
```

结果：每个文件一行 `RESULT`，含 `bin_hash=`、`gs=` 等字段。SM5 的行末尾多 `model=<主>_<次>`，计算阶段再加 `group=<x>x<y>x<z>`；翻译失败时 `group=-`。4.x 的行不加字段，59 个 dwm 着色器的基线逐行比对仍然成立，见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。

| 语料 | 阶段 | 普查结果 | 与期望表的关系 |
|---|---|---|---|
| 76 条整链通过项 | VS、PS、CS、GS | `nir=ok pan=ok`，`model=5_0`，CS 有 `group=`，GS 有 `gs=`、`poly=`；六条 `iface_*` 也是这一行 | 与 `corpus: 76 passed` 一致 |
| 1 条回错项 | PS | `nir=xlate-fail pan=skip`，`bin_hash=-` | 与 `1 planned reject` 一致 |

- 普查工具在主进程里逐条运行，跑到第一条 `ds_*`（`ds_isoline`）时 panfrost 在 `bifrost_compile.c` 的 `load_per_vertex_input` 上断言并退出（普查只做翻译与 NIR，不走 `src/poly` 的细分改写），所以一次执行完只到 `cs_*` 与 `ds_*` 的字母序位置为止，`gs5_*`、`hs_*`、`iface_*` 在同一次执行里没有 `RESULT` 行。`hs_*`、`ds_*` 的整链由单测的 `run_hs_chain`／`run_ds_chain` 核，`iface_*` 由 `run_iface_chain` 核。
- 77 条各自单跑（每次输入一个文件）时每条都会给出 `RESULT` 行或退出码，判据与整链用例相同。

- 普查工具只把翻译失败记成 `xlate-fail`，原因行在 `BEGIN` 之后的 `translate FAILED (clean error): …`。
- 0 字节的二进制（例如只有无标志 `sync` 的程序）记 `pan=empty`，不记 `pan=FAIL`。`empty` 表示没有要编的指令，不是编译失败。

## 重新生成语料

1. 修改或新增 `mesa/tests/sm5corpus/` 下的 HLSL。第一行写 fxc 参数，例如 `// fxc: /T ps_5_0 /E main`；文件名用小写下划线，以指令组开头。
2. 生成头文件。脚本用本机的 `fxc.exe`，加 `/Qstrip_reflect /Qstrip_debug`，取 SHDR 或 SHEX 段的 32 位字。

   ```
   pwsh -NoProfile -File mesa\tests\tools\gen-sm5corpus.ps1 -Src mesa\src\mesa-26.0.8
   ```

   结果：`gen-sm5corpus: wrote ...\ShaderSM5_corpus.h (74 files, 6399 words)`。

3. 只比对、不写。

   ```
   pwsh -NoProfile -File mesa\tests\tools\gen-sm5corpus.ps1 -Src mesa\src\mesa-26.0.8 -Check
   ```

   结果：`gen-sm5corpus: header is up to date (74 files, 6399 words)`，退出码 0。

4. 用 `fxc /Fc` 看汇编，确认目标操作码确实出现，没有被优化掉。
5. 在 `ShaderSM5_test.c` 的期望表里加一条，先按当前实际结果写，再运行第 1 步。

- 生成按文件名排序，缩进与数字格式固定，连续运行两次逐字节相同。
- `ShaderSM5_corpus.h` 是生成物，提交进 git，不要手工修改。
- 有语料无法编译或头文件不一致时，脚本写一行英文 `error:` 并退出码 1；无法编译时同时转发 fxc 的报错行。

## 开发板测试

功能等级缺省报 11_1（`RK_UMD_FL11=0` 退到 10_1），报 11_x 的进程会送 SM5 字节码，本模块的翻译代码在那些进程里执行。上板另核 4.x 的路径不变，做法见[着色器模型 4.0 与 4.1](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.1942 | 回归 `-Resident -Session1 -GlExpect pass` 0 失败；`d3d11probe` 的缺省套、`-fl101`、`-gs`、`-so` 在 ARM64 与 32 位探针上逐项全过（8/12/21/12 项）；开机后 17 份用户态驱动日志里着色器翻译失败行 0 条 |
| 2026-11-08 | —（未上板） | `d3d10umd_shader_sm5` 0 失败，语料 73 通过 + 1 按计划回错；NBodyGravityCS11、HDRToneMappingCS11、ComputeShaderSort11、SubD11、PNTriangles11 的 40 个着色器经离线普查全部 `nir=ok pan=ok` |
