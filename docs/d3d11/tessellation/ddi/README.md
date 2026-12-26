---
id: D11-TESS-DDI
title: 外壳与域着色器的接口
paths:
  - mesa:src/gallium/frontends/d3d10umd/Shader.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/TessShaderPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/InputAssembly.cpp
  - mesa:src/gallium/frontends/d3d10umd/Draw.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
---
# 外壳与域着色器的接口

外壳与域两个阶段的建、删、绑定与补丁拓扑。

- 建与删的现状见[设计](design.md)、[参考](reference.md)与[测试](testing.md)。

## 职责

- 负责：计算私有对象的大小。`pfnCalcPrivateTessellationShaderSize` 比通用入口多收一段细分签名 `[SDK: um/d3d10umddi.h:2299-2300、:2533]`；三段签名的条目区计入大小，布局见[参考 › 私有区布局](reference.md)。
- 负责：`pfnCreateHullShader`、`pfnCreateDomainShader` 收字节码与三段签名 `[SDK: um/d3d10umddi.h:2301-2304、:2523-2524]`。外壳只收 hs_5_0、域只收 ds_5_0；屏没有外壳或域阶段时创建被拒并写原因。
- 负责：签名内容：输入、输出、补丁常量三段，各含条目数组与条数 `[SDK: um/d3d10umddi.h:2004-2034]`。创建入口把三段深拷进着色器对象。
- 负责：删除不分阶段：运行时对两种着色器都调 `pfnDestroyShader`，驱动按阶段调 `delete_tcs_state`、`delete_tes_state`。
- 负责：绑定。外壳与域各有自己的着色器、资源视图、采样器、常量缓冲四个入口 `[SDK: um/d3d10umddi.h:2515-2522]`，按 `MESA_SHADER_TESS_CTRL`、`MESA_SHADER_TESS_EVAL` 绑给 pipe；绑着色器时接上 `"rasterizer"` 的采样数常量缓冲（槽 15，与顶点、几何、像素同一处），外壳与域的 `sampleinfo` 一类指令读到的是渲染目标的采样数；两个带类接口绑定（`pfnHsSetShaderWithIfaces`、`pfnDsSetShaderWithIfaces` `[SDK: um/d3d10umddi.h:2537-2538]`）先写隐藏常量缓冲槽 14 再按阶段绑。流程与槽号越界的口径见[设计 › 绑定](design.md#D11-TESS-DDI-BIND%20绑定)。
- 负责：状态刷新。运行时回调表里外壳与域各 4 项 `[SDK: um/d3d10umddi.h:6858-6865]`。本驱动不调这些回调，理由与全文见[设计 › 状态刷新](design.md)。
- 负责：着色器单元类型 `D3D11DDISHADERUNITTYPE_HULL` 与 `..._DOMAIN` `[SDK: um/d3d10umddi.h:520-521]`。
- 负责：上限：控制点输入 32 个寄存器；细分因子最大 64 `[SDK: um/d3d11.h:705、:752]`。
- 负责：补丁拓扑，1～32 个控制点（DDI 值 33～64）：`IaSetTopology` 落 `MESA_PRIM_PATCHES`，每补丁控制点数经 pipe 的 `set_patch_vertices` 交给屏；收到的拓扑值记在设备上 `[SDK: um/d3d10umddi.h:1149-1196]`。
- 负责：绘制前的补丁检查：补丁拓扑缺外壳或缺域、外壳与域都绑着而拓扑不是补丁、外壳声明的输入控制点数与拓扑的每补丁控制点数不等时整次不画并写原因。流程与日志行见[设计 › 补丁拓扑与绘制前检查](design.md#D11-TESS-DDI-TOPO%20补丁拓扑与绘制前检查)。
- 没有单独的细分状态对象。细分域、划分方式和输出拓扑在外壳着色器的字节码里声明 `[SDK: um/d3d11TokenizedProgramFormat.hpp:302-303、:1847-1853]`。
- 依赖：`D11-SM5`（着色器模型 5.0 翻译）。外壳与域的字节码由它翻译。

## 代码位置

| 内容 | 位置 |
|---|---|
| 建与删的实现、签名拷贝、失败出口 | mesa `src/gallium/frontends/d3d10umd/Shader.cpp`（外壳与域一组，在计算着色器之后） |
| 绑定的十个入口（八个绑定槽与两个带类接口绑定）、槽号越界的日志 | mesa `src/gallium/frontends/d3d10umd/Shader.cpp`（外壳与域的绑定一组，在计算着色器绑定之后） |
| 程序类型、阶段能力与签名条数的判定、私有区大小、绑定的槽号范围、补丁拓扑的换算与绘制前的补丁检查 | mesa `src/gallium/frontends/d3d10umd/d3d11/TessShaderPolicy.h`（纯逻辑） |
| 补丁拓扑落 `MESA_PRIM_PATCHES`、每补丁控制点数发给屏（`set_patch_vertices`） | mesa `src/gallium/frontends/d3d10umd/InputAssembly.cpp`（`IaSetTopology`） |
| 七个绘制入口的补丁检查调用与原因行 | mesa `src/gallium/frontends/d3d10umd/Draw.cpp`（`TessDrawAllowed`） |
| 着色器对象上的三段签名字段、字节码声明的输入控制点数（`tess_input_cp_count`）、绑着的外壳与域（`bound_hs` / `bound_ds`）、设备上记的拓扑值（`ia_topology`） | mesa `src/gallium/frontends/d3d10umd/State.h`（`Shader` 与 `Device` 结构） |
| 延迟上下文与命令列表的拒绝桩 | mesa `src/gallium/frontends/d3d10umd/Device.cpp`（`FillDeviceFuncs11_1` 填表） |
| 建入口与绑定槽的填表 | mesa `src/gallium/frontends/d3d10umd/Device.cpp`（`FillDeviceFuncs11_1`，在桩之后覆盖） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
