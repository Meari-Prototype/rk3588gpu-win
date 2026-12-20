# SM 6.1～6.4 的设计

本文件写 6.1～6.4 四级各自新增的内容、本驱动的处理、两个翻译选项与不支持的项。字段与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

| 档位 | 新增的内容 | 本驱动的处理 |
|---|---|---|
| 6.1 | 视图号（`SV_ViewID`）与重心坐标（`SV_Barycentrics`）[参考: ext-src/DirectXShaderCompiler.wiki/Shader-Model-6.1.md] | 视图号由视图实例化模块回答；重心坐标在架构 10、12、13 且几何开关打开、报出的最高着色器模型不低于 6.1 时报告支持，按几何链模拟；判定在这一级没有硬性要求 |
| 6.2 | 16 位标量类型与反规格化数模式 [参考: ext-src/DirectXShaderCompiler.wiki/Shader-Model-6.2.md] | 原生 16 位见[16 位与 64 位运算](../int64-fp16/design.md)；两项 FP32 反规格化属性都为真，这一级满足；反规格化保留的翻译选项按能力打开 |
| 6.3 | 光线追踪库（`lib_6_3` 多入口目标） | 本驱动没有光线追踪；判定在这一级没有硬性要求 |
| 6.4 | 8 位整数点积、混合 FP16 点积、变量速率着色、库子对象 [参考: ext-src/DirectXShaderCompiler.wiki/Shader-Model-6.4.md] | 8 位点积按启用的特性打开翻译选项；变量速率着色是可选特性，报告不支持；判定在这一级没有硬性要求 |

vkd3d-proton 对这四级的判定相同：6.1、6.3、6.4 没有硬性要求，6.2 仅检查反规格化 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9826-9886]。

## 6.1 的视图号与重心坐标

两项都是 6.1 的可选特性，报告支持或否不影响档位。视图号的层级由视图实例化模块回答。重心坐标在硬件上没有专门的 varying，本驱动按 Vulkan 规范的定义用几何链模拟，条件满足时报支持。

### 重心坐标的硬件查证

RK3588 的 Mali-G610 是 Valhall 第 10 代，本驱动的架构号 10。硬件不提供重心坐标，也不能在片元着色器里按顶点号取平直 varying：

- Arm 公开的 Valhall 指令集描述里，特殊 varying 的名字枚举 `varying_name_m` 在第 9～13 代只有 `point`、`frag_w`、`frag_z` 三个值，`bary`（值 1）只出现在第 14 代那一份 [参考: ext-src/mesa-main/src/panfrost/compiler/kraid/isa-v9-v14.xml:26138-26148]。
- 按顶点取平直 varying 的修饰 `vertex_m`（`vertex0`～`vertex2`）与 `vertex_type_m`（`explicit_vertex`）都标 `since="14"` [参考: ext-src/mesa-main/src/panfrost/compiler/kraid/isa-v9-v14.xml:26155-26164]；带这一修饰的 `LD_VAR_BUF_FLAT_IMM` 与 `LD_VAR_FLAT_IMM` 两个变体同样从第 14 代起 [参考: ext-src/mesa-main/src/panfrost/compiler/kraid/isa-v9-v14.xml:10254,10891]。
- mesa 上游的 Bifrost/Valhall 编译器在发特殊 varying 处注明第 14 代才引入重心坐标的特殊 varying [参考: ext-src/mesa-main/src/panfrost/compiler/bifrost/bifrost_compile.c:1340-1341]；旧版指令表对 `LD_VAR_SPECIAL` 的序号注释只有 point 与 frag 两项 [参考: ext-src/mesa-main/src/panfrost/compiler/bifrost/valhall/ISA.xml:927-939]。
- mesa 上游 PanVK 不报告 `VK_KHR_fragment_shader_barycentric`。报告这一扩展的 RADV、ANV 与 NVK 都使用硬件的重心坐标或按顶点取值：ANV 只在第 20 代起报告 [参考: ext-src/mesa-main/src/intel/vulkan/anv_physical_device.c:404]，NVK 只在 Turing 起报告 [参考: ext-src/mesa-main/src/nouveau/vulkan/nvk_physical_device.c:150]，Asahi 的 Honeykrisp 报假 [参考: ext-src/mesa-main/src/asahi/vulkan/hk_physical_device.c:75]。vkd3d-proton 的模拟路径只针对 AMD 的 `VK_AMD_shader_explicit_vertex_parameter` [参考: ext-src/vkd3d-proton/libs/vkd3d/device_workarounds.c:1192-1198]，不适用于 Mali。

### 按几何链模拟

