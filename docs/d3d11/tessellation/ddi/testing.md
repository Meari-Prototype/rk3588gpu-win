# 外壳与域着色器接口的测试

本文件写建入口、绑定槽号与补丁拓扑判定的单元测试与验证记录。判定逻辑在 `TessShaderPolicy.h`（纯逻辑，不依赖 WDK / D3D / gallium 头），单测直接 `#include` 它。

## 单元测试

先编 `-Dbuild-tests=true` 的 x64 档，再运行（测试登记在 `src/panfrost/lib/kmod/meson.build`，套件 `panfrost`）：

```
mesa\build\d11-tess-x64\src\panfrost\lib\kmod\d3d10umd_tess_shader_test.exe
```

| 用例组 | 覆盖什么 | 判据 |
|---|---|---|
| 三段签名的条数 | 0、1、32 逐段放行（含三段同时给同一值）；33 与 0xFFFFFFFF 逐段拒绝并写取值与上限；两段以上越界时报排在前面的段（输入、输出、补丁常量的次序） | 32 是 D3D 每段寄存器上限的边界值；0xFFFFFFFF 是全 1 的坏值 |
| 私有区大小 | 0 条条目时恰是着色器对象本身；条目区按条数乘条目字节数（与段的次序无关）；32×3 条是 D3D 允许的最大值；32 位 `size_t`（x86 档）不回绕——三个 0xFFFFFFFF 的条数折回 `size_t` 上限 | 大小与 `CalcPrivateTessellationShaderSize` 的公式一致（对象 + 条数 × 条目字节数） |
| 程序类型 | 外壳建入口收 3（hs）、域建入口收 4（ds）；0（像素）、1（顶点）、2（几何）、5（计算）、0xFFF0（`D3D11_SB_RESERVED0` 保留值）与表外值 0x1234 逐值拒绝，两方向（外壳与域互换）都拒 | 拒绝时带的取值是收到的值本身，创建入口的日志直接写它 |
| 程序类型的取值回写 | 判定不合时 `type` 字段等于收到的程序类型 | 同上 |
| 绑定的槽号范围 | 四个上限（资源视图 128、采样器 16、API 常量缓冲 14，SDK 头 d3d11.h 的 `COMMONSHADER_*_SLOT_COUNT`；流输出目标 4，同头的 `D3D11_SO_BUFFER_SLOT_COUNT`）逐上限核：0 个、从槽 0 给 1 个与末槽恰好 1 个放行；一次给满放行；部分越界截到剩余槽位（上限 − 起槽）；起槽越界与上限之外的坏大个数（0xFFFFFFFF）一个不绑且不回绕 | 放行的个数是落在上限内的部分；`CheckSlotRange` 先判起槽再相减，起槽越界时不发生无符号减法回绕 |
| 流输出目标的个数 | 上限 4 上的九个形态逐值核 `CheckSlotRange`：满槽 4 个、末槽 1 个、末槽给 2 个（截到 1 个）、槽 0 给 5 个（截到 4 个）、起槽 4 给 1 个与给 0 个（都不绑）、0 个、起槽全 1 与个数全 1 的坏值（不回绕）；`CheckSoTargets` 的两步逐值核七组（4+0、2+2、4+1 截成 4+0、5+0 截成 4+0、0+4、3+3 截成 3+1、全 1 的个数截成 4+0） | `SoSetTargets` 与单测共用 `CheckSoTargets`：先绑 `SOTargets` 个，再按剩下的槽位清紧跟其后的 `ClearTargets` 个，`so_targets` 表之外不写 |
| 补丁拓扑的换算 | 33～64 逐值落 1～32（`PatchVerticesFromTopology`）；0（UNDEFINED）、1～13（普通图元）、14～32（SDK 头的拓扑枚举里没有具名取值的段）、65 与 0xFFFFFFFF 落 0 | 拓扑值是运行时调 `IaSetPrimitiveTopology` 时给的 `[SDK: um/d3d10umddi.h:1149-1196]`；段外取值已随 `-tess` 在开发板覆盖，每个取值都输入一遍 |
| 绘制前的补丁检查 | 补丁拓扑 + 两个阶段都绑着 + 外壳声明的输入控制点数与拓扑相等 → 放行（1 个与 32 个控制点两端）；缺外壳、缺域、拓扑不是补丁段（0～32 逐值与 65、0xFFFFFFFF）、声明值 0～33 逐值与拓扑不等 → 各拒绝；非补丁段且没绑或只绑一个阶段 → 放行；结论带的取值（拓扑值、每补丁控制点数、两个句柄、两个阶段声明的控制点数）回写一致，域的声明值不进判定 | 声明的输入控制点数取自字节码的 `dcl_input_control_point_count`，D3D 的范围是 1～32 `[SDK: um/d3d11.h:752]`；0 是"没有这条声明"，33 是上限外的坏值，判定照样拒绝而不夹值 |

