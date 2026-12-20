# 接口

操作数类型、TGSI 落点、能力位与日志行。

## 操作数类型

| 项 | 值 | 依据 |
|---|---|---|
| 类型号 | 41 | `D3D11_SB_OPERAND_TYPE_OUTPUT_STENCIL_REF`，只在 D3D12 版令牌头里定义 `[SDK: um/d3d12TokenizedProgramFormat.hpp:959]` |
| 前端常量 | `DX11_SB_OPERAND_TYPE_OUTPUT_STENCIL_REF` | `ShaderParse.h`，`static_assert` 与 WDK 头的 40 接上 |
| 下标 | 0 维 | 与 `oDepth` 相同 |
| 分量 | 1 个 | 标量，只写 `.x` |
| 出现位置 | `dcl_output` 与 `mov` 的目的操作数 | 其它位置由翻译回错 |

- 解析层接受 0～41 的操作数类型；42 及以上回 `unknown operand type`，行里写操作码名、阶段与类型号。
- 作为源操作数读 `oStencilRef` 不合法，翻译回"未支持的目的操作数类型"一类原因并作废整条着色器。

## TGSI 落点

| D3D | TGSI | NIR |
|---|---|---|
| `dcl_output oStencilRef` | `DCL OUT[<n>], STENCIL`，写掩码 `.x` | `FRAG_RESULT_STENCIL`（`int`） |
| `mov oStencilRef, r0.x` | `MOV OUT[<n>].x, r0.xxxx` | 输出变量上的 `store_deref` |

- 颜色输出与深度输出仍按原来的映射，模板参考值输出不占它们的槽。
- 后端已有的支持：`pan_screen.c` 报 `shader_stencil_export`，`pan_cmdstream.c` 的帧缓冲描述符有 `Stencil from shader`，`v10.xml` 有对应的硬件位，`bifrost_compile.c` 认 `FRAG_RESULT_STENCIL`。

## 能力位

| 类型 | 位 | 名称 | 本驱动的值 |
|---|---|---|---|
| 129 | `0x10` | `SPECIFIED_STENCIL_REF` | 最高档不低于 11_0 时置位（缺省），只到 10_x 时 0 |
| 129 | `0x2` | 计算位（`CAPS_SHADER_COMPUTE_4X`） | 同上，与 `0x10` 一起报 |

- 应答在 `UmdPolicy.h` 的 `D3D11CapsAnswer`，常量是 `CAPS_SHADER_SPECIFIED_STENCIL_REF`。
- 缺省时类型 129 的字是 `0x32`（另含附加格式的有类型读位 `0x20`，见[有类型 UAV 读的附加格式](../typed-uav-load/README.md)）；应用侧看到的 `PSSpecifiedStencilRefSupported` 还要接口与等级同时满足，判据见 [设计](design.md) 的"能力位"。

## 日志

能力应答（缺省档、运行时询问类型 129 时）：

```
GetCaps: Type=129 DataSize=4
GetCaps: D3D11.1 caps type=129 words=1 w0=0x32 w1=0x0
```

着色器翻译失败（三条回错各一行，格式是 `<函数>:<行号> XXX <原因>`，行里写对象与取值）：

```
tgsi_translate:<行号> XXX stencil reference output declared with index dimension 1: oStencilRef takes no index
tgsi_translate:<行号> XXX stencil reference output declared in shader type 1: oStencilRef is a pixel shader output
tgsi_translate:<行号> XXX stencil reference output written without dcl_output oStencilRef
```

| 行 | 什么时候出现 |
|---|---|
| `stencil reference output declared with index dimension <n>` | `dcl_output oStencilRef` 带下标 |
| `stencil reference output declared in shader type <n>` | 顶点、几何、域、计算阶段声明它 |
| `hull shader output declaration with operand type 41 is not translated yet` | 外壳阶段声明它（输出声明走外壳分支） |
| `stencil reference output written without dcl_output oStencilRef` | 写了没有声明的输出 |
| 未支持指令写它 | 记一条未支持（`XXX` 行），仍然把结果写进 `.x`；`fxc` 只对模板参考值输出发 `mov`，实际输入不会走到这一支 |

- 翻译失败的行只写第一条原因，整条着色器随 `Create*Shader` 返回失败。
