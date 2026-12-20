# 设计

模板参考值输出的字节码形状、翻译落点、能力位的判据与出错时的处理。

## 字节码里的形状

`SV_StencilRef` 在像素着色器的字节码里是一个独立的输出寄存器 `oStencilRef`，操作数类型 41。它没有寄存器号（下标维度 0），只有 1 个分量，与 `oDepth`、`oDepthGE`、`oDepthLE` 同形。典型的 `ps_5_0` 片段：

```
dcl_output o0.xyzw
dcl_output oStencilRef
...
mov oStencilRef, r0.x
mov o0.xyzw, r0.xxxx
```

- D3D11 版令牌头 `um/d3d11TokenizedProgramFormat.hpp` 的操作数类型枚举到 40（`D3D11_SB_OPERAND_TYPE_CYCLE_COUNTER`）为止，41 只在 D3D12 版令牌头里定义：`D3D11_SB_OPERAND_TYPE_OUTPUT_STENCIL_REF = 41` `[SDK: um/d3d12TokenizedProgramFormat.hpp:959]`。
- 前端因此自定义常量 `DX11_SB_OPERAND_TYPE_OUTPUT_STENCIL_REF`，并用 `static_assert` 与 WDK 头的 40 接上（41 必须是 40 的下一个值）。解析层只把操作数类型的上限从 40 抬到 41，其余校验不变。

## 翻译

- 声明：`dcl_output oStencilRef` 落成 `ureg_DECL_output_masked(ureg, TGSI_SEMANTIC_STENCIL, 0, TGSI_WRITEMASK_X, 0, 1)`，即一个只写 `.x` 的标量输出。重复声明忽略。
- 写入：模板参考值输出没有寄存器号，无法像颜色输出那样按 `o#` 的下标查表。声明处把 TGSI 输出寄存器留在翻译函数的局部变量里（与 `if_labels` 一样是本次翻译的状态），写入处按它取目的操作数，并把写掩码与源分量都收到 `.x`。写入只接受 `mov`；其它指令写它时记一条未支持（`XXX` 行），仍然把结果写进 `.x`；`fxc` 只对模板参考值输出发 `mov`，实际输入不会走到这一支。
- 结果：`tgsi_to_nir` 把 `TGSI_SEMANTIC_STENCIL` 映成 `FRAG_RESULT_STENCIL`，类型是 `int`。panfrost 的 `bifrost_compile` 认这个结果，帧缓冲描述符的 `Stencil from shader` 位随之置位，模板测试用着色器写的参考值。后端不需要改。
- 与深度的关系：`oDepth` 与 `oStencilRef` 可以同时声明，落成两个不同的 TGSI 输出（`POSITION.z` 与 STENCIL），互不影响。

## 出错时的处理

| 情形 | 结果 |
|---|---|
| 声明带下标（维度不为 0） | 回错写维度与"`oStencilRef` 没有下标"，整条着色器作废 |
| 在非像素阶段声明（顶点、几何、域、计算） | 回错写着色器阶段类型与"`oStencilRef` 是像素着色器输出"，整条着色器作废 |
| 在外壳阶段声明 | 走外壳的输出声明分支，回错 `hull shader output declaration with operand type 41 is not translated yet`，整条着色器作废 |
| 写 `oStencilRef` 而没有对应的 `dcl_output` | 回错写"没有 `dcl_output oStencilRef`"，整条着色器作废 |
| 用 `mov` 以外的指令写 | 记一条未支持（`XXX` 行），仍然把结果写进 `.x` |

- 回错走着色器翻译已有的失败机制：第一条原因写日志并随 `Create*Shader` 返回失败，不中止进程。行样见 [接口](reference.md)。
- 建着色器的入口只报 `E_OUTOFMEMORY`，与其它翻译失败相同。

## 能力位

- 类型 129（`D3D11DDICAPS_SHADER`）的 `SPECIFIED_STENCIL_REF` 位是 `0x10` `[SDK: um/d3d10umddi.h:7287]`。
- 运行时的 `PSSpecifiedStencilRefSupported` 由等级不低于 11_1、接口序号不小于 7（接口 2.0 起）、类型 129 的这一位三者共同决定；判据见 [WDDM 2.x 接口表 › 运行时判据](../ddi-2-x/design.md) 的 `PSSpecifiedStencilRefSupported` 一行。
- 本驱动在报告的最高档不低于 11_0 时（缺省）把这一位与计算位一起报出，只到 10_x 时类型 129 为 0。运行时在接口 2.0 起读这一位，缺省接口 2.6；接口 2.0 之前报与不报都不影响应用看到的字段。
- 只有像素着色器能写模板参考值；这一位与功能等级绑定，不随接口档单独变化。