Vulkan 把重心坐标定义为对三个角取值 `(1,0,0)`、`(0,1,0)`、`(0,0,1)` 的属性做插值：`BaryCoordKHR` 用透视插值，`BaryCoordNoPerspKHR` 用线性插值；多边形模式不是 `FILL` 时值未定义 [参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2536-2548]。顶点号按规范的次序表取 [参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2474-2510]；有几何着色器时按它输出的图元查同一张表。PanVK 的几何链本来就在 rast 段按 poly 给的索引画几何着色器的输出图元，重心坐标在那里按图元展开即可，没有参考实现做同一件事。

- rast 段按图元展开：绘制改成无索引的三角形、线或点列表，每个图元画 `mesa_vertices_per_prim` 个顶点，实例数是图元调用数。rast 顶点号 `v` 换成图元号 `p = v / n` 与角号 `k = v % n`，再按 poly 的索引缓冲与规范的次序表取这个角对应的几何着色器输出顶点号；条带的奇数图元按 `i, i+2, i+1` 取。图元重启按 poly 索引缓冲里的重启值切开。
- 每个 rast 顶点写目标输出顶点的全部 varying，另写重心坐标槽：角 `k` 写第 `k` 个单位向量。线的第 2 个分量恒为 0，点恒为 `(1,0,0)`。多出的角写 NaN，硬件不画它，不影响画面。
- 重心坐标占两个槽：透视一个、线性一个。Valhall 只能按槽选平直或透视插值，一个槽装不下两种插值方式；线性的那一个由顶点段乘 W、片元段除 W 实现。
- 按顶点取值按每个槽再占两个高端空闲槽。每个 rast 顶点都写三份：图元三个角的输出顶点在该槽上的值分别写进原槽与两个副本槽。三个 rast 顶点写同一组值，片元段按平直插值读，无论 provoking 顶点是哪一个，读到的都是同一组原值。一次重新执行几何着色器同时留下三个目标顶点的输出，不重复执行三次。
- 槽的分配是纯函数，rast 段与片元段各调一次、结果相同：输入是前一阶段写的输出槽、片元段读的输入槽与按顶点读的槽，从 `VARYING_SLOT_VAR31` 往下取既不被前一阶段写、也不被片元段读的槽。槽不够时建管线写一行原因并拒绝，原因写缺几个槽与已用的槽。
- 片元段的新降低遍把 `load_barycentric_coord_*` 换成对应位置（像素中心、质心、按采样、按偏移）的插值读，把按顶点读换成三个平直读并按顶点号选。插值由硬件按同一 varying 的插值方式完成，透视与线性、质心与按采样都不必自行计算；按顶点的值经平直插值原样传到片元段，满足按顶点属性保留全部位。
- 代价：读重心坐标或按顶点取值的每一笔绘制都经过几何链，顶点着色器改为在计算上执行，多几段派发，性能低于普通绘制。因此只在这一位为真时采用这条路径，不读这两类输入的绘制不受影响。
- 没有应用几何着色器、有应用几何着色器、有细分三种情形都可用：前两种分别绑内部直通几何着色器或用应用几何着色器的 rast 变体，有细分时接在细分链之后。着色器对象（`VK_EXT_shader_object`）本驱动不支持，只有图形管线路径。
- 多边形模式不是 `FILL` 时规范说重心坐标未定义，绘制照多边形模式原有的走法，不另处理。

### 报告条件

- 物理设备在 `PAN_ARCH >= 10` 且几何着色器开关打开时报 `VK_KHR_fragment_shader_barycentric` 与 `fragmentShaderBarycentric`；属性 `triStripVertexOrderIndependentOfProvokingVertex` 报 `VK_TRUE`。rast 的展开固定用首顶点次序表 [参考: ext-src/vulkan-docs/chapters/limits.adoc:4879-4887]；last-vertex 表的奇数条带一行只在属性为假时适用 [参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2497-2510]。
- 1006 的 `BarycentricsSupported` 在架构 10、12、13、`RK_VK_GS` 不为 `"0"` 且报出的最高着色器模型不低于 6.1 时为真。为真时写一行说明，为假时按不满足的条件写一行原因（没有硬件事实、GPU 号与架构号、`RK_VK_GS` 的取值、模型低于 6.1）。建设备之后按设备能力结构里的这一项核对一次，不同时写一行原因。
- 翻译：设备能力结构里的这一项为真时加 `DXIL_SPV_OPTION_BARYCENTRIC_KHR`（`supported` 为真）。缺省时翻译库发 AMD 的显式顶点参数扩展，内部设备没有它。系统值 23（`SV_Barycentrics`）只在能力为假时按原串拒绝；能力为真时译成 `BaryCoordKHR`、`BaryCoordNoPerspKHR` 与 `PerVertexKHR`。
- 内部设备启用第 96 项 `fragmentShaderBarycentric` 与 `VK_KHR_fragment_shader_barycentric`；建成行含扩展名与 `fragmentShaderBarycentric=1`。
- 五份语料（`sm61_bary_*`，1800、1308、1316、1316、1340 字节）在 Mali 上编成两段非空二进制并链接成功，降低后不剩重心坐标或按顶点读。

