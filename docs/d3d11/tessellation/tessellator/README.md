---
id: D11-TESS-TESS
title: 细分器内核与预编译
paths:
  - mesa:src/gallium/drivers/panfrost/pan_tess_params.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/gallium/drivers/panfrost/pan_tess.h
  - mesa:src/gallium/drivers/panfrost/pan_tess_params_test.c
  - mesa:src/poly/tessellator.h
  - mesa/pregen/libpan_shaders_v10.h
---
# 细分器内核与预编译

细分器复用 Vulkan 细分的 libpan 内核（微软参考实现在 `src/poly` 里），gallium 一侧只做参数换算与派发。

## 复用 Vulkan 细分的 libpan 内核

细分器是微软的 D3D11 参考实现，源码在 mesa 树的 `src/poly/cl/tessellator.h`。Vulkan 细分已经把它包装成 libpan 的预编译程序，本模块不再包一层、也不重新生成产物，直接用同一份机器码：

| 内容 | 位置 |
|---|---|
| 内核源 | mesa `src/panfrost/libpan/tessellation.cl`：把 `src/poly/cl/tessellator.h` 的细分器连同前缀和、间接绘制 setup 包成五个内核。这条源在 mesa 的 `vk-gts.t1-t10` 分支上，本分支不合入 |
| 预编译产物 | 主仓库 `mesa/pregen/libpan_shaders_v10.h`（参数结构、派发宏、程序编号 52～56）与 `libpan_shaders_v10.c`（机器码）。产物对应的 mesa 提交见 `mesa/pregen/pregen-info.txt` 的 mesa 行 |
| 主机一侧的参考实现 | mesa 树的 `src/poly/tessellator.h`（`struct poly_tess_params`）与 `src/poly/geometry.h` |

构建时用 `-Dpan-precomp-dir=<仓库根目录>\mesa\pregen` 指到主仓库这一份，libpan 只编这几个文件、不编 `.cl`（做法见[预编译产物](../../../umd-common/shader-compiler/precompiled/README.md)的"构建时怎样被用上"）。细分内核只有架构 10 及以上有。

## 职责

- 负责：参数换算。把外壳与域的声明落成 `poly_tess_params` 的静态字段：域选内核（三角、四边形、等值线）、划分方式、点模式、等值线、绕向、输出控制点数与补丁常量数。声明越界时返回原因与取值，不夹到合法值。
- 负责：内核派发。按域选程序、按补丁数算网格，经 `panfrost_launch_precomp` 发出去。三个域各两种模式、外加前缀和共七种派发，由两个入口给出；线程栈由预编译程序自己的 `tls_size` 取。
- 不负责：参数结构里每笔绘制才定的字段（补丁数、各缓冲地址、细分因子），由[补丁派发链](../dispatch-chain/README.md)填；派发次序与段间等待也在那里。
- 依赖：`D11-TESS-PAN`（两个阶段的声明在建状态时记下）。

## 代码位置

| 内容 | 位置 |
|---|---|
| 换算函数、声明结构与失败原因 | mesa `src/gallium/drivers/panfrost/pan_tess_params.h` |
| 内核派发（三个域 x 两种模式、前缀和） | mesa `src/gallium/drivers/panfrost/pan_csf.c` 的 `GENX(panfrost_tess_launch_kernel)`、`GENX(panfrost_tess_launch_prefix_sum)`（按架构编译），声明在 `pan_tess.h` |
| 换算函数的单测 | mesa `src/gallium/drivers/panfrost/pan_tess_params_test.c` |
| 参数结构与三个细分入口 | mesa 树的 `src/poly/tessellator.h` |
| 预编译程序与参数结构的偏移断言 | 主仓库 `mesa/pregen/libpan_shaders_v10.h` |

## 文档

- [设计](design.md)：内核来源、参数换算与派发的设计选择，线程栈的取法与 Vulkan 侧的差异。
- [参考](reference.md)：参数结构、换算逐项取值、两个派发入口（三个域各两种模式、外加前缀和共七种派发）、失败原因与代码位置。
- [测试](testing.md)：单测的用例组、真实输入与结果。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
