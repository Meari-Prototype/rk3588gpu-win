# 子程序的设计

本文件写 `tgsi_to_nir` 接住子程序的流程、共用寄存器的做法、约束与设计选择。

## 概述

TGSI 的子程序是三条指令：`BGNSUB` 开一个子程序体，`ENDSUB` 收掉它，`CAL` 调用它。`CAL` 的 Label 是目标 `BGNSUB` 的指令号，与 `tgsi_exec` 一致 `[参考: mesa/src/mesa-26.0.8/src/gallium/auxiliary/tgsi/tgsi_exec.c:5182-5190]`。前端已经把 D3D 的 `label`、`call` 翻成这三条，`callc` 是判零比较加 `UIF`，里面一条 `CAL`。

NIR 没有"跳到某条指令"，只有结构化控制流与函数调用。做法与 GLSL 前端相同：每个子程序体一个 NIR 函数，调用处发 `nir_call`，解析完整体内联，最后只剩一个入口函数。

| 步骤 | 做什么 | 位置 |
|---|---|---|
| 1. 预扫描 | 记标号（`BGNSUB` 的指令号）与调用目标；建函数；查未定义标号与环 | `ttn_scan_subroutines()`、`ttn_subs_recursive()` |
| 2. 解析 | `BGNSUB` 切构建器进子程序，`ENDSUB` 切回；`CAL` 发 `nir_call` | `ttn_enter_subroutine()`、`ttn_leave_subroutine()`、`ttn_emit_instruction()` 的 `CAL` 分支 |
| 3. 内联 | `nir_lower_returns`、`nir_inline_functions`、`nir_remove_non_entrypoints` | `ttn_compile_init()` |
| 4. 收尾 | 与没有子程序时同一条路：输出存、校验、`ttn_finalize_nir()` | `ttn_compile_init()`、`ttn_finalize_nir()` |

## 为什么先预扫描一遍

`CAL` 的目标可以指向后面才出现的 `BGNSUB`：前端总是把子程序体排在主程序体之后。解析到 `CAL` 时目标函数必须已经存在，因此先按指令顺序扫描一遍，给每个 `BGNSUB` 建好 `nir_function` 与 impl，再把调用目标解析成子程序下标。第二遍解析读取同一条 token 流，`BGNSUB` 按出现顺序取预扫描建好的函数，两边的顺序天然对齐。

预扫描同时做两件检查：

- 每条 `CAL` 的目标标号都要有一个 `BGNSUB`，否则回错写标号。
- 按调用图查环。递归在 D3D 里非法，内联会无限展开，因此先拦截。查环用显式栈的三色遍历（未访问、在栈上、查完），指向"在栈上"的节点就是环；不用按子程序个数递归，避免深调用链吃栈。

## 构建器切换

`ttn_compile` 只有一个构建器 `c->build`，所有辅助函数都用它。进子程序时保存主程序体的构建器、换到子程序的 impl，`ENDSUB` 再换回来。子程序都在主程序体之后，主程序体的构建器只需保存一次。

子程序体的函数 impl 由 `nir_function_impl_create()` 建好，构建器的位置放在函数体的末尾（`nir_after_cf_list()`）。子程序里的 `RET` 原本会触发"先补输出存"，现在按"不在子程序里"判断：子程序的 `RET` 是返回调用者，不是着色器退出。

## 共用寄存器

D3D 的子程序与主程序体共用 `r#`、`o#` 与 `aL`。NIR 的寄存器是函数级的：`decl_reg` 的声明在某个函数的第一个块里，另一个函数里的 `load_reg`、`store_reg` 引用它就是跨函数引用，`nir_repair_ssa` 与校验都会断言。

因此有子程序时这三类寄存器改用 `nir_var_shader_temp` 变量：

- 临时寄存器：每个槽一个长度 1 的 vec4 数组，`var` 与 `offset` 填进原来的 `ttn_reg_info`。
- 输出寄存器：同上。外壳着色器的控制点输出例外，写出时直接按下标写进输出变量（见下）。
- `aL`：一个长度 1 的 vec4 数组，记在 `c->addr_var`。

变量的读写沿用现有的数组偏移路径（`ttn_array_deref()`），间接下标也照旧。内联时 NIR 的 `nir_inline_function_impl()` 会把子程序里的局部变量搬进调用者，着色器级变量不搬——这正是共用要的效果。之后 `nir_lower_global_vars_to_local` 把它们变成入口函数的局部变量，`nir_lower_vars_to_ssa` 再落成 SSA。

