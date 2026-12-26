---
id: D11-SM5-SUBR
title: 子程序
paths:
  - mesa:src/gallium/auxiliary/nir/tgsi_to_nir.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
---
# 子程序

在 `tgsi_to_nir` 里支持子程序与调用；SM4 的 `label`、`call`、`callc` 整链可用。

## 职责

- 负责：TGSI 的 `BGNSUB`、`ENDSUB`、`CAL` 与子程序里的 `RET` 落成 NIR。每个子程序体建一个 NIR 函数，调用处发 `nir_call`，解析完把函数内联掉。
- 负责：有子程序时让 D3D 的 `r#`、`o#`、`aL` 在子程序与主程序体之间是同一份。NIR 的寄存器（`decl_reg`）不能跨函数引用，所以改用着色器级变量。
- 负责：递归、未定义标号与坏标号的回错。原因写英文与标号。
- 不负责：D3D 的 `label`、`call`、`callc` 翻成 TGSI。前端早就有这一段（`Shader_add_label`、`Shader_add_call`，`ShaderTGSI.c`），本模块只让 NIR 一侧接住。
- 不负责：接口与 `fcall`，归[接口与动态链接](../interfaces/README.md)（`D11-SM5-IFACE`）。接口的选择分派在 TGSI 里也是 `CAL`，但它前面还有函数体、函数表与接口声明。
- 不负责：SM5 的函数体、函数表与接口声明在解析层的读入，归[解析与操作码表](../parse/README.md)（`D11-SM5-PARSE`）。

## 翻译链

D3D 的调用在前端就翻好了，`tgsi_to_nir` 只需要把三条 TGSI 指令接住。

| D3D | TGSI（前端） | NIR（本模块） |
|---|---|---|
| `label l` | `BGNSUB`。`CAL` 的 Label 是这条 `BGNSUB` 的指令号 | 建一个 NIR 函数，子程序体里的指令发进它 |
| `call l` | `CAL` | `nir_call` |
| `callc l, r0.x` | 判零比较加 `UIF`，里面一条 `CAL`，再 `ENDIF` | 条件块里的 `nir_call` |
| 子程序里的 `ret` | `RET` | `nir_jump_return`；主程序体的 `RET` 照旧先补一遍输出存 |
| 子程序结束 | `ENDSUB` | 切回主程序体的构建器 |

1. 解析前先扫一遍 TGSI：记下每个 `BGNSUB` 的指令号与每条 `CAL` 的目标标号，给每个子程序建 NIR 函数与 impl。标号不存在的调用与调用图里的环在这里回错。
2. 解析时 `BGNSUB` 把构建器切到子程序的函数，`ENDSUB` 切回主程序体；子程序排在主程序体之后，所以主程序体的构建器只保存一次。
3. 解析完依次跑 `nir_lower_returns`、`nir_inline_functions`、`nir_remove_non_entrypoints`。内联要求函数里没有 return，所以先把 return 降成结构化跳转。内联后只剩入口函数、没有 call，NIR 过 `nir_validate_shader`。
4. `CAL` 的 Label 是目标 `BGNSUB` 的指令号，与 `tgsi_exec` 的语义相同 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_exec.c:5182-5190]`。

## 共用寄存器

D3D 的子程序与主程序体共用同一份寄存器：`r#`、`o#` 与 `aL` 在调用前后是连续的。NIR 的寄存器属于某个函数，子程序函数里引用主程序体声明的寄存器会破坏 SSA 的作用域。

所以有子程序时这三类寄存器改用 `nir_var_shader_temp` 变量，长度 1 的 vec4 数组，沿用原来的数组偏移路径。内联之后由 `nir_lower_global_vars_to_local` 与 `nir_lower_vars_to_ssa` 落回一个函数，之后的处理与没有子程序时同形。

没有子程序的着色器（SM4 与 SM5 的现存路径）不走这条改动：`has_subs` 为假，寄存器仍是 `decl_reg`，59 个 dwm 着色器的后端二进制不变。

有三处状态要按函数分开或就地复制：

- switch 里的 `CONT` 记号（`ttn_cont_flag()`）是寄存器，子程序体用自己的一个。
- 立即数在入口函数里只定义一次，子程序体里按同样的值就地造常量。

外壳着色器的控制点输出在有子程序时直接写进输出变量：输出寄存器在子程序模式下是长度 1 的变量，放不下"按控制点分的第二层下标"，而输出变量本来就是每个控制点一份的数组。

## 回错

原因都用英文，一条着色器只留第一条。

| 情形 | 原因（示例） |
|---|---|
| 调用图有环（直接或互相递归） | `recursive CAL to subroutine label 3: D3D does not allow recursion` |
| `CAL` 的目标没有 `BGNSUB` | `CAL to label 0, which has no BGNSUB (undefined label)` |
| `CAL` 没有标号记号 | `CAL without a label` |
| 子程序里又开一个子程序 | `BGNSUB inside a subroutine` |
| 没有 `BGNSUB` 的 `ENDSUB` | `ENDSUB without BGNSUB` |

- D3D 不允许递归，只把调用嵌套限到 32（`D3D10_COMMONSHADER_SUBROUTINE_NESTING_LIMIT`）`[SDK: um/d3d10umddi.h:8129]`。合法的着色器到不了这个上限，所以不单独查深度。
- 未定义的标号在字节码这一侧到不了这里：前端把 `CAL` 的标号对到 `BGNSUB` 时，找不到目标就写原因丢整条着色器，不断言。这一条只在直接构造 TGSI 的输入上出现，单测按这条做。接口的 `fcall` 目标没有 `label` 时由 `Shader_tgsi_iface_end` 回错。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/mesa-26.0.8/src/gallium/auxiliary/nir/tgsi_to_nir.c` | 标号与调用的预扫描（`ttn_scan_subroutines`）、查环（`ttn_subs_recursive`）、进出的构建器切换、`CAL` 的 `nir_call`、寄存器变量的声明与读写、内联 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c` | 本模块的用例：手写的 `label`、`call`、`callc`（两种条件）与嵌套调用字节码，子程序里写 `r#` 与 `o#`，递归，未定义标号 |
| `mesa/src/mesa-26.0.8/src/gallium/frontends/d3d10umd/ShaderTGSI.c` | `label`、`call`、`callc` 的 TGSI 生成，末尾把 `CAL` 的 Label 修补到 `BGNSUB` 的指令号（已有） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器翻译](../../../d3d-umd/shader-translation/README.md)（`D3D-SHD`）
被依赖：[计算着色器](../../compute/README.md)（`D11-CS`）、[曲面细分](../../tessellation/README.md)（`D11-TESS`）、[可读写资源](../../uav/README.md)（`D11-UAV`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：预扫描、构建器切换、共用寄存器与内联的流程、约束与设计选择。
- [testing.md](testing.md)：用例、判据、手写输入的来历与开发板测试。
