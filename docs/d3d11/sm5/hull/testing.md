# 外壳着色器的阶段的测试

本文件写外壳着色器声明、阶段折叠、隐式直通、细分因子与补丁常量输出、带下标的输出写、编号输入与控制点读取的单元测试、语料结果与验证记录。用例在 `d3d10umd_shader_sm5` 里，共用基座见[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
mesa\build\d11-sm5.t1-t11-x64t\src\gallium\frontends\d3d10umd\d3d10umd_shader_sm5.exe
```

外壳的整链走完 `tgsi_to_nir`、`poly_nir_lower_tcs` 与 panfrost v10 编译。panfrost 的编译器没有 TCS 阶段（`bifrost_compile.c` 对 TCS 的 `load_invocation_id` 直接断言），所以外壳先由 `poly_nir_lower_tcs` 改成计算程序（补丁缓冲与屏障换成全局读写，调用号从工作组与组内线程号算），再按计算程序进 panfrost（`ShaderTestHarness.c` 的 `compile_tcs_panfrost`，与 asahi 的 `agx_compile_variant` 同一做法）。用例核三件事：折出来的 TGSI（段数、条件块、循环、屏障、输出源）、落成的 NIR（输出控制点个数、数组形状、调用号载入、细分因子分量、补丁变量），以及改写后写进 tess 参数缓冲的因子槽与 panfrost 二进制。外壳的 token 流由用例手写（`hs_program_init` 一族），形状照 `fxc` 编出的语料；fxc 的字节码另由语料那一档整条运行。

外壳与域只能带 DDI 三段签名翻译。单测只有 SHEX 正文，没有 DXBC 容器的 ISGN、OSGN、PCSG 部件；基座按字节码的声明生成三段签名（`ShaderTestHarness.c` 的 `test_tess_signatures_from_code`，单测的翻译入口 `test_translate` 用它走 `Shader_tgsi_translate_tess`）：`v#` 与 `vicp`/`vcp` 进输入段；外壳控制点阶段及其前的声明段的 `o#`、`vocp`、域的 `o#` 进输出段；外壳分叉与合并阶段的 `o#`、外壳与域的 `vpc#` 进补丁常量段（归段的规则照 dxbc-spirv 的 `selectSignature`，`[参考: ext-src/dxbc-spirv/dxbc/dxbc_io_map.cpp:2195-2211]`）。同一段里（寄存器, 系统值）相同的声明并成一条。要造字节码推不出的输入、输出两段（例如 fxc 裁掉了全部输入声明的直通外壳）的用例自给这两段，补丁常量段仍按字节码生成（`run_hull_chain_io`、`run_domain_chain_io`）；自给补丁常量段的用例用 `run_hull_chain_sig`。

poly 的四个缓冲指针（tess 参数、顶点参数、前一级顶点输出、几何参数）在驱动里由系统值给（`PAN_SYSVAL_POLY_TESS_PARAMS` 与 `_VERTEX_PARAMS` / `_GEOMETRY_PARAMS`，绘制前由细分派发链按这一笔的布局填），单测把它们换成常量地址，只为编过；因子落点核的是地址里的常量偏移，与这些地址的取值无关。

| 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| `run_hs_phase_tests` | 控制点阶段加一个分叉阶段（实例数 2、输出控制点 4）；控制点阶段加合并阶段；分叉阶段实例数 5 超过输出控制点 2 | `TCS_VERTICES_OUT` 等于声明的输出控制点数；一个条件块、零个循环（前两条）；实例数超限时一个循环、两个条件块（实例范围与循环出口）；TGSI 屏障 2 条（控制点阶段之后、阶段收尾）；外壳 TGSI 的 `RET` 为 0，过 `tgsi_to_nir` 后 NIR 里仍有 2 条屏障（补丁阶段可达）；有控制点阶段时直通的 `MOV` 为 0 |
| `run_hs_subroutine_tests` | 外壳的子程序（fxc 把子程序体排在最后一个阶段的 `ret` 之后）：控制点阶段 `mov o0, v[0][0]`、`ret`；分叉阶段声明第一条外边因子、`call l0`、`ret`；子程序 `l0` 读 `vicp[1][0].x` 写因子、`ret`；子程序 `l1` 只有 `ret` | 翻译成功；TGSI 有两个 `BGNSUB`，子程序内（`BGNSUB` 与 `ENDSUB` 之间）有 `RET`；主程序仍有屏障，过 `tgsi_to_nir` 后 NIR 里有屏障；经 poly 改写编出 panfrost v10 二进制 |
| `run_hs_passthrough_tests` | 没有控制点阶段、带 `SV_Position` 的输入输出签名、实例数 4；签名按字节码生成（输出段为空）；输入 2 个输出 3 个控制点；补丁阶段读 `vocp`；0 个输出控制点 | 带签名：直通的 `MOV` 1 条（源带 `Dimension` 与 `DimIndirect`）、一个循环、屏障 2 条（直通之后、阶段收尾），NIR 里输入与输出都是 `VARYING_SLOT_POS`、输出是 2 个控制点的数组、只写一次；输出段为空：直通 0 条、屏障 1 条；控制点数不等回错写两个数；补丁阶段读 `vocp` 翻译通过；0 个输出控制点翻译通过、直通 0 条；有控制点阶段时直通为 0 |
| `run_tess_signature_tests`（与域共用，见 [域着色器与细分参数](../domain/testing.md)） | DDI 签名进翻译：不带签名翻译外壳与域（`Shader_tgsi_translate`，以及签名为 NULL 的 `Shader_tgsi_translate_tess`）；没有控制点阶段、输入不带系统值名字；签名输入、输出两段给 `SV_Position`；输入掩码 `.x`、输出掩码 `.xy`；输出签名没有这一寄存器；条目是 `UNDEFINED`；有控制点阶段的普通控制点输出 | 不带签名时翻译回错，原因含 `hull shader (type 3)` 或 `domain shader (type 4)` 与 `without the DDI tessellation I/O signatures`；签名按字节码生成时输入是 `GENERIC`、不发直通；带签名时输入与输出都是 `POSITION`、直通的 `MOV` 写掩码等于输出条目的掩码（`.xy` 或 `.xyzw`）；输出签名的寄存器没有输入条目时按输出条目声明输入再搬；`UNDEFINED` 条目保持 `GENERIC`；有控制点阶段时普通控制点输出按签名落成 `POSITION` |
| `run_patch_constant_map_tests` | 合并阶段 `dcl_input_siv vpc0.x` 读分叉阶段写的边因子；域 `vpc[r0.x + 0]` 读 `dcl_indexrange vpc0.xyzw 4`；带补丁常量签名的外壳，范围 `o4.x 2` 盖到只在签名里的 `o5`；同一份程序交按字节码生成的签名（只有 `o4.x`）；声明了签名里没有的分量；域声明 `vpc0.x` 的因子而补丁常量段为空；段的条数为 1 而指针为空；按 fxc 编出的外壳 `hs_shared_output` 生成签名 | 合并阶段读因子翻译通过、有从输出读的 `MOV`；域的带下标读 16 条 `UCMP` 且整链通过；`PATCH4`、`PATCH5` 两个输出都声明且整链通过；只有 `o4.x` 的签名下声明 `PATCH4`、不声明 `PATCH5`（范围不往表里添）；签名里没有的分量回错含 `o4.y` 与 `the patch constant signature has nothing`；空段回错含 `vpc0.x` 与 `has nothing there (0 entries`；空指针回错含 `has 1 entries but no entry pointer`；生成的补丁常量段与 fxc 的补丁常量签名相同（`o0.x`～`o2.x` 三条边因子、`o3.x` 内部因子、`o0.y` 补丁常量，共 5 条），输入、输出两段为空 |
| `run_hs_reject_tests` | 输入控制点数 0～33；输出控制点数 0、33；阶段实例数 0、33；实例数声明在输出控制点数之前、不在阶段头上、写进另一种阶段；域 0～3、划分方式 0～7、输出拓扑 0～7；2 的幂划分的属性；因子写在控制点阶段、因子掩码不是 `.x`、`dcl_indexrange` 的 `.x` 同时盖到细分因子 `o0` 与补丁常量 `o1`（`hs_index_range_mixed`）；外壳 4.0 | 输入控制点数 1～32、输出控制点数 0（域与两个三位枚举的合法值）能翻；`hs_index_range_mixed` 翻译通过（映射表按分量落点）；其余回错且原因含 `must be 1..32`、`must be 0..32`、`must be 1..4`、`must be 1..3`、`must be declared first`、`first instruction of a fork or join phase`、`join phase instance count declared inside a fork phase`（两个阶段名不写反）、`outside a fork or join phase`、`factors are scalar`；2 的幂划分不发 `TCS_TESS_FACTOR_ROUND_TO_POW2`（属性值是 0）；外壳 4.0 回错含 `5.0 only` |
| `run_hs_factor_table_tests` | 三种域 × 十二个细分因子系统值，按 D3D 输出寄存器顺序声明并写与寄存器号绑定的常量（外部 1 起、内部 10 起，都在上限 64 内） | NIR 的 `tess_level_outer` 是 4 元素数组、`tess_level_inner` 是 2 元素数组；三角 3 条 outer store + 1 条 inner，四边形 4 + 2，等值线 2 + 0；每个 store 的分量下标与值都等于 [design.md](design.md) 排列表的那一行（四边形 `U inside` 在 `inner[0]`、`V inside` 在 `inner[1]`） |
| `run_hs_poly_factor_tests` | 同一张因子表 × 三种域 × 四种划分，经 `poly_nir_lower_tcs` 之后的落点与 panfrost 编译 | 每个 D3D 因子在 tess 参数缓冲上恰好一条 store，槽号等于 [design.md](design.md) 排列表的 NIR 列（`outer[0..3]` → 槽 0～3，`inner[0..1]` → 槽 4、5）；四种划分都核 store 的常量值，都等于寄存器号绑定的值（2 的幂划分与整数划分一样不改因子；用例的因子有 3、5、10 这类不是 2 的幂的值，外壳若再取整会被发现）；十二个程序都编出非空二进制，线程组 x 等于声明的输出控制点数 |
| `run_hs_patch_output_tests` | 补丁阶段里两个分量分两次 `dcl_output o4` 并各写一次 | NIR 有 `VARYING_SLOT_PATCH0 + 4` 变量，是补丁级、非 compact、非数组；2 条 store；`patch_outputs_written` 含第 4 位 |
| `run_hs_indexed_output_tests` | 分叉阶段实例数 2、因素 `o0`/`o1`、`dcl_indexrange o0.x 2`、`mov o[r0.x + 0].x, l(5.0)` | 条件块 3 条（阶段 1 + 每槽 1）；NIR 的 `tess_level_outer` 有 2 条 store；没有输出源读取 |
| `run_hs_fork_instance_factor_tests` | fxc 编出的两份真实外壳：`hs_fork_factor_primid`（探针 `tess_primid` 的外壳，三角域）与 `hs_fork_factor_instq`（探针 `tess_inst`、`tess_indirect` 的外壳，四边形域，78 个字）。所有因子取 4.0，fxc 合成带实例数的分叉阶段、按 `vForkInstanceID` 写 `o[r0.x + 基址].x` | 走完翻译、`tgsi_to_nir` 与 poly 改写，拆成标量并折叠后，每个声明的因子槽至少一条写、每条写存的都是 4.0（`0x40800000`），没声明的槽没有写 |
| `run_hs_input_id_tests` | 控制点阶段 `vOutputControlPointID`；分叉阶段 `vForkInstanceID`、`vPrim`；合并阶段 `vJoinInstanceID`；四个编号各写进一个因子 | `INVOCATIONID` 与 `PRIMID` 系统值各声明 1 次；NIR 至少一次 `load_invocation_id`；三份因子都对上 `tess_level_outer` |
| `run_hs_control_point_read_tests` | 控制点阶段读 `v[cp][reg]`（类型 0），分叉阶段读 `vicp[cp][reg]`（类型 25）；分叉阶段读 `vocp[cp][reg]`（类型 26） | 类型 25 的读走完整链；类型 26 的读翻成一条带控制点下标的 TGSI 输出源（`output_src_reads` 为 1），整链由下一行的用例核 |
| `run_hs_output_cp_read_tests` | `hs_output_cp_read_cp0`、`hs_output_cp_read_cp1`：控制点阶段写 `o0`（输入、输出各 2 个控制点），分叉阶段读 `vocp[0][0]`、`vocp[1][0]` 写三角域的第一条外边因子；`hs_output_cp_read_in2_out3_cp2`：输入 2 个、输出 3 个控制点，`vocp` 声明为 `[3]`，读 `vocp[2][0]`；`hs_vocp_count_is_input_count`：同样输入 2、输出 3，`vocp` 却声明为 `[2]` | 前三例：翻译与 `tgsi_to_nir` 都通过；输出变量是输出控制点个数（2 或 3）的数组，上面恰一条 `load_deref`（vocp 的读）与一条 `store_deref`（控制点阶段），写的数组下标不是常量（调用号）、写排在读之前；经 `poly_nir_lower_tcs` 后 2 条 `store_global`（因子槽 0、逐顶点输出槽 6）与 1 条 `load_global`，读的槽 = 6 + 4 × 读的控制点号（cp0 得 6、cp1 得 10、cp2 得 14，与写的槽只有控制点那一项不同）；程序编出非空 panfrost v10 二进制。第四例回错，原因含 `dcl_output_control_point_count says 3` |
| `run_hs_patch_input_tests` | 分叉阶段写补丁常量 `o4.x`，合并阶段 `dcl_input vpc4` 读它 | 翻译与 `tgsi_to_nir` 都通过；同一条补丁输出上有一次 `load_deref`（合并阶段读到分叉阶段的值） |
| `run_hs_tess_property_tests` | 外壳的细分声明进自己的 TCS NIR：两条 fxc 编出的新字节码（四边形域 + 奇分数划分 + 点输出、三角域 + 偶分数划分 + 逆时针三角输出）与语料里两条真实字节码（`hs_isoline_frac_odd` 的等值线 + 线输出、`hs_tri_frac_odd` 的三角 + 顺时针三角输出） | `nir->info.tess` 的四项等于外壳声明的值：`_primitive_mode` 为四边形/等值线/三角、`spacing` 为奇分数或偶分数、`point_mode` 只在点输出为 1、`ccw` 只在逆时针三角为 1；每条同时核 `tcs_vertices_out` 仍是外壳声明的输出控制点数（写这几项不盖掉它） |
| `run_hs_phase_return_tests` | 阶段里的返回：`hs_fork_retc`（控制点阶段加两个分叉阶段，第一个分叉阶段里 `retc_nz r0.x`，两个分叉阶段各写一个补丁常量）与它的基准 `hs_fork_retc_base`（同形状去掉 `retc`）；`hs_fork_ret_in_if`（fxc 编出的补丁常量函数，条件块里的 `ret`）；`hs_fork_ret_in_loop`（分叉阶段里 `loop` 内 `if_nz` 里 `ret`，`endloop` 之后写补丁常量） | `hs_fork_retc`：翻译与 `tgsi_to_nir` 通过；TGSI 的 `RET` 为 0、屏障 3 条、`BGNLOOP` 3 条（每个阶段体一层单趟循环）、`UIF` 3 条；NIR 屏障数等于 `hs_fork_retc_base`（两者相同这条断言只用来防退化，判别力在 `RET` 与 `BGNLOOP` 计数），基准的 `BGNLOOP` 与 `BRK` 都是 0（没有阶段内返回的外壳不包循环）。`hs_fork_ret_in_if`：`RET` 为 0、`BGNLOOP` 1 条、`BRK` 2 条（条件块里的 `ret`、阶段体收尾各一条；阶段收尾的那条 `ret` 不发 `BRK`）。`hs_fork_ret_in_loop`：`RET` 为 0、`BGNLOOP` 2 条（D3D 的 `loop` 与阶段体）、`BRK` 3 条（D3D 循环里的 `ret`、把它带出循环的那条、阶段体收尾）；D3D 那个 `ENDLOOP` 之后紧跟 `UIF`、`BRK`、`ENDIF`。三例都过 `tgsi_to_nir` 与 `nir_validate_shader`。域侧的对照 `ds_ret_in_if`（`run_ds_ret_tests`，同一份 fxc 字节码）核 TGSI 恰一条 `RET` 且落在 `UIF` 与 `ENDIF` 之间 |
| `run_program_type_tests` | 两个 DWORD 的空外壳程序、外壳 4.0；域着色器；cs_4_0、cs_4_1、cs 4.2 | 空外壳程序回错含 `dcl_output_control_point_count`；外壳 4.0 回错含 `5.0 only`；cs_4_0 与 cs_4_1 放行；cs 4.2 回错含 `4.0, 4.1 and 5.0 only` |
| `run_opcode_table_tests` | 113～116 与 147～154 这 12 条操作码各按最小形状解析一遍 | 解析无错、操作码下标对；控制点数、域、划分方式、输出拓扑、最大细分因子与阶段实例数的字段等于输入值 |

- 条件块与循环的条数从 TGSI 令牌数（`UIF`、`BGNLOOP`），屏障从 TGSI 的 `BARRIER` 数。外壳程序的阶段里不发 `RET`：发出会让 `tgsi_to_nir` 把补丁阶段与屏障一起删掉，因此另外核 TGSI 里 `RET` 为 0、`hs_cp_fork` 的 NIR 屏障仍为 2。子程序里的 `RET` 照发，由 `run_hs_subroutine_tests` 核。含阶段内返回的外壳把阶段里的返回发成 `BRK`（跳出阶段体的单趟循环），条数从 TGSI 的 `BRK` 数，前后相邻关系按 `scan_hull_tgsi` 记下的操作码序列核（`ENDLOOP` 之后是否紧跟 `UIF`、`BRK`、`ENDIF`）。
- 输出控制点个数从 `nir->info.tess.tcs_vertices_out` 读；调用号载入从 `nir_intrinsic_load_invocation_id` 数；细分因子按输出变量上的 store 下标与常量位形核。
- 读 `vocp` 的两个用例从改写后的程序里收 `store_global` 与 `load_global` 的地址常量（`ShaderTestHarness.c` 的 `tess_addr_const_el`，动态项按 0 算），读的槽与写的槽都在每补丁的前几个 float 里，见上表。
- `nir_validate_shader` 在每个外壳用例的 `tgsi_to_nir` 之后运行一次。

## 语料结果

语料里 18 条 `hs_*`：第二批的 16 条（三角、四边形、等值线三种域 × 整数、奇分数、偶分数、2 的幂四种划分；控制点 1、3、4、16、32；有与没有控制点阶段；分叉阶段带实例数），另有补丁常量范围的 2 条。18 条都走完整链：翻译、`tgsi_to_nir`、`poly_nir_lower_tcs` 与 panfrost 编译，各自编出非空二进制：

- 外壳语料记作普通通过，与其它阶段同一条判据（panfrost 二进制非空、链里没有 `CHECK` 失败）。
- 语料汇总行是 `corpus: 76 passed, 1 planned reject, 0 planned abort, 0 unexpected`（77 条）：18 条 `hs_*` 与 4 条 `ds_*` 都记作普通通过，逐项结果由上面的 `run_hs_chain` 单独核。唯一按计划回错的是 `reject_double`；六条 `iface_*`（带 DDI 签名的隐式直通配对）整链通过。
- 十六条里有 6 条带控制点阶段（`hs_cp1`、`hs_isoline_frac_even`、`hs_isoline_frac_odd`、`hs_quad_frac_even`、`hs_quad_integer`、`hs_tri_frac_even`），控制点阶段读 `v[控制点][寄存器]`、写 `o`，补丁阶段读 `vicp`；这几条读控制点输入时会碰到 poly 的顶点输出缓冲指针（`load_vs_outputs_poly`），整链必须把那个指针也替换掉才能编过。其余 10 条没有控制点阶段，走隐式直通，补丁阶段由 `vForkInstanceID` 打开。
- `hs_cp16`、`hs_cp32`、`hs_tri_integer` 等带 `dcl_indexrange` 的语料把 `o[r0.x + 基址].x` 展开成逐槽条件写；`hs_tri_frac_odd` 的补丁阶段读 `vPrim`；`hs_tri_maxtess` 的 `dcl_hs_max_tessfactor` 进了 TGSI 属性；2 的幂划分语料按整数划分翻译，不发取整属性。
- `hs_quad_patch_array`、`hs_tri_patch_yzw` 两条覆盖补丁常量上的 `dcl_indexrange`：前者是补丁常量 `.x` 数组，范围 `o6.x 7` 盖到下一阶段才声明的 `o7`、`o9`、`o11`（SubD11 外壳的写法）；后者的边因子占 `o0.x`～`o2.x`，补丁常量打包在 `o0.yzw`～`o3.yzw`（PNTriangles11 外壳的写法），两种范围各自展开。
- 16 条外壳语料的补丁常量函数只收 `InputPatch`，没有读输出控制点（`OutputPatch`）的。按控制点读输出（`vocp`）由手写的 `run_hs_output_cp_read_tests` 两个用例覆盖，与本节的手写用例同样走完整链。

## 开发板测试

上面这组测试在当时的 10_1 缺省上跑，运行时不送 SM5 字节码；进程设了 `RK_UMD_FL11=1` 时驱动报 11_0，运行时才把 `hs_5_0` 送进来。现行驱动缺省报 11_1，`RK_UMD_FL11=0` 时退到 10_1，本模块的路径只在报 11_x 的进程里执行（板上核对是探针的 `-tess` 组，见[探针](../../validation/probe-tess-gs/README.md)）。4.x 路径不变的核对照旧：59 个开发板取的 dwm 着色器重放，`bin_hash` 与基线逐条相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | —（未上板） | `d3d10umd_shader_sm5` 0 失败；语料 38 通过 + 16 到 NIR + 9 按计划回错 + 2 按计划中止；59 个 dwm 着色器 `bin_hash` 与基线相同 |
| 2026-11-02 | —（未上板） | `d3d10umd_shader_sm5` 0 失败；语料 61 通过 + 3 按计划回错 + 1 按计划中止；十六个外壳语料与十二个"域 × 划分"用例都经 poly 编出 panfrost 二进制；59 个 dwm 着色器 `bin_hash` 与基线相同 |
| 2026-11-04 | —（未上板） | `d3d10umd_shader_sm5` 0 失败；语料 70 通过 + 1 按计划回错；`hs_output_cp_read_cp0`、`hs_output_cp_read_cp1` 整链编过 panfrost v10，读的槽分别为每补丁第 6、10 个 float（与写的槽 6 只差控制点那一项）；59 个 dwm 着色器 `bin_hash` 与基线逐条相同 |
| 2026-11-04 | —（未上板） | `run_hs_tess_property_tests` 四条真编 `hs_5_0` 字节码的 TCS NIR 四项等于外壳声明值（奇分数与偶分数划分，点、线、顺时针三角、逆时针三角四种输出拓扑），`tcs_vertices_out` 未受影响；`ds_quad` 的域路径四项与改动前相同；`d3d10umd_shader`、`d3d10umd_shader_sm5` 都通过；59 个 dwm 着色器 `bin_hash` 与基线逐条相同 |
| 2026-11-08 | 30.0.1108.649、30.0.1108.1025 | 开发板通过：开关打开时 `fl11probe -tess` ARM64、x64 都是 `RESULT pass=14 fail=0`；`fl11probe` 缺省组（`-cs -uav -sm5 -pipe -tess`）`pass=47 fail=0`，断言 0 |