## 6.2 的反规格化数模式

翻译选项 `DXIL_SPV_OPTION_DENORM_PRESERVE_SUPPORT` 在设备能力结构的 `shader_denorm_preserve_float32` 为真时打开，结构里的 `supports_float16_denorm_preserve` 与 `supports_float64_denorm_preserve` 两项都置真。理由：

- D3D12 要求 FP16 与 FP64 保留反规格化（翻译库 `dxil_converter.cpp` 的 `emit_execution_modes_post_code_generation`："Float16 and Float64 require denorms to be preserved in D3D12."）。
- Mali 第 9 代以后的冲零方式里，保留与 `DX11`（仅 FP32 冲零）两种都保留 FP16 的反规格化（`src/panfrost/genxml/v10.xml` 的 `Flush to zero mode`）。

6.2 一级的判定不检查 `denormBehaviorIndependence`，理由与硬件事实见[着色器模型报告](../sm-caps/design.md)的"6.2 一级不检查 denormBehaviorIndependence"一节。这一条的前提由探针的 `sm6_denorm` 一项在开发板上核对。

## 6.3 的光线追踪库

6.3 的对象是光线追踪库（`lib_6_3` 多入口目标）。1006 的 `RaytracingTier` 回答 0（不支持）。判定在这一级没有硬性要求，光线追踪不影响最高档。判定到 6.9，七条条件都满足（见[着色器模型 6.9](../sm69/design.md)）。

## 6.4 的打包点积与变量速率着色

- 8 位点积：`dot4add_u8packed` 与 `dot4add_i8packed` 两个函数。翻译选项 `DXIL_SPV_OPTION_SHADER_I8_DOT` 在设备能力结构的 `shader_integer_dot_product` 为真时打开，翻译库据此生成 SPIR-V 的整数点积指令；不打开时翻译库把点积展开成逐字节相乘求和。
- 变量速率着色是 6.4 的可选特性：1006 的 `VariableShadingRateTier` 回答 0（不支持）。
- 库子对象属于光线追踪库，随 6.3 一起不支持。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 重心坐标按几何链模拟，条件满足时报支持 | 硬件没有重心坐标特殊 varying 与按顶点取平直 varying；规范允许以任意方式实现，模拟按规范的定义得到正确结果 | 报告为假（应用无法获得本应支持的语义）；用 AMD 的显式顶点参数扩展（PanVK 没有这个扩展） | [参考: ext-src/mesa-main/src/panfrost/compiler/kraid/isa-v9-v14.xml:26138-26164]；[参考: ext-src/vulkan-docs/chapters/primsrast.adoc:2536-2548] |
| 重心坐标占两个槽，按顶点槽再各占两个副本槽 | Valhall 只能按槽选平直或透视插值；按顶点取值要三个角的值同时留在片元段 | 一个槽按两种插值方式读；按顶点槽只留一份并在片元段按顶点号重算 | `panvk_bary_assign_slots` 与 `panvk_nir_lower_fs_bary`；`panvk_vX_shader.c` 的插值方式 |
| 槽不够时建管线拒绝并写原因 | rast 与片元段共用同一份槽表，槽不够时两侧对不上，画面与结果都不对 | 覆盖应用已经使用的槽 | [推断] |
| 反规格化保留的 16 位与 64 位两项一起置真 | D3D12 要求 FP16 与 FP64 保留反规格化，Mali 的两种冲零方式都保留 FP16 | 仅置 16 位，或仅置 64 位 | 翻译库 `dxil_converter.cpp` 的 `emit_execution_modes_post_code_generation` |
| 仅在 `shaderDenormPreserveFloat32` 为真时打开反规格化保留 | 这项属性决定 FP32 能否按着色器的要求保留 | 恒开 | `panvk_vX_physical_device.c` 的属性表 |
| 8 位点积按 `shaderIntegerDotProduct` 打开选项 | Vulkan 里没有启用的特性不得按用法使用；不打开时翻译库展开成逐字节相乘，结果相同 | 恒开 | 本模块的选择 |
| 变量速率着色报告不支持 | 6.4 的可选特性 | 报告为真 | [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9881-9882] |