单元测试覆盖判定层。创建入口的整链（翻译、`create_tcs_state` / `create_tes_state`、失败出口）需要 pipe 上下文，在本机由着色器翻译链的单测与开发板覆盖：外壳与域的翻译链见[外壳着色器](../../sm5/hull/design.md)与[域着色器](../../sm5/domain/design.md)的整链一节。签名进翻译的部分（创建入口把 `pSignatures` 传给带签名的翻译入口、翻译层按输入输出两段配对语义与分量、补丁常量段建映射表、不带签名时回错）由 `d3d10umd_shader_sm5` 的 `run_tess_signature_tests` 核，用例表见[外壳着色器的阶段 › 测试](../../sm5/hull/testing.md)。

绑着色器时接采样数常量缓冲（`Shader.cpp` 的 `RasterCbForShader`）不进单测：它要 pipe 上下文与翻译元数据 `uses_raster_cb`，判据是"这条调用在 `bind_tcs_state` / `bind_tes_state` 之后、屏没有这一阶段时不调"，以代码核对与三档增量编译验收；采样数本身的行为在开发板上由读 `sampleinfo` 的着色器覆盖。

因子寄存器与补丁常量共用一个输出寄存器（[设计](design.md#D11-TESS-DDI-SHAREDREG%20因子寄存器与补丁常量共用)）也在 `d3d10umd_shader_sm5`，函数 `run_hs_shared_output_tests`。三份输入与判据：

| 输入 | 判据 |
|---|---|
| 探针 `tess_primid` 的外壳（fxc 编出的 65 个字，`dcl_output_siv o0.x` 之后是 `dcl_output o0.y` 与 `dcl_indexrange o0.x 3`） | 翻译通过；TGSI 三个输出声明（`TESSOUTER`、`TESSINNER`、`PATCH0`）；NIR 的 `TESS_LEVEL_OUTER` 至少三条写、`PATCH0` 恰一条写；整链过 poly 与 panfrost v10 编出非空二进制 |
| 补丁常量声明到因子占的 `.x`（手写 token 流） | 仍拒，原因含 `in the same component` |
| 一笔写同时盖住 `.x` 与补丁常量的分量（手写 token 流） | 仍拒，原因含 `covers both the tessellation factor` |

第一条在改回"同一输出既是因子又是补丁常量就拒"时失败（`hs_shared_output: translation failed …`），第二条与第三条在同一改动下换成前一条的原因行——这三条一起把共用寄存器这条路钉住。

## 开发板测试

功能等级缺省报 10_1，运行时在 10_1 下不调这些入口。上板判据（探针 `-tess` 组）在 `RK_UMD_FL11=1` 的进程里执行，见[探针](../../validation/probe-tess-gs/README.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | 包 30.0.1106.1134 | `tess_primid` 的 `0x8007000e` 来自本模块：外壳把 `o0.x` 声明成细分因子、`o0.y` 声明成补丁常量，翻译按"同一输出既是因子又是补丁常量"整条拒掉，`CreateHullShader` 于是报 `E_OUTOFMEMORY`。改后这种声明翻得过，`d3d10umd_shader_sm5` 的 `run_hs_shared_output_tests` 通过 |
