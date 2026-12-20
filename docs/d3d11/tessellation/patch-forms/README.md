---
id: D11-TESS-PATCH
title: 补丁的带索引、实例化与间接
paths:
  - mesa:src/gallium/drivers/panfrost/pan_tess.c
  - mesa:src/gallium/drivers/panfrost/pan_tess_plan.h
  - mesa:src/gallium/drivers/panfrost/pan_csf.c
  - mesa:src/poly/cl/tessellator.h
---
# 补丁的带索引、实例化与间接

使用索引、实例化与间接三种绘制形态时也做曲面细分。

## 职责

- 负责：使用索引、实例化与间接三种绘制形态做曲面细分。
- 现状：带索引已接：CPU 不读索引缓冲。`poly_vertex_params` 指这次绘制的索引段的 GPU 地址（起始索引处）与可用项数，软件顶点着色器按派发线程号在 GPU 上取索引（8、16 或 32 位）、加基准顶点，派发时属性偏移给 0；负的基准顶点因此不进无符号的属性偏移（`pan_tess.c` 的 `panfrost_tess_index_buffer`）。
- 现状：补丁拓扑是列表拓扑，图元重启不适用——补丁表里的 `0xFFFF` 与 `0xFFFFFFFF` 是普通索引值，照其它索引一样加基准顶点。这是按 D3D 的规则推的 [推断]，探针只实测了起始索引与基准顶点的组合，重启值未在开发板上核对。
- 现状：实例化已接：实例数与起始实例都按原绘制落。补丁总数按实例展开（每实例补丁数 × 实例数），外壳与软件顶点的派发网格带上实例维；每个实例的补丁从 0 起各自编号（WARP 的读数，`tess_primid` 与 `tess_inst` 两处一致），不跨实例连续计数。逐实例数据的取数从起始实例起（D3D 的 `StartInstanceLocation`），经 `panfrost_set_base_instance` 加在软件顶点着色器所读属性描述符的偏移上；域着色器绘制按实例数 1 画一次——细分器把全部实例的补丁展开进同一份索引缓冲，索引数那一格已含它们，按实例数重复消费会把几何画成 N 倍。限制：域着色器读到的实例号从 0 起——起始实例只进软件顶点段的逐实例取数偏移（[派发链](../dispatch-chain/design.md)的"实例化"一节）。
- 现状：两种间接绘制带补丁拓扑时，前端不读参数，参数缓冲与偏移原样交给 `draw_vbo`（[间接绘制](../../pipeline/indirect-draw/design.md)）；补丁数与派发网格由 panfrost 的细分链按 GPU 上的参数算（[细分接几何着色器](../tess-gs-so/design.md)）。WARP 上的探针 `tess_indirect` 与同参数的直接绘制逐位相同。
- 现状：补丁拓扑下的 `DrawAuto` 已接：顶点数按 0 号流输出目标已写到的字节、0 号顶点缓冲的偏移与步长算，再按每补丁控制点数折算补丁数（余数丢掉），之后与直接绘制同一条链；顶点数为 0 时整笔不画、不写原因。写入口、偏移与统计在[细分接几何着色器](../tess-gs-so/design.md)的"流输出的统计、偏移与 `DrawAuto`"。
- 依赖：`D11-TESS-DS`（域着色器绘制）。三种形态都在域着色器绘制之上再改参数的来源；间接还要 `D11-PIPE-INDIR`（间接绘制把参数缓冲原样交给驱动）。

## 文档

- [设计](design.md)：三种形态各改哪一段、带索引时 GPU 取索引、实例化的展开与起始实例、间接绘制交给驱动的做法、拒绝路与设计选择。
- [参考](reference.md)：开关、三种形态的参数取值、日志行与代码位置。
- [测试](testing.md)：单测的用例组、真实输入、探针读数、本机自测与开发板测试的判据。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[着色器模型 5.0 翻译](../../sm5/README.md)（`D11-SM5`）、[几何着色器与流输出](../../../d3d-umd/gs-so/README.md)（`D3D-GSSO`）、[几何、细分与流输出](../../../vulkan/gs-tess-so/README.md)（`VK-GTS`）、[Mali 着色器编译](../../../umd-common/shader-compiler/README.md)（`UMC-CC`）
被依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
<!-- docs-tree:deps:end -->
