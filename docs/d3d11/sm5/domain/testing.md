# 域着色器与细分参数的测试

本文件写域着色器的声明段、四个 TES 属性、域坐标、控制点读、补丁常量与细分因子输入的单元测试、语料结果与验证记录。用例在 `d3d10umd_shader_sm5` 里，共用基座见[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
mesa\build\d11-sm5.t1-t11-x64t\src\gallium\frontends\d3d10umd\d3d10umd_shader_sm5.exe
```

域的整链走完 `tgsi_to_nir`、`poly_nir_lower_tes` 与 panfrost v10 编译：panfrost 的编译器没有 TES 阶段，所以域先由 `poly_nir_lower_tes(tes, true)` 改成读缓冲的顶点程序（控制点、补丁常量与因子从 tess 参数缓冲取，顶点编号还是硬件给的），再按顶点程序进 panfrost（`ShaderTestHarness.c` 的 `compile_tes_panfrost`，与 asahi 的 `agx_compile_variant` 同一做法）。用例核三件事：翻出来的 TGSI 属性与输入声明、落成的 NIR（tess 信息、控制点数组、补丁变量、域坐标、输出存储），以及改写后从 tess 参数缓冲读的因子槽与 panfrost 二进制。token 流由用例手写（`ds_program_init` 一族），形状照 `fxc` 编出的 ds_5_0；fxc 的字节码另由语料那一档整条运行。

poly 的缓冲指针在驱动里由系统值给（`PAN_SYSVAL_POLY_TESS_PARAMS` 与 `_VERTEX_PARAMS` / `_GEOMETRY_PARAMS`，绘制前由细分派发链按这一笔的布局填），单测把它们换成常量地址，只为编过；因子落点核的是地址里的常量偏移，与地址取值无关。

| 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| `run_ds_shape_tests` | 域 1～3；划分方式 1～4（含 2 的幂）；输出拓扑 1～4（点、线、顺、逆）；只声明域（真实字节码的形状） | 四个 `TES_*` 属性的值与 [design.md](design.md) 的表一致；NIR 的 `tess._primitive_mode`、`spacing`、`point_mode`、`ccw` 与属性对应；域程序不发 `TCS_TESS_FACTOR_ROUND_TO_POW2`；只声明域时间隔是等值、绕向不发 |
| `run_ds_input_tests` | `vDomain` 与控制点一起用；补丁常量 `dcl_input vpc0`；第 31 个控制点（32 个控制点的补丁）；控制点下标来自寄存器（`v[r0.x + 0][0]`）；三种域 × 十二个因子输入的排列表 | TGSI 有一条 `TESSCOORD` 系统值声明、`RET` 为 0；NIR 有 `load_tess_coord`、控制点输入是数组、`POSITION` 输出存一次；补丁输入是补丁级变量且读一次；每个因子输入读到的 `TESSOUTER`/`TESSINNER` 分量与排列表一致，条数分别是 3/1、4/2、2/0 |
| `run_ds_poly_factor_tests` | 同一张因子输入表 × 三种域 × 四种划分，经 `poly_nir_lower_tes` 之后的读点与 panfrost 编译 | 每个输出寄存器读到的 tess 参数缓冲槽等于 [design.md](design.md) 表的那一行（`TESSOUTER[0..3]` → 槽 0～3，`TESSINNER[0..1]` → 槽 4、5）；十二个程序都编出非空二进制 |
| `run_ds_reject_tests` | 缺 `dcl_tess_domain`；域 0；划分方式与输出拓扑的 0 与 5～7；因子输入的系统值不是因子、掩码不是 `.x`、同一个寄存器声明两次；补丁常量没声明就读；控制点数与 `dcl_input_control_point_count` 不一致；`vDomain` 带下标；只属于外壳的项（阶段标记、输出控制点数、最大细分因子、`vOutputControlPointID`）；因子输入写在外壳里 | 每条回错且原因含 design.md 回错表里的子串，都不走断言；外壳里声明因子输入回错写 `only the domain stage reads factors` |
| `run_tess_signature_tests`（与外壳共用，见 [外壳着色器的阶段](../hull/testing.md)） | DDI 签名进翻译：不带系统值名字的控制点输入 `v[3][0]`，签名输入段给 `SV_Position` | 不带签名翻译域时回错（原因含 `domain shader (type 4)`）；带签名时输入落成 `POSITION`——域的输入签名就是外壳输出签名那一份接口 |
| `run_program_type_tests`（扩展项） | 两个 DWORD 的空域程序；ds_4_0 | 空域程序按缺 `dcl_tess_domain` 回错；ds_4_0 回错含 `5.0 only` |

- 属性与 `RET` 的条数从 TGSI 令牌数（`TGSI_TOKEN_TYPE_PROPERTY`、`TGSI_OPCODE_RET`）取；输入声明按文件名与语义数（`TGSI_FILE_INPUT`、`TGSI_FILE_SYSTEM_VALUE`）。
- 因子输入的 TGSI 分量从源寄存器看（`Src[0].Register.Index` 分清 `TESSOUTER`/`TESSINNER`，`SwizzleX` 是分量）。改写后的槽位另由 `run_ds_poly_factor_tests` 核：它把每个因子读到一个输出寄存器，再从 poly 改写后的地址常量偏移反推读的是哪一槽。
- `nir_validate_shader` 在每个域用例的 `tgsi_to_nir` 之后运行一次。

## 语料结果

第二批语料里 4 条 `ds_*`（三角、四边形、等值线三种域；输入控制点 3、4、32 个；读补丁常量、`SV_DomainLocation` 与按控制点编号的输入）。4 条都走完整链：翻译、`tgsi_to_nir`、`poly_nir_lower_tes` 与 panfrost 编译，各自编出非空二进制：

- 域语料记作普通通过，与其它阶段同一条判据（panfrost 二进制非空、链里没有 `CHECK` 失败）。
- 语料汇总行是 `corpus: 76 passed, 1 planned reject, 0 planned abort, 0 unexpected`（77 条）：4 条 `ds_*` 与 16 条 `hs_*` 都记作普通通过，逐项结果由上面的 `run_ds_chain` 单独核。
- 四条语料都只声明域（fxc 把划分方式与输出拓扑写在 hull 里），所以划分方式与输出拓扑的逐值换算由手写 token 流核（`run_ds_shape_tests`）。
- 语料的因子声明与排列表一致：`ds_tri` 的 `vpc0`/`vpc2`/`vpc3` 是三角的三个边因子与内部因子，`ds_quad` 的 `vpc1`/`vpc4`/`vpc5` 是四边形的 `V eq 0` 与两个内部因子，`ds_isoline` 的 `vpc0`/`vpc1` 是 density 与 detail。
- 唯一按计划回错的是 `reject_double`；带 DDI 签名的三条 `iface_*` 整链通过。

## 开发板测试

功能等级缺省报 11_1，运行时会送 SM5 字节码并把 `ds_5_0` 送进来；`RK_UMD_FL11=0` 时退到 10_1，那时收不到。本模块的路径在报 11_x 的进程里执行（板上核对是探针的 `-tess` 组，见[探针](../../validation/probe-tess-gs/README.md)）。4.x 路径不变的核对照旧：59 个开发板取的 dwm 着色器重放，`bin_hash` 与基线逐条相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-01 | —（未上板） | `d3d10umd_shader_sm5` 0 失败；语料 41 通过 + 20 到 NIR + 3 按计划回错 + 1 按计划中止；59 个 dwm 着色器 `bin_hash` 与基线相同 |
| 2026-11-02 | —（未上板） | `d3d10umd_shader_sm5` 0 失败；语料 61 通过 + 3 按计划回错 + 1 按计划中止；四条域语料与十二个"域 × 划分"用例都经 poly 编出 panfrost 二进制；59 个 dwm 着色器 `bin_hash` 与基线相同 |
| 2026-11-08 | 30.0.1108.649、30.0.1108.1025 | 开发板通过：开关打开时 `fl11probe -tess` ARM64、x64 都是 `RESULT pass=14 fail=0`；`fl11probe` 缺省组（`-cs -uav -sm5 -pipe -tess`）`pass=47 fail=0`，断言 0 |
