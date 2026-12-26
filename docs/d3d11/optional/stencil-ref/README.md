---
id: D11-OPT-SREF
title: 着色器写模板参考值
paths:
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.h
  - mesa:src/gallium/frontends/d3d10umd/ShaderParse.c
  - mesa:src/gallium/frontends/d3d10umd/ShaderTGSI.c
  - mesa:src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp
---
# 着色器写模板参考值

翻译像素着色器的模板参考值输出（`SV_StencilRef`），并报告对应的能力位。

## 职责

- 负责：解析 D3D 字节码里的模板参考值输出。它是操作数类型 41（`oStencilRef`），与颜色输出、深度输出并列，没有寄存器号。
- 负责：把它翻译成 TGSI 的 `TGSI_SEMANTIC_STENCIL` 输出。`tgsi_to_nir` 落成 `FRAG_RESULT_STENCIL`，panfrost 的编译器认这个结果。
- 负责：能力类型 129（`D3D11DDICAPS_SHADER`）的 `SPECIFIED_STENCIL_REF` 位（`0x10`），只在 11_x 一档回答。运行时据此填 `PSSpecifiedStencilRefSupported`。
- 不负责：模板测试与模板操作本身（输出合并阶段的状态），归 [管线状态](../../../d3d-umd/pipeline/state/README.md)。
- 依赖：`D3D-SHD`（着色器翻译）。模板参考值是着色器输出，解析与翻译都在这条链上做。

## 怎么接

- 解析：操作数类型 41 收下，声明与写入按 `oDepth` 的写法接：0 维下标、1 个分量。D3D11 版令牌头只定义到 40（周期计数器），41 只在 D3D12 版令牌头里，常量由前端自定义，见 [接口](reference.md)。
- 翻译：`dcl_output oStencilRef` 声明成 TGSI 的 STENCIL 语义输出，只写 `.x`；写入只接受 `mov`。形状不对、写而未声明、在非像素阶段声明都回错并写原因，整条着色器作废。
- 上报：报告的最高档不低于 11_0 时（缺省）类型 129 报 `0x10`；只到 10_x 时 129 为 0。
- 后端：panfrost 已报 `shader_stencil_export`，帧缓冲描述符有 `Stencil from shader` 位，编译器认 `FRAG_RESULT_STENCIL`。这一项不需要改后端。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/ShaderParse.h` | 操作数类型 41 的常量（`DX11_SB_OPERAND_TYPE_OUTPUT_STENCIL_REF`） |
| `src/gallium/frontends/d3d10umd/ShaderParse.c` | 操作数类型上限改为 41；与 WDK 头 40 接上的 `static_assert` |
| `src/gallium/frontends/d3d10umd/ShaderTGSI.c` | 声明、写入与三条回错原因 |
| `src/gallium/frontends/d3d10umd/d3d11/ShaderSM5_test.c` | 手写的 `ps_5_0` 用例与回错用例 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 类型 129 的 `0x10` 位与应答 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp` | 129 应答的逐值核对 |

## 测试

单测、着色器单测、`bin_hash` 与探针见 [测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
