---
id: D12-SM6
title: 绑定层级 3 与着色器模型 6.x
paths: []
---
# 绑定层级 3 与着色器模型 6.x

本模块写着色器模型 6.x 的逐级判定，以及由它决定的对外回答与翻译行为：适配器上的着色器模型列表（1012）、着色器能力（1004）的各位、翻译 DXIL 时按设备能力打开的选项，以及计算着色器的波大小核对。判定写全 6.0～6.9 各级；本驱动判到 6.9，列表是 5.1 与 6.0～6.9 十一项。此外本模块写 1006 的资源绑定层级判定。

## 下级模块怎么配合

- [着色器模型报告](sm-caps/README.md)（`D12-SM6-CAPS`）持有判定：`src/panfrost/d3d12/d3d12_sm_rules.h` 的纯函数，不含 Vulkan 头。输入是 Vulkan 特性与属性的一份快照（`struct d3d12_sm_inputs`），输出是最高一档正式版与第一个不满足的条件名（按 Vulkan 字段名书写）。
- 判定有两处输入，用同一个函数：
  - 适配器一侧：`d3d12_sm_rules_for_adapter` 按打开适配器时读到的 GPU 号换算架构号，取按架构号的表值（PanVK 物理设备的报告）判定。1012 的列表与 1004 的 `Native16BitOps`、`AtomicInt64OnGroupShared`、`AtomicInt64OnDescriptorHeapResource` 用这一份；组共享与描述符堆资源的 64 位原子还要满足运行时的 6.6 门槛，本驱动判到 6.9 时满足，1004 报真。适配器在判定之后按本驱动报告的 DDI 构建号截断：6.9 正式版要求 0118，构建号不到 118 时截到 6.8 并写原因。
  - 设备一侧：建设备时经后端表的 `shader_caps` 一项取内部逻辑设备启用的特性与属性，判定一次，结果与能力结构存在设备对象上。翻译选项读这一份能力结构。设备一侧不按 DDI 构建号截断。
  - 两处结果不同时，建设备写一行原因，建设备不失败。
- [绑定层级 3 与动态资源](binding-tier3/README.md)（`D12-SM6-BT3`）写 1006 的 `ResourceBindingTier` 的判定（`d3d12_caps_rules.h` 的另一个纯函数，按架构号取表值），以及根签名的两个直接索引标志、动态资源的堆映射与上传时缺堆的原因行。
- [16 位与 64 位运算](int64-fp16/README.md)（`D12-SM6-I64`）、[波操作扩展](wave-ext/README.md)（`D12-SM6-WAVE`）、[SM 6.1～6.4 其它](sm61-64/README.md)（`D12-SM6-SM61`）、[SM 6.6～6.8 其它](sm66-68/README.md)（`D12-SM6-SM66`）与 [SM 6.7](sm67/README.md) 各写本组的翻译选项、能力位、不支持的项与原因；[着色器模型 6.9](sm69/README.md)（`D12-SM6-SM69`）写 6.9 一级的七条、DDI 构建号截断、1004 自检、程序头上限与长向量在 D3D12 一侧的打开。六者读同一份设备能力结构，不另取 Vulkan 特性。
- 能力位仅报告判定、表值或启用特性为真的项；无法报告的位写一次原因，同一原因仅写第一次。

## 共用的数据与规则

- 内部逻辑设备启用的着色器特性（二十三项，即第 21～38 项与第 89～93 项，另有 6.9 需要的 `maintenance9` 与 `longVector`、6.1 的重心坐标 `fragmentShaderBarycentric`）由[后端设备模式](../backend/device-mode/README.md)（`D12-PVK-DEV`）建立，见它的"启用特性"一节；本模块读启用的结果，不改 PanVK 的物理设备报告。重心坐标的硬件查证、报告条件与几何链模拟见 [SM 6.1～6.4 其它](sm61-64/design.md)。
- 翻译选项在 `d3d12_shader_dxil.c` 的 `add_common_options` 里设置，计算与图形两条路径共用；翻译库的接入见 [dxil-spirv 接入](../shaders/dxil-spirv/README.md)（`D12-DXIL-DXSPV`）。
- 6.6～6.8 的语法（`[WaveSize]`、64 位原子、计算导数、四元组表决、扩展的比较采样）由运行时按报出的 6.8 放行；驱动一侧仍逐项核对，单测用 `cs_6_6`～`cs_6_8` 的语料覆盖。6.9 的语法（长向量、DXIL 向量与 16 位 `IsSpecialFloat`）的语料是 `cs_6_9`。本驱动报 6.9，由识别 6.9 正式版 `0x00060095` 的运行时放行；开发板现装的运行时不识别这一项，把最高档截到 6.8，不放行这些语法。三份 6.9 语料在驱动内部都翻译并编成 Mali 二进制，单测在真后端上覆盖。

边界：能力查询的分派、1006 一类与着色器模型无关的字段归[加载与设备的能力回答](../loading/caps/README.md)（`D12-LOAD-CAPS`）；DXIL 程序头的核对归 [DXIL 容器](../shaders/dxil-container/README.md)（`D12-DXIL-CONT`）；DXIL 到 SPIR-V 的翻译流程归 [DXIL 转 NIR](../shaders/dxil-to-nir/README.md)（`D12-DXIL-NIR`）；探针 `-sm6` 归[探针：12_x](../testing/probe-12x/README.md)（`D12-TEST-P12X`）。

## 下级模块

<!-- docs-tree:begin -->
- [绑定层级 3 与动态资源](binding-tier3/README.md)（`D12-SM6-BT3`）：层级 3 的规则与 SM 6.6 的动态资源。
- [16 位与 64 位运算](int64-fp16/README.md)（`D12-SM6-I64`）：原生 16 位运算、64 位整数与 64 位原子。
- [波操作扩展](wave-ext/README.md)（`D12-SM6-WAVE`）：WaveMatch、多前缀、波大小属性与四元组操作。
- [SM 6.1～6.4 其它](sm61-64/README.md)（`D12-SM6-SM61`）：视图号、重心坐标、打包点积与非规格化数模式。
- [SM 6.6～6.8 其它](sm66-68/README.md)（`D12-SM6-SM66`）：计算着色器导数、打包与解包、辅助线程判断与新的比较采样。
- [着色器模型 6.7](sm67/README.md)（`D12-SM6-SM67`）：高级纹理操作（整数采样、raw gather、可编程偏移）、可写多重采样纹理、QuadAny 与 QuadAll、含辅助线程的波操作。
- [着色器模型报告](sm-caps/README.md)（`D12-SM6-CAPS`）：着色器模型与各选项位的回答，与翻译库的支持范围核对。
- [着色器模型 6.9](sm69/README.md)（`D12-SM6-SM69`）：长向量与 DXIL 向量、16 位 IsSpecialFloat。
<!-- docs-tree:end -->
