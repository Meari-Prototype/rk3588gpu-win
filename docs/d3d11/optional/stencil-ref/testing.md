# 测试

编译期核对、单测、着色器单测、`bin_hash` 与探针；最后写已知限制。

## 编译期核对

- `ShaderParse.c` 的 `static_assert` 把前端自定义的操作数类型 41 与 WDK 头的 40 接上：41 必须是 `D3D11_SB_OPERAND_TYPE_CYCLE_COUNTER` 的下一个值。WDK 头换了取值时编不过。
- 类型 129 的位值 `0x10` 在 `UmdPolicy_test` 里逐值核对；`Adapter.cpp` 用 `static_assert` 把 `CAPS_TYPE_SHADER` 与 `D3D11DDICAPS_SHADER` 同判。

## 单测

- mesa 单测（`mesa\build.ps1 -Arch x64 -Test`）：`Ok: 119  Fail: 0  Skipped: 1`，不比基线少。类型 129 的应答在 `UmdPolicy_test` 里按 `D3D11CapsAnswer` 的参数 `fl11_caps`（最终最高档不低于 11_0）真、假两种取值核对：为真时是 `0x32`（计算位 `0x2`、模板参考值位 `0x10`、附加格式的有类型读位 `0x20`），为假时是 0。
- 着色器单测（`d3d10umd_shader` 与 `d3d10umd_shader_sm5`）都是 OK。新增的用例：
  - 操作数类型 0～41 逐个当目的操作数解析，核类型、分量个数、下标维度与表示；42 与 255 回 `unknown operand type`。
  - 手写的 `ps_5_0` 同时声明 `o0` 与 `oStencilRef` 并各写一次：翻译成功，NIR 有 `FRAG_RESULT_STENCIL` 输出，panfrost 编译通过。
  - 写 `oStencilRef` 而没有 `dcl_output`：翻译回错，原因写"没有 `dcl_output oStencilRef`"，进程不中止。
  - `dcl_output oStencilRef` 带一维下标：翻译回错，原因写维度与"没有下标"。
- 语料里没有写 `SV_StencilRef` 的 `ps_5_0` 样本：`fxc` 的语料目录按模型与入口生成，这一项用手写 token 流，形状与 `fxc` 的输出相同（`dcl_output oStencilRef` 加一条 `mov`）；`mesa/tests/sm5corpus/` 与 `ShaderSM5_corpus.h` 不在本行文件范围，未扩语料。

## `bin_hash`

dwm 着色器重放（59 个 `.dxbc`）的 `bin_hash` 与基线逐行相同。dwm 的着色器不写模板参考值输出，翻译路径没有变化：操作数类型上限抬高只影响类型 41 的输入，声明与写入的分支只在 `oStencilRef` 出现时进入。

## 探针

本项由 `fl11probe -opt` 组的 `opt_sref` 一项验证：`ps_5_0` 写 `SV_StencilRef`，模板操作 `REPLACE`，再按模板测试画第二遍，逐像素比对。`PSSpecifiedStencilRefSupported` 为 0 时按 SKIP 记。探针的比对口径与 SKIP 规则见 [探针框架](../../validation/probe-fl/README.md)。全部离屏，不建窗口。

## 已知限制

- 能力位只在 11_x 一档报。10_1 设备上类型 129 全 0，应用侧 `PSSpecifiedStencilRefSupported` 为 0；这类设备上写 `SV_StencilRef` 的着色器本来就不合法，运行时不放行。
- 运行时的 `PSSpecifiedStencilRefSupported` 还要求接口不低于 2.0。接口档停在 11.1 时驱动照报这一位，运行时读不到，应用看到的字段仍为 0。
- 写入只接受 `mov`。`fxc` 只对模板参考值输出发 `mov`；其它指令写它时记一条未支持（`XXX` 行），仍然把结果写进 `.x`，实际输入不会走到这一支。