没有子程序时不采用这条路径：`has_subs` 为假，寄存器仍是 `decl_reg`，SM4 与 SM5 的现存翻译结果逐字节不变。

三处跟着改：

- switch 里的 `CONT` 记号（`ttn_cont_flag()`）是 `decl_reg` 的 SSA 值，进子程序时清空、出子程序时恢复，让每个函数有自己的一个。
- 立即数在入口函数里定义一次；子程序体里直接读那个 SSA 值会跨函数引用，因此在子程序里按同样的值就地创建常量。
- 外壳着色器的控制点输出：输出寄存器在子程序模式下是长度 1 的变量，放不下"控制点下标"这一层；输出变量本来就是每个控制点一份的数组，因此在子程序模式下直接按下标写进输出变量，并记进 `direct_outputs`，收尾不再从寄存器覆盖。

## 内联与收尾

1. `nir_lower_returns(s)`：把各函数的 return 降成结构化跳转。`nir_inline_functions()` 要求被内联的函数里没有 return 指令。`ttn_finalize_nir()` 里还会再执行一遍，那一遍成为空操作。
2. `nir_inline_functions(s)`：先把被调函数的调用内联掉，再把自己插进调用处，嵌套调用因此按层展开。
3. `nir_remove_non_entrypoints(s)`：删掉子程序函数，只剩入口函数。这之后的所有 pass（输出存、校验、`ttn_finalize_nir()`）与没有子程序时完全一样。

只有 `num_subs` 非零时才执行这三步，没有子程序的着色器连一次额外的 pass 都没有。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每个子程序一个 NIR 函数，调用处 `nir_call`，最后内联 | NIR 没有指令级跳转；函数加内联是 GLSL 前端的标准做法，`nir_inline_functions` 现成 | 把子程序体原地展开到调用处、按标号复制语句 | `nir.h` 的 `nir_inline_functions` 注释写明了要求（先降 return） |
| 寄存器改用着色器级变量 | 变量可以跨函数被引用，内联后自然合并；沿用已有数组偏移路径 | 给每个函数各建一份寄存器再用参数传递；把子程序体折叠成一个 switch 循环 | NIR 的 `decl_reg` 是函数级对象，跨函数引用会破坏 SSA 作用域 |
| 预扫描建函数与查环 | `CAL` 可以先于 `BGNSUB`；递归必须在建 NIR 之前拦住 | 解析到 `CAL` 时才建函数 | 前端的 token 顺序固定：子程序体在主程序体之后 |
| 递归与未定义标号回错，不断言 | 坏字节码不能中止进程；原因带标号便于定位 | 断言 | `tgsi_to_nir` 已有的失败原因机制（`ttn_failf()`） |
| 只有 `num_subs` 非零才走内联三步 | 保住 SM4 与 SM5 现存路径的翻译结果 | 所有着色器都执行 `nir_lower_returns` 与内联 | SM4 的 `bin_hash` 是硬判据 |

## 约束

- 调用嵌套深度的上限是 32（`D3D10_COMMONSHADER_SUBROUTINE_NESTING_LIMIT`）`[SDK: um/d3d10umddi.h:8129]`。内联按层展开，合法着色器的层数到不了这个上限，因此不单独查深度；坏输入交给内联自己。
- 子程序里的输出写：写 `o#` 与写 `r#` 一样落进共用变量；主程序体的 `RET` 之前与着色器末尾的输出存看到的是同一份。
- 未定义的标号不会从字节码走到这里：前端修补 `CAL` 的 Label 时，找不到目标的 `CAL` 写原因丢整条着色器（不断言）。因此这条回错只用直接构造的 TGSI 测。
- 前端的标号与调用登记表按 SDK `d3d11.h` 的 `D3D11_SHADER_MAX_INTERFACE_CALL_SITES` 各取 4,096 条；接口的 `fcall` 会为每张函数表各发一条 `CAL`，因此接口着色器的调用条数可能是一次 `fcall` 的几倍。表满时写原因丢整条着色器。接口的 `CAL` 目标没有 `label` 时由 `Shader_tgsi_iface_end` 回错，SM4 的 `CAL` 找不到目标时由标号修补循环写原因。预扫描与查环的数组按实际个数分配，不受这两个上限约束。
