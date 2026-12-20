---
id: D12-GSH-LINK
title: 阶段链接与插值
paths:
  - mesa:src/panfrost/d3d12/d3d12_shader_link.c
  - mesa:src/panfrost/d3d12/d3d12_shader_link.h
  - mesa:src/panfrost/d3d12/d3d12_gfx_shader_key.h
  - mesa:src/panfrost/d3d12/d3d12_shader.h
  - mesa:src/panfrost/d3d12/tests/d3d12_shader_link_test.c
  - mesa:src/panfrost/d3d12/tests/d3d12_dxil_corpus.h
  - mesa:src/panfrost/d3d12/tests/d3d12_dxbc_corpus.h
---
# 阶段链接与插值

顶点输出对几何输入、几何输出对像素输入按寄存器与分量掩码对位，裁剪与剔除距离等系统值的记法，未写的像素与几何输入。

开发板实测的运行时内部图形管线只有顶点着色器：`vs_6_0`、没有输入、一个 `SV_Position` 输出（系统值 1、寄存器 0、掩码 `0xf`）。本模块对这种管线计算的顶点键有一项系统值、像素键为空。

DDI 交来的签名按寄存器与分量掩码描述，不带语义名。本模块只读这两组 DDI 签名条目，按 D3D 的寄存器直连规则算位置号：同一寄存器、同一分量的生产者输出与消费者输入得到同一 Vulkan 位置号与分量号。没有几何段时生产者是顶点、消费者是像素；有几何段时分两段对位，第一段的生产者是顶点、消费者是几何，第二段的生产者是几何、消费者是像素。翻译库在不装阶段输入输出回调时按 DXIL 元数据的起始行与起始列给出的位置号与此相同，因此键不交给翻译库，只用于图形管线状态对象摘要中三份键的摘要、建成行 `position table` 里顶点与像素两份的条数、未写输入的统计，以及顶点输入翻译按寄存器取位置号。

翻译归 [图形阶段编译](../stage-compile/README.md)（`D12-GSH-COMP`），顶点输入的元素表归[顶点输入](../input-layout/README.md)，管线状态的组装归图形管线状态（`D12-PSO`）。

## 职责

- 负责：`d3d12_shader_link_gfx_stages` 由顶点、成对的外壳与域、可选的几何与可选的像素各份着色器对象的签名副本计算两至五份 `struct d3d12_gfx_shader_key`。顶点键记输出表，外壳键与域键各记控制点输入、控制点输出与补丁常量三张表，几何键记输入与输出两组表，像素键记输入表；顶点输入表由顶点输入一侧填，像素输出表留空。外壳与域为空时结果与三段的 `d3d12_shader_link_gfx_with_geometry` 相同，后者以空外壳与空域转交五段入口；细分因子是系统值不进对位，补丁常量的用户量位置号是寄存器加补丁位置偏移（偏移的来源见[外壳与域着色器](../../gs-tess-so/tessellation/design.md)）。
- 负责：用户语义的位置号与分量号：位置号取寄存器号，分量号取掩码里最低的置位。同一寄存器上的两项（各占一部分分量）落在同一位置号的不同分量。
- 负责：系统值（`SystemValue` 非 0）与不占寄存器的项（`Register` 为 `0xffffffff`，像素输入的 `SV_SampleIndex`）只记 DDI 原值，位置号与分量记 0：翻译库对它们发 Vulkan 的内建变量。
- 负责：消费者输入在生产者输出里没有同一寄存器、或同一寄存器的输出掩码不覆盖它的掩码时，按 D3D 规则取值未定义：仍然建成，计数并写一行（输入序号、寄存器、掩码、两份哈希）。像素输入与几何输入各记一份计数。
- 负责：表项超过 32 项时写原因拒绝，图形管线状态回 `E_INVALIDARG`。
- 不负责：DXIL 到 SPIR-V 的翻译与回调的安装（归 [图形阶段编译](../stage-compile/README.md)）；按"本驱动未报的能力"拒绝的系统值（归[像素系统值](../ps-sysvals/README.md)）；插值修饰（翻译库按元数据发出）。
- 不负责：顶点输入的格式与元素表、按输入布局给顶点输入定位置号。归[顶点输入](../input-layout/README.md)。
- 不负责：图形管线状态的校验、组装与拒绝。归图形管线状态（`D12-PSO`）。

步骤与理由见 [design.md](design.md)。接口、对照表与日志行见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_shader_link.c` | 两至五份键的计算：寄存器对位、位置号与分量、补丁常量的对位与补丁位置偏移、未写的输入、表项上限的拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_shader_link.h` | 结果结构与 `d3d12_shader_link_gfx`、`d3d12_shader_link_gfx_with_geometry`、`d3d12_shader_link_gfx_stages` 的声明 |
| mesa 的 `src/panfrost/d3d12/d3d12_gfx_shader_key.h` | 变体键的结构与比较函数（纯数据，由图形阶段编译定义） |
| mesa 的 `src/panfrost/d3d12/d3d12_shader.h` | 着色器对象的内容结构 `d3d12_shader_info`：本模块的输入 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_shader_link_test.c` | 单测：对位、未写的输入、系统值、上限与拒绝、三段链接与五段链接（含补丁常量的对位），以及译出的位置号与元数据的起始行与起始列逐项相同 |
| mesa 的 `src/panfrost/d3d12/tests/dxil/` | 语料的 HLSL 与生成脚本；本模块用其中的图形着色器（顶点、像素与几何） |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxil_corpus.h` | 语料的 DXIL 程序（生成物） |
| mesa 的 `src/panfrost/d3d12/tests/dxbc/` | DXBC 语料的 HLSL 与生成脚本；本模块用其中的顶点与像素着色器 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_dxbc_corpus.h` | 语料的 DXBC 令牌流与 DDI 形式的签名条目（生成物） |

## 本目录的文件

- [design.md](design.md)：位置号来自翻译库的缺省、位置号与分量号的分配、两段对位的未写输入、32 项上限与拒绝、设计选择。
- [reference.md](reference.md)：三个入口与结果结构、DDI 字段到键字段的对照、返回码与日志行。
- [testing.md](testing.md)：用例的输入与核对、语料出处、改动的编译单元、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 签名条目 | `D3D12DDIARG_SIGNATURE_ENTRY_0012`：系统值、寄存器号、分量掩码、流号、分量类型与最小精度。不带语义名 [SDK: um/d3d12umddi.h:2078-2087] |
| 签名元数据 | DXIL 位码里每个输入与输出元素的语义名、系统值、插值方式、起始行与起始列。翻译库按起始行与起始列定位置号与分量号；本模块不读它 |
| 变体键 | 阶段、拓扑类型是否为点、像素的两个输出选项，以及输入输出表（外壳与域另带补丁常量一张表）。本模块填顶点键的输出表、外壳键与域键的三张表、几何键的两组表与像素键的输入表 |
| 位置号 | Vulkan 的 `Location` 装饰。用户语义取寄存器号 |
| 分量号 | Vulkan 的 `Component` 装饰，0 到 3 对应 x 到 w。取掩码里最低的置位 |
| 未写的输入 | 消费者着色器声明、而生产者的输出签名里没有提供的那一项。没有几何段时是像素输入对顶点输出；有几何段时另有几何输入对顶点输出。D3D 规则下取值未定义 |
| 内建变量 | Vulkan 的 `BuiltIn` 装饰。`SV_Position`、裁剪与剔除距离、`SV_IsFrontFace`、`SV_PrimitiveID`、`SV_SampleIndex` 由翻译库发成内建，不经位置号 |
