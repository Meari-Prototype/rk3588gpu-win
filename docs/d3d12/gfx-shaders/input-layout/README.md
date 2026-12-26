---
id: D12-GSH-INPUT
title: 顶点输入
paths:
  - mesa:src/panfrost/d3d12/d3d12_element_layout.c
  - mesa:src/panfrost/d3d12/d3d12_element_layout.h
  - mesa:src/panfrost/d3d12/d3d12_vertex_input_vk.c
  - mesa:src/panfrost/d3d12/d3d12_vertex_input_vk.h
  - mesa:src/panfrost/d3d12/d3d12_pipeline_area.c
  - mesa:src/panfrost/d3d12/tests/d3d12_element_layout_test.c
  - mesa:src/panfrost/d3d12/meson.build
  - mesa:src/panfrost/d3d12/tests/meson.build
---
# 顶点输入

输入布局对象，以及元素表加顶点着色器的输入签名翻成 Vulkan 的顶点输入。

运行时把输入布局描述成一张元素表：每项有槽位、偏移、格式、分类、实例步进率与顶点着色器的输入寄存器号，没有语义名。本驱动把元素表复制进运行时给的私有内存，建成输入布局对象。图形管线状态在组装时取这份副本，配上顶点着色器的输入签名副本、阶段链接与插值给出的顶点变体键、逐元素的顶点缓冲格式能力与实现报出的能力，翻成 `VkVertexInputBindingDescription`、`VkVertexInputAttributeDescription` 与 `VkVertexInputBindingDivisorDescription` 三组普通数组。寄存器不在输入签名用户条目里的元素被忽略：只算偏移与槽内终点，不产生属性，也不让它的槽位产生绑定。签名里有而元素表里没有的用户语义输入挂到零绑定上，绘制时零绑定一律绑空缓冲，读出 (0,0,0,0)。两项都不建 Vulkan 管线对象，也不引用运行时的元素表。

开发板实测的运行时内部图形管线只带顶点着色器，`hElementLayout` 为空、输入签名 0 项。这种输入翻出的三组数组为空，不产生零绑定。

