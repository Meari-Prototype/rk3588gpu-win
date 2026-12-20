# 子程序的测试

本文件写子程序的单元测试、手写输入的来历、语料结果与开发板测试。用例在 `d3d10umd_shader_sm5` 里，共用基座见[测试基座与语料](../test-corpus/README.md)（`D11-SM5-CORP`）。

## 单元测试

先按测试基座编 `-Dbuild-tests=true` 且含 panfrost 的 x64 档，再运行：

```
mesa\build\d11-sm5.t8-x64t\src\gallium\frontends\d3d10umd\d3d10umd_shader_sm5.exe
```

用例组是 `run_subroutine_tests()` 与 `run_subroutine_undefined_label_test()`。整链是 `run_sub_chain()`：字节码 → `Shader_tgsi_translate` → 数一遍 TGSI 的 `CAL`、`BGNSUB`、`ENDSUB`、`RET` → `tgsi_to_nir` → `nir_validate_shader` → 数 NIR 里剩下的 call 与函数 → 取输出的折叠值 → `compile_panfrost()`（含 panfrost 的 I/O 改写与 v10 编译）。

| 用例 | 输入 | 判据 |
|---|---|---|
| `sub_call` | 手写 vs_4_0：主程序体 `call l0`、把 `r0` 搬到 `o0`；`label l0` 里把 `r0` 写成 (1,2,3,4) | TGSI 1 条 `CAL`、1 条 `BGNSUB`、1 条 `ENDSUB`、2 条 `RET`；NIR 剩 0 条 call、1 个函数；`o0` 折叠成 (1,2,3,4)；panfrost 编过 |
| `sub_call_nested` | `l0` 先写 `r1` 再 `call l1`；`l1` 改写 `r1`；回到 `l0` 后把 `r1` 搬到 `r0` | TGSI 2 条 `CAL`、2 条 `BGNSUB`；NIR 0 条 call、1 个函数；`o0` 是 `l1` 写的 (9,10,11,12)，证明嵌套次序 |
| `sub_callc_zero` | `r1 = 0`，`callc l0, r1.x` 测等于 0 | 调用发生，`o0` = (10,20,30,40)；panfrost 编过 |
| `sub_callc_nonzero` | `r1 = 0`，`callc l0, r1.x` 测不等于 0 | 不调用，`o0` 保持 (1,2,3,4)；panfrost 编过 |
| `sub_output_write` | 主程序体只写 `r0` 再 `call l0`；子程序里写 `o0` | `o0` = (1,2,3,4)：输出寄存器在子程序里写、在主程序体的收尾输出存里读得到 |
| `sub_call_ps` | 手写 ps_4_0：主程序体先写 `r0`，`call l0` 之后把 `r0` 搬到颜色输出 `o0`；子程序改写 `r0` | `o0` = (0.25,0.5,0.75,1)；像素的颜色输出走一遍同样的路径，panfrost 编过 |
| `sub_recursive` | `l0` 调 `l1`、`l1` 调 `l0` | `tgsi_to_nir` 回 NULL，原因含 `recursive` 与标号；不中止 |
| `sub_undefined_label` | 直接建 TGSI：一条 `CAL` 的 Label 是 0，流里没有 `BGNSUB` | `tgsi_to_nir` 回 NULL，原因含 `undefined label` 与 `label 0`；用例把原因打进日志 |

- 判"调用处内联后 NIR 通过校验"靠 `run_sub_chain()` 里的 `nir_validate_shader()`：校验失败会中止进程，所以用例跑到后面本身就是结论；另核 NIR 里剩 0 条 call、1 个函数。
- 输出值在 `compile_panfrost()` 之前取：它会改 NIR（把输出 deref 落成 `store_output`）。

## 手写输入的来历

本机的 fxc（10.0.26100.0）不支持 `[call]`，编带 `[call]` 的 HLSL 只报 `warning X3554`，编出来的字节码里没有 `call`、`callc`。语料里的 `call_*` 因此只是内联等价流，不能当子程序用例。`label`、`call`、`callc` 由用例手写 D3D token 流覆盖，跑的还是运行时真会送进驱动的编码。

未定义的标号在字节码这一侧到不了 `tgsi_to_nir`：前端的标号修补循环找不到目标时写原因丢整条着色器（`call to label N, which has no label in the shader`），不断言。所以 `sub_undefined_label` 直接建 TGSI 令牌（`ureg_CAL()` 的 Label 不修补，停在 0）。

## 语料结果

语料里没有子程序用例：`call_*` 四条是内联等价流，按普通顶点、像素着色器整链通过，结果记在[测试基座与语料的测试](../test-corpus/testing.md)。本模块不改语料结果：当前实测 `corpus: 76 passed, 1 planned reject, 0 planned abort, 0 unexpected`（77 条），其中外壳与域的二十条经 poly 整链通过，`iface_*` 三条也整链通过。

## 开发板测试

功能等级缺省报 11_1，运行时会送 SM5 字节码，子程序在报 11_x 的进程里执行；`RK_UMD_FL11=0` 时退到 10_1，那时收不到。上板另核 SM4 的现存路径不变：59 个开发板取的 dwm 着色器（SM4，都不带子程序）重放，`bin_hash` 与基线逐条相同。

SM4 的 `call`、`callc` 原来在 `tgsi_to_nir` 里回错，整条着色器建不起来；现在能建。真遇到这样画的程序，行为会从"着色器失败、画面缺一块"变成正常绘制，这是一处可见的变化。