格式的换算归[纹理格式](../../textures/formats/README.md)（`D12-TEX-FMT`）：元素的取数格式与顶点缓冲能力由它回答，建管线时的判定与能力回答调同一个函数。位置号与分量的规则与[阶段链接与插值](../linkage/README.md)（`D12-GSH-LINK`）相同，本模块按输入签名填顶点变体键的输入表。图形管线状态的校验、组装与销毁归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)（`D12-PSO-GPSO`）。绘制时的顶点缓冲视图、未绑定槽的属性格式替换与零绑定的空缓冲归[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）。`SV_VertexID` 与 `SV_InstanceID` 的基值不归任何 DDI：翻译库 dxil-spirv 把它们换算成从 0 起，PanVK 处理 `firstInstance`（见 [design.md](design.md) 的"顶点号与实例号的基值"）。

## 职责

- 负责：`pfnCalcPrivateElementLayoutSize` 回答输入布局对象的私有内存字节数（对象头加元素表的副本）。参数不合法时返回 0 并写一行原因，运行时不分配私有内存。
- 负责：`pfnCreateElementLayout` 按合法性规则校验参数、复制元素表、写建成行（元素数、槽位掩码与逐元素一行），把设备的存活输入布局数加一。
- 负责：拒绝经核心层回调 `pfnSetErrorCb` 交给运行时。描述不合法返回 `E_INVALIDARG`，`LibraryReference.hLibrary` 非空返回 `E_NOTIMPL`。建输入布局没有返回值，这是唯一的报错路径。
- 负责：`pfnDestroyElementLayout` 把存活输入布局数减一。对象没有建成标记时只写原因，不改计数。
- 负责：`d3d12_element_layout_validate` 给出唯一的合法性规则，大小入口、建立入口与顶点输入翻译共用。
- 负责：`d3d12_element_layout_vertex_key_inputs` 按顶点着色器的输入签名填顶点变体键的输入表。位置号取寄存器号，分量号取掩码里最低的置位，系统值的位置号与分量号记 0。
- 负责：`d3d12_vertex_input_translate` 把元素表副本翻成 Vulkan 的绑定、属性与 divisor 三组数组。取数格式经 `d3d12_format_vertex_pipe` 换算、格式能力经调用方传入的掩码判定；寄存器不在签名用户条目里的元素被忽略（算偏移、参加合法性规则，不产生属性与绑定）；偏移取 `AlignedByteOffset` 或按 `D3D12_APPEND_ALIGNED_ELEMENT` 计算；按实例的槽位按 `InstanceDataStepRate` 给出 divisor；签名里有而元素表里没有的用户语义输入挂到零绑定上（属性格式按签名条目的分量类型取 4 分量的 32 位格式），每个属性另记取零格式。
- 不负责：图形管线状态的校验、组装、编译与销毁。归[图形 PSO 组装](../../gfx-pipelines/graphics-pso/README.md)。
- 不负责：绘制时的顶点缓冲视图。D3D 的真实步进来自绘制时的 `StrideInBytes`，不由输入布局决定，归[绘制、拷贝与 Bundle](../../draw/README.md)。
- 不负责：DXGI 格式到 pipe 格式与 Vulkan 格式的换算表。归[纹理格式](../../textures/formats/README.md)。

步骤与理由见 [design.md](design.md)。接口、对照表与日志行见 [reference.md](reference.md)。单测见 [testing.md](testing.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `src/panfrost/d3d12/d3d12_element_layout.c` | 三个设备核心表项、私有内存的布局、合法性规则、元素表的复制、建成行与销毁 |
| mesa 的 `src/panfrost/d3d12/d3d12_element_layout.h` | 对象与查询结构的声明、三个入口、合法性规则与变体键输入表的函数 |
| mesa 的 `src/panfrost/d3d12/d3d12_vertex_input_vk.c` | 元素表翻成 Vulkan 顶点输入：签名对位、格式、偏移、步进、divisor、读 0 的统计与拒绝 |
| mesa 的 `src/panfrost/d3d12/d3d12_vertex_input_vk.h` | 能力结构、结果结构与翻译入口的声明；PanVK 的能力取值 |
| mesa 的 `src/panfrost/d3d12/d3d12_pipeline_area.c` | `d3d12_ddi_area_pipelines`：在三种状态对象之后填输入布局的三项 |
| mesa 的 `src/panfrost/d3d12/tests/d3d12_element_layout_test.c` | 单测：对象、合法性规则、翻译的各类情形与计数 |
| mesa 的 `src/panfrost/d3d12/meson.build`、`src/panfrost/d3d12/tests/meson.build` | 源文件登记与编进 PanVK 一侧静态库的翻译入口（父级）；单测登记（`tests/meson.build`） |

## 本目录的文件

- [design.md](design.md)：对象的私有内存与内容、合法性规则、元素到签名与位置号的对位、未被读取的元素、偏移计算、顶点取数格式与格式判定、两个输入槽的步进、按实例步进率与 divisor、缺元素的输入与零绑定、取零格式、顶点号与实例号的基值、拒绝项与上限、设计选择。
- [reference.md](reference.md)：三个入口与三个纯函数对照 DDI 的原型与结构、元素字段与 Vulkan 结构/格式的逐项对照、顶点取数格式的允许表、`D3D12_APPEND_ALIGNED_ELEMENT` 与 `InputRegister` 的含义、返回码、日志行、计数。
- [testing.md](testing.md)：用例表、输入出处、运行方式与判定、探针的链接、改动的编译单元、验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）
被依赖：[图形管线状态](../../gfx-pipelines/README.md)（`D12-PSO`）
<!-- docs-tree:deps:end -->

## 术语

| 术语 | 含义 |
|---|---|
| 输入布局对象 | 运行时给的私有内存里的对象：对象头与元素表的副本。`pfnCreateElementLayout` 建，`pfnDestroyElementLayout` 拆 |
| 元素表 | `D3D12DDIARG_INPUT_ELEMENT_DESC` 的数组：每项描述一个顶点缓冲的字段如何供给顶点着色器的一个输入寄存器 |
| 输入寄存器号 | `InputRegister`，0 到 31。API 一侧的语义名与语义索引由运行时解析成这个号，DDI 的元素没有名字 |
| 未被读取的元素 | `InputRegister` 在输入签名里没有用户条目（`SystemValue` 为 0 的项）、或该寄存器只有系统值条目、或寄存器号不小于 32 的元素。不产生属性，也不让它的槽位产生绑定 |
| 位置号 | Vulkan 的 `location`。用户语义取寄存器号，与阶段链接与插值的规则相同 |
| 分量号 | 掩码里最低的置位，0 到 3 对应 x 到 w |
| 取数格式 | `d3d12_format_vertex_pipe` 从 DXGI 格式换出的顶点取数 pipe 格式；允许表是微软格式支持表的 47 个取值，`B8G8R8X8_UNORM` 取 `B8G8R8_UNORM` |
| 取零格式 | 属性落在没有缓冲的槽时换取的 4 分量 32 位格式（纯无符号整数取 `R32G32B32A32_UINT`、纯有符号整数取 `_SINT`、其余取 `_SFLOAT`），空缓冲按它读出 (0,0,0,0) |
| 追加偏移 | `AlignedByteOffset` 取 `D3D12_APPEND_ALIGNED_ELEMENT` 时，由同一槽位前一元素的终点确定；未被读取的元素的终点同样计入 |
| 步进率 | `InstanceDataStepRate`：按实例的槽位每多少个实例前进一次，即 Vulkan 的 divisor。按顶点时必须为 0 |
| 零绑定 | 缺元素的用户输入挂接的输入槽：步长 0、按顶点，绘制时一律绑空缓冲，属性按自己的格式读出 (0,0,0,0) |
| 读 0 的输入 | 顶点着色器的输入签名里有、元素表里没有的用户语义输入。挂到零绑定上读出 0；挂不上时不产生属性 |
| 能力 | 实现报出的顶点输入上限：绑定数、属性数、步进字节数、divisor 与零 divisor |
