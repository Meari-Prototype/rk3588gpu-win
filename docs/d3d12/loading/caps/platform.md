# 运行时对能力的查询

上级：[能力回答](README.md)。本文件写 Windows 的 D3D12 运行时（`D3D12Core.dll`，Windows 11 26100）在开发板上对本驱动**能力回答**的实际调用次序，是回答表与实验开关的实现依据。取值来自开发板上 `d3d12probe -device` 的输出与本驱动的日志（详细开关打开）。

## 核心级：两段能力查询，中间夹着取表与节点映射

开关取 `RK_D3D12=1`（等级 `1_0_CORE`：当时驱动缺省报核心级；现在不设 `RK_D3D12_LEVEL` 时报逐项判定的最高等级，取 `RK_D3D12_LEVEL=core` 时等级同为 `1_0_CORE`）时，运行时在版本协商之前查一类等级能力（1074），建出设备之后查两段能力：第一段 1006～1012，取完函数表与节点映射之后第二段 1005～1082。查询的类型、大小与本驱动当时的回答如下。表中的回答是开发板取得这份序列时的回答，不是现行回答；现行回答以[能力回答的设计](design.md)的回答表为准。

| 次序 | 类型 | `DataSize` | 本驱动当时的回答 |
|---|---|---|---|
| 1 | 1074 | 8 | `1_0_CORE (input 14)` |
| 2 | 1006 | 124 | `ResourceBindingTier=2 ResourceHeapTier=2`；`DataSize=124` 时还回答 `EnhancedBarriersSupported=1`（一行说明）与 `ProgrammableSamplePositionsTier=0`（一行原因），另有一行层级 3 的原因（停在 `featureLevel 11_1`） |
| 3～5 | 1077、1078、1079 | 4、16、8 | `unsupported (zeros)` |
| 6 | 1080 | 4 | `L1MemoryFullyCpuAccessible=TRUE` |
| 7 | 1081 | 4 | `ComputeOnlyCustomHeapSupported=TRUE` |
| 8 | 1013 | 4 | `WorkGraphsTier=0` |
| 9 | 1087 | 4 | `RecreateAtTier=1 (TIER_1)` |
| 10 | 1088 | 4 | `ExecuteIndirectTier=10 (1_0)` |
| 11 | 1004 | 64 | `MinPrecision=16_BIT TypedUAVLoad=TRUE WaveOps=FALSE wave_min=16 wave_max=16 lanes=64` |
| 12 | 1012 | 16，调用两次 | 先查询个数再取数组；`models=5_1,6_0 count=2` |
| 13～16 | 1005、1062、1067 | 4 | `TileBasedDeferredRenderer=TRUE`、`SupportedQueueFlagsForGlobalRealtimeQueues=0`、`ComputeQueuesPer3DQueue=0` |
| — | （设备核心表的 `pfnQueryNodeMap`） | — | 节点映射，在 1067 与 1002 之间；不是能力查询，见[运行时对设备的调用](../device/platform.md) |
| 17 | 1002 | 20 | `UMA=TRUE IOCoherent=FALSE CacheCoherent=FALSE tiers=0`（开发板上两个实体的实测；现行回答里 x86/amd64 实体报 `IOCoherent=TRUE` 并写一行原因，见[能力回答的设计](design.md)的 1002 一节） |
| 18 | 1003 | 20 | `subcaps=0 flags=0` |
| 19 | 1059 | 4 | `queue_flags=0` |
| 20 | 1082 | 16 | `samplers=4080 static_samplers=2048 views=1000000 samples_no_out=0`（回答全 0 与所报的绑定层级矛盾，采样器堆上限另受 `11_0` 的核对约束，见[能力回答的设计](design.md)） |

- 第 1 类在建设备之前查，其余在建设备之后查；第 13～16 类在取完四张函数表与节点映射之后查（取表的过程见[运行时对设备的调用](../device/platform.md)）。
- 第 17～20 类在核心级上查完之后运行时即销毁设备。节点映射写成真函数、1082 报绑定层级 1 的最低值之后，ARM64 的第一次建设备走完第 17～20 类并再调设备核心表的根签名两个桩，`D3D12CreateDevice` 是 `hr=0x887A0005`；同一个进程里其余三次建设备走到第 20 类就销毁设备，不调这两个桩。x64 四次都查到第 17 类（1002）就销毁设备，是 `hr=0x887A0020`，没有第 18～20 类 `开发板实测`。
- x64 提早销毁的根因在第 17 类的回答上：x86/amd64 版运行时收下 1002 后立即核对 `IOCoherent`，UMA 加假判 `0x887A0020`；ARM64 版运行时没有这条核对，同一个假回答走到第 18 类。根因的证据链与 x64 实体的改法（报真）见[能力回答的设计](design.md)的 1002 一节与[设备创建与销毁](../device/platform.md)的"x64 比 ARM64 更早销毁设备"。两轮改动动了 1082 的三个堆上限、节点映射与格式支持的输出而 x64 的停止点没有移动，与此相符——那些改动不涉及 1002 `开发板实测`。
- 到第 17 类为止，两个架构的调用次序、`DataSize` 与每一句回答逐字相同，分岔不在驱动给出的次序与入参上：同一份回答，两边的运行时一收一拒。查证过程与已排除的项见[运行时对设备的调用](../device/platform.md)的"x64 比 ARM64 更早销毁设备"。
- 1004 的 `DataSize` 是 64 字节，对应 `_0084` 版结构。本驱动在这一版里报告最低精度 16 位、类型化 UAV 的附加格式为真、波宽下限与上限都是 16、总通道数是 64；波操作与 64 位整数运算报告支持。最高档判定到 6.9，原生 16 位与三项 64 位原子（组共享、类型化资源、描述符堆资源）同样报告支持。逐字段的取值与依据见[能力回答的设计](design.md)。
- 只设 `RK_D3D12_COMPUTE_ONLY=1`（等级仍为核心级）时，查询的类型、大小与回答与上表相同。

## 只计算加通用级：不查 1004 与 1012，多一次格式支持

开关取 `RK_D3D12_COMPUTE_ONLY=1` 与 `RK_D3D12_LEVEL=generic`（等级 `1_0_GENERIC`）时，运行时的查询与上表相同，三处不同：

- 不查 1004（第 11 类）与 1012（第 12 类）：第一段到 1088 为止。
- 第 13 类（1005）之后、1062 之前，运行时调一次设备核心表的 `pfnCheckFormatSupport`；当时本驱动的桩写出 0（不支持任何格式）。现在这一项由纹理与格式模块按实现回答，日志见[格式表与格式能力的参考](../../textures/formats/reference.md)。
- 其余（1062、1067、节点映射、1002、1003、1059、1082）与核心级相同。

`fl=1_0_generic` 的 `D3D12CreateDevice` 在第 27 号表填出的运行里为 `hr=0x887A0020`（第 27 号表被拒的运行里为 `0x80004001`）。

## 1005 之后的着色器模型一致性核对

建设备的第二段能力查询里，运行时在 1005（`D3D12DDICAPS_TYPE_ARCHITECTURE_INFO`）的回答之后、1062 之前调用一次着色器模型一致性核对。依据是 x64 版 `D3D12Core.dll` 10.0.26100.9549 的反汇编：查完 1005 之后调核对函数，随后查 1062。驱动等级是 `1_0_GENERIC` 时整段跳过；核心级与 `11_0` 都核对。

核对函数按下面的次序检查。表中的"最高档"是驱动在 1012 里报出的最高正式版着色器模型；任一条件不满足时，运行时写相应校验串，以 `0x887A0020` 终止建设备。

| 次序 | 条件 | 字段（为真或不为 0 即违反） | 校验串原文 |
|---|---|---|---|
| 1 | 最高档低于 6.6 | 1004 的 `AtomicInt64OnTypedResource`、`AtomicInt64OnGroupShared`、`DerivativesInMeshAndAmplificationShaders`、`WaveMMATier` 任一项 | `Drivers that expose AtomicInt64OnTypedResource, AtomicInt64OnGroupShared, AtomicInt64OnDescriptorHeapResource, DerivativesInMeshAndAmplificationShaders or WaveMMATier must expose shader model 6.6.` |
| 2 | 最高档低于 6.7 | 1079 的 `AdvancedTextureOpsSupported` | `Drivers that support AdvancedTextureOpsSupported must expose shader model 6.7.` |
| 3 | 最高档低于 6.7 | 1079 的 `WriteableMSAATexturesSupported` | `Drivers that support WriteableMSAATexturesSupported must expose shader model 6.7.` |
| 4 | 最高档低于 6.5 | 1006 的 `RaytracingTier` 大于 10（1.0） | `Drivers that support raytracing tier 1.1 must expose shader model 6.5.` |
| 5 | 最高档低于 6.5 | 1006 的 `SamplerFeedbackTier` 大于 0 | `Drivers that support sampler feedback tier 1.0 must expose shader model 6.5.` |
| 6 | 最高档低于 6.5 | 1006 的 `MeshShaderTier` 大于 0 | `Drivers that support mesh shader 1.0 must expose shader model 6.5.` |
| 7 | 最高档低于 6.4 | 1006 的 `VariableShadingRateTier` 大于 1 | `Drivers that support variable shading rate tier 2+ must expose shader model 6.4.` |
| 8 | 最高档低于 6.3 | 1006 的 `RaytracingTier` 不为 0 | `Drivers that support raytracing must expose shader model 6.3.` |
| 9 | 最高档低于 6.2 | 1004 的 `Native16BitOps` | `Drivers that support Native16BitOps must expose shader model 6.2.` |
| 10 | 最高档低于 6.1 | 1006 的 `ViewInstancingTier` 不小于 1 | `Drivers that support D3D12DDI_VIEW_INSTANCING_TIER_1 or greater must expose shader model 6.1.` |
| 11 | 最高档低于 6.1 | 1006 的 `BarycentricsSupported` | `Drivers that report BarycentricsSupported = TRUE must expose shader model 6.1.` |

最高档低于 6.6 时，1004 的 `AtomicInt64OnDescriptorHeapResource` 不报错，运行时直接把它清零；这一项不进入上面的第 1 条判定，虽然它出现在校验串原文里。驱动在 1012 里列出相应的 `*_EXPERIMENTAL_*` 档位时，运行时对其它几项走静默清零分支；本驱动只列 `*_RELEASE_*`，因此违反时走校验串与 `0x887A0020` 分支。实验档位的取值与各层级枚举见 WDK [SDK: um/d3d12umddi.h:3481-3499、:7685-7687、:8459-8460、:9355-9363、:10437-10438]。

开发板实测的失败回答是：1004 的 `Native16BitOps=TRUE AtomicInt64OnGroupShared=TRUE`，1012 列出 5.1 与 6.0～6.5 共七项；1005 的回答之后紧接 `pfnDestroyDevice`，`D3D12CreateDevice` 回 `0x887a0020`。按 x64 反汇编，唯一违反的是第 1 条的组共享 64 位原子；`Native16BitOps` 所要的 6.2 已满足，1006 与 1079 的上述字段都为 0。开发板上 ARM64 版 10.0.26100.9457 的失败位置与这次调用相同，但两条运行时是否完全一致仍为 [推断]。

### 候选原因与出处

| # | 候选原因 | 出处 | 复核结论 |
|---|---|---|---|
| 1 | 6.5 下 1004 的 `AtomicInt64OnGroupShared` 为真 | x64 反汇编：核对函数判上表第 1 条的字段并引用其校验串，以 `0x887A0020` 终止；字段位移 [SDK: um/d3d12umddi.h:10516-10534]；"All are optional in Shader Model 6.6." [参考: ext-src/DirectX-Specs/d3d/HLSL_SM_6_6_Int64_and_Float_Atomics.md:558-563] | 已确定（x64 运行时） |
| 2 | `Native16BitOps` 要 6.2 | 同一核对函数的第 9 条判定与校验串 | 已排除：最高档 6.5 满足 |
| 3 | 1012 列表的三条核对 | 运行时核对 1012 列表的函数与它的三条校验串；取值 [SDK: um/d3d12umddi.h:3480-3498] | 已排除：运行时越过 1012 进入取表 |
| 4 | 1004 波宽的三条核对：下限不小于 4、下限不大于上限、总数不小于上限 | x64 反汇编：在 1004 的回答之后立即核对，不在 1005 之后 | 已排除：实测为 16、16、64 |
| 5 | 视图号、重心坐标、光线追踪、可变速率着色、网格着色器、采样器反馈、高级纹理操作、可写 MSAA 纹理的最低档 | 上表第 2～8、10、11 条及相应校验串 | 已排除：本驱动这些字段都为 0 |
| 6 | 报 6.1～6.5 要求某个 DDI 版本 | 取 1004 的函数只按 DDI 版本选择结构大小；核对 1012 列表的函数里有一处 1012 的版本门槛；两个函数没有按 DDI 版本限制档位的核对，其余代码也没有这类核对 | 未查到这种限制 |
| 7 | 报 6.x 要求某些函数表项不为空 | 上述两个函数没有这类核对；运行时的 "Driver set pfn… to NULL" 一类校验串在别处；开发板实测四张函数表大小为 992、600、56、32，与基线相同 | 未查到；已越过取表 |
| 8 | vkd3d-proton 的填法 | `AtomicInt64OnGroupSharedSupported` 只看 `shaderSharedInt64Atomics`，不看最高档；网格导数另看最高档 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9500-9509] | 解释旧回答为什么为真；它自己代替运行时，不经过 `D3D12Core.dll` 的核对 |
| 9 | 开发板上 ARM64 运行时与 x64 版一致 | 失败位置相同；开发板上没有调试层，ARM64 版未反汇编 | 仍为 [推断]，由诊断开关 A/B 确认 |

### 现装运行时识别 6.9 正式版的范围

开发板现装的 ARM64 `D3D12Core.dll` 10.0.26100.9457 的静态反汇编给出两条事实：

- 运行时内置一张 78 项的 DDI 版本表，最高一项是 0118，没有 0119；选档取运行时与驱动都认得的最高一档。因此驱动报告 0118 时运行时认这个接口版本。
- 1012 的核对不认识 6.9 正式版 `0x00060095`：正式版表是 `0x60085`、`0x60075`、`0x60065`、`0x60055`、`0x60045`、`0x60035`、`0x60025`、`0x60015`、`0x60005` 与 `0x50015` 共十项，核对之后把最高档截到 `0x60085`（6.8）；实验档的分支只到 `0x60090`（6.9 实验版）。驱动列出 `0x60095` 时这一项与两个分支都不匹配，被忽略，不报错。

结论：只把驱动升到 0118 并列出 6.9 正式版，6.9 在现装运行时上仍报不出。开发板上验证 6.9 的行为要经 Agility SDK 的应用本地加载新运行时（`ID3D12SDKConfiguration1::CreateDeviceFactory` 从应用目录装载另一份 `D3D12Core.dll`），不装进系统。驱动一侧的截断规则见[着色器模型报告](../../sm6/sm-caps/design.md)。

## 资源绑定层级与功能等级的核对

开发板现装的 ARM64 `D3D12Core.dll` 10.0.26100.9457 的静态反汇编给出两条事实：

- 1006 的层级合法性核对对 `ResourceBindingTier` 只做两件事：小于 1 时写 `Driver filled out an invalid value in D3D12DDI_D3D12_OPTIONS_DATA::ResourceBindingTier.`；不小于 4 时截到 3。没有"层级 3 要求功能等级 11_1"的条件。
- 按功能等级的核对在等级 12_0 及以上要求资源绑定层级至少 2，12_1 及以上要求保守光栅化层级与光栅顺序视图，12_2 要求层级至少 3；11_1 前后没有针对绑定层级的条件。字符串里与 11_1 和绑定层级都有关的只有建管线时的一条 `Shader uses UAV bind slots after the first 8, which are not supported with Resource Binding Tier 1 when Feature Level < D3D_FEATURE_LEVEL_11_1.`，那是着色器使用时的校验，不是能力核对。

因此"资源绑定层级 3 要求功能等级 11_1"这一条按规范判定，不按运行时的核对：驱动把等级报到 11_1 之后按判定回答 3，运行时不会因此拒绝；等级不到 11_1 时回答 2，与运行时的行为一致。判定与理由见[绑定层级 3 与动态资源](../../sm6/binding-tier3/design.md)。

## 行主序纹理与跨适配器纹理

运行时在建设备时核对 1060 的 `SupportsRowMajorTexture` 与内核驱动的能力（x64 版 `D3D12Core.dll` 10.0.26100.9549，电脑上反汇编）：

- 条件：设备等级不低于 `0x9100` 时，运行时以 20 字节查 1060。回答的 `SupportsRowMajorTexture` 非 0，并且内核驱动版本不低于 `KMT_DRIVERVERSION_WDDM_3_0`（3000）[SDK: shared/d3dkmthk.h:1968] 时做下面的查询。
- 查询：以 `KMTQAITYPE_CROSSADAPTERRESOURCE_SUPPORT`（76）查内核 [SDK: shared/d3dkmthk.h:2453]，得到 `D3DKMT_CROSSADAPTERRESOURCE_SUPPORT` 的 `SupportTier` [SDK: shared/d3dkmthk.h:2340-2351]。
- 失败码：`SupportTier` 小于 `D3DKMT_CROSSADAPTERRESOURCE_SUPPORT_TIER_TEXTURE`（2）时，建设备以 `0x887A0020` 失败。
- 校验串原文：`Driver set D3D12DDICAPS_TEXTURE_LAYOUT::SupportsRowMajorTexture but not DXGK_VIDMMCAPS::CrossAdapterResourceTexture.`
- 内核驱动一侧：本项目的内核驱动在 `DXGK_VIDMMCAPS` 里只报 `CrossAdapterResource`（位 4），不报 `CrossAdapterResourceTexture`（位 15）[SDK: shared/d3dkmddi.h:2267][SDK: shared/d3dkmddi.h:2283]。
- 开发板实测：1060 回答 `row_major=TRUE` 时，`RK_D3D12_LEVEL=11_0` 的建设备在 1060 的回答之后立即销毁设备，`D3D12CreateDevice` 回 `0x887a0020`，驱动日志没有拒绝行；两个架构、两个适配器相同。核心级与通用级的建设备不查 1060，没有这一步。
- 本驱动因此在 1000 与 1060 上报 `SupportsRowMajorTexture=FALSE`。内核驱动报跨适配器纹理之后再改回真。跨适配器资源归[资源共享与互操作](../../sharing/README.md)。

## 1082 回答的核对

运行时收下 1082 的回答后立即核对（x64 版 `D3D12Core.dll` 10.0.26100.9549，电脑上反汇编；等级是驱动在 1074 报的等级换算成的 `D3D_FEATURE_LEVEL`）。任一条不成立时建设备以 `0x887A0020` 失败，运行时不调驱动的入口，驱动日志里没有拒绝行：

| 条件 | 适用的驱动等级 | 校验串原文 |
|---|---|---|
| `MaxViewDescriptorHeapSize` 不小于 1000000 | 全部 | `Driver's MaxViewDescriptorHeapSize is too small` |
| `MaxSamplerDescriptorHeapSize` 不小于 4000 | 11_0 及以上 | `Driver's MaxSamplerDescriptorHeapSize is too small` |
| `MaxSamplerDescriptorHeapSizeWithStaticSamplers` 不小于 2048，且不大于 `MaxSamplerDescriptorHeapSize` | 11_0 及以上 | `Driver's MaxSamplerDescriptorHeapSizeWithStaticSamplers is too small or larger than MaxSamplerDescriptorHeapSize` |
| `SupportedSampleCountsWithNoOutputs` 含 1、4、8、16 四个采样数（掩码 `0x1d`） | 11_1 及以上 | `Driver reported insufficient sample counts for no-output rendering` |

- 开发板实测：回答 `samplers=2048 static_samplers=2048 views=1000000 samples_no_out=0` 时，核心级与普通级建出设备；`RK_D3D12_LEVEL=11_0` 的建设备在 1082 的回答之后立即销毁设备，`D3D12CreateDevice` 回 `0x887a0020`，两个架构、两个适配器、请求核心级与普通级四次相同。
- 本驱动因此把采样器堆上限报为 4080，内部绑定布局与建堆上限同步提高（见[能力回答的设计](design.md)的 1082 一节）。
- 开发板实测：报 4080 之后，`RK_D3D12_LEVEL=11_0` 的建设备越过这条核对。运行时接着建一个内部图形管线：先建一个空根签名，再调 `pfnCalcPrivateShaderSize`（着色器种类是顶点着色器）、`pfnCreateVertexShader`，再依次调混合、深度模板、光栅化三种状态的大小与建立入口，最后调 `pfnCreatePipelineState`。这些图形入口由着色器阶段编译、状态对象与图形管线状态三个模块实现（光栅化描述由光栅化模块翻译）：`pfnCalcPrivateShaderSize` 与 `pfnCreateVertexShader` 归阶段编译，混合、深度模板、光栅化三种状态的大小与建立入口归状态对象，`pfnCreatePipelineState` 归图形管线状态。内部图形管线建成，建设备回 `S_OK`；开发板上 `11_0` 的最高功能等级是 `0xb000`，两个架构、两个适配器相同。
- 1082 是 `11_0` 建设备时运行时查询的最后一类。同一函数在它之前的核对（1006 各层级取值的合法性、1012 的着色器模型列表、1004 的波操作通道数、1005、1062、1067、节点映射、1060、1002、1003 的三组子能力、1059）在 `11_0` 的运行里都已通过；在它之后的核对（渲染通道层级与 DDI 表是否一致、1009 的地址位数不为 0、可变速率着色层级与图块大小）与等级无关，核心级的运行里已通过。等级 12_0 及以上另有资源绑定层级 2、平铺资源层级 2 与类型化 UAV 读取附加格式三条要求，12_1 另有保守光栅化层级 1 与光栅顺序视图两条；本驱动报 11_1，这些核对都不施加于本驱动。

## 按功能等级的核对函数

运行时在设备对象填好之后调用一个核对函数，按驱动在 1074 报告的等级核对几项能力。任一条不满足时以 `0x887A0020` 终止建设备，运行时不调驱动的任何入口。

| 适用等级 | 条件 | 校验串原文 |
|---|---|---|
| 12_0 及以上 | 设备对象记录的平铺资源层级不小于 2 | `FL12+ driver incorrectly did not report support for tiled resources tier 2+.` |
| 12_0 及以上 | 设备对象记录的资源绑定层级不小于 2 | `FL12+ driver incorrectly did not report support for resource binding tier 2+.` |
| 12_0 及以上 | 设备对象记录的类型化 UAV 附加格式能力不为 0 | `FL 12+ driver incorrectly does not report support for typed UAV load additional formats.` |
| 12_1 及以上 | 设备对象记录的保守光栅化层级不小于 1 | `FL12.1+ driver incorrectly did not report support for conservative rast tier 1+.` |
| 12_1 及以上 | 设备对象记录的光栅化有序视图能力不为 0 | `FL 12.1+ driver incorrectly did not report support for Raster Order Views (ROVs).` |

- 函数里没有 11_1 的条件。11_1 的必需能力由运行时的用法体现：建内部图形管线、建带几何段或细分段的管线状态、按 1082 的无输出采样数建管线状态。
- 12_2 另有逻辑运算的核对，校验串 `FL12.2+ driver incorrectly did not report support for output merger logic ops`。本驱动不报 12_2。
- 全映像另有两处只在等级不低于 11_1 且 DDI 档不低于 `0x4d` 时进入的分支，用途未查明；两个等级的 `pfnGetCaps` 序列对照见[功能等级 11_1 的测试](../feature-level-11-1/testing.md)。
- 表中三项 12_0 条件对应 1006 的 `TiledResourcesTier`、`ResourceBindingTier` 与 1004 的 `TypedUAVLoadAdditionalFormats`。1007 与 1074 回答的最终等级低于 12_0 时，这些核对不施加。

## 建管线状态时的强制采样数校验

运行时在把图形管线状态交给驱动之前校验 `ForcedSampleCount`，全映像只有这一个校验点。校验串 `Invalid ForcedSampleCount value: %d.  Valid value(s) on this device: 0%s.`。

| 取值 | 合法的条件 | 依据 |
|---|---|---|
| 0 | 一律合法 | — |
| 1 | 线光栅化不是四边形方式（`MultisampleEnable` 为假），或等级不低于 11_1 | `When line rasterization mode is quadrilateral (or MultisampleEnable is TRUE), and the Feature Level is less than D3D_FEATURE_LEVEL_11_1, ForcedSampleCount cannot be 1` |
| 4、8 | 设备对象记录的第一个等级字段不低于 `0xb000` | 调用方按这一比较的结果传参；合法值列表 `, 1, 4, 8` |
| 16 | 设备对象记录的第二个等级字段不低于 `0xb100` | 合法值列表 `, 1, 4, 8, 16` |

- 开发板实测：11_0 设备上 4 与 8 的管线状态交给驱动、16 被拒（`hr=0x80070057`）；驱动日志里 4 与 8 的建成行写 `ForcedSampleCount=4`、`=8`，画面与不强制时相同。这两个等级字段哪个是驱动的最高等级、哪个是建设备时的等级没有判出，两者在 11_0 设备上相同。
- 这一项因此不靠运行时挡：11_0 设备上应用已能建出 4 与 8，驱动必须按取值生效，否则应用看到的画面与不强制时相同。生效的做法见[功能等级 11_1 的设计](../feature-level-11-1/design.md)的"强制采样数"。

### 逻辑运算的校验

混合状态的 `LogicOpEnable` 为真而设备不报逻辑运算时，运行时写 `LogicOpEnable cannot be set true on the current device.`，不调用驱动的建管线状态入口。判定用栈上一个能力字节，它来自 1006 的 `OutputMergerLogicOp`。

开发板实测：1006 报假时，`LogicOpEnable=TRUE` 的管线状态在运行时被拒（`hr=0x80070057`，对象为空），驱动日志没有这一份的混合状态与建管线行；1006 报真之后这一份才能到达驱动。

## 1004 的模板参考值与驱动等级

运行时把 1004 的回答原样存进设备对象（开发板上是 64 字节的 `_0084` 版，`ShaderSpecifiedStencilRef` 在偏移 8 [SDK: um/d3d12umddi.h:10516-10534]），但只在驱动的最高等级不低于 `11_1` 时采用这一位。依据：x64 版 `D3D12Core.dll` 10.0.26100.9549，电脑上反汇编；引号里是运行时的校验信息原文。

- `CheckFeatureSupport` 查 `D3D12_FEATURE_D3D12_OPTIONS` 时，`PSSpecifiedStencilRefSupported` [SDK: um/d3d12.h:2527] 取"驱动等级不低于 `D3D_FEATURE_LEVEL_11_1`（`0xb100`）[SDK: um/d3dcommon.h:104]，且 1004 的 `ShaderSpecifiedStencilRef` 不为 0"。同一结构的 `ROVsSupported` 用同一个等级门槛与 1004 的 `ROVs`；`TypedUAVLoadAdditionalFormats` 的等级门槛是 `11_0`（`0xb000`）[SDK: um/d3dcommon.h:103]。
- 建图形管线状态时，运行时按同一判定核对像素段的着色器需求位：像素段要求 `D3D_SHADER_REQUIRES_STENCIL_REF`（`0x200`）[SDK: um/d3d12shader.h:186] 而判定为假时，写一条校验信息，以 `E_INVALIDARG`（`0x80070057`）返回，驱动的 `pfnCalcPrivatePipelineStateSize` 与 `pfnCreatePipelineState` 不被调用。校验信息原文："Shader uses output Stencil Ref, but the device does not support this. To check for support, check device caps via the CheckFeatureSupport() API"。
- 判定用的等级是驱动在 1074 报的最高等级，不是建设备时请求的等级：电脑上 WARP 的设备按 `11_0` 请求建出，`PSSpecifiedStencilRefSupported` 仍为 1（WARP 的最高等级在 `12_0` 以上），写 `SV_StencilRef` 的管线状态建成。
- 开发板实测：`RK_D3D12_LEVEL=11_0`（1074 回答 `11_0`）时，1004 每次都以 `DataSize=64` 查询、回答 `StencilRef=TRUE`，运行时报 `PSSpecifiedStencilRefSupported=0`；写 `SV_StencilRef` 的管线状态不论带不带深度模板格式，都以 `0x80070057` 被拒、设备不移除，驱动没有收到这两份的建管线调用；同一深度模板格式下写 `SV_Depth` 的管线状态建成。两个架构、两个适配器相同。开发板的运行时是 ARM64 版，没有反汇编，上面的条件与开发板实测相符。
- D3D11 运行时对同名字段用同一个等级门槛（[D3D11 的模板参考值](../../../d3d11/optional/stencil-ref/design.md)的"能力位"）。

本驱动因此不改 1004 的回答：这一位按硬件能力报真，驱动等级报到 `11_1` 及以上时由运行时采用。驱动等级为 `11_0` 时，像素段写模板参考值的管线状态由运行时拒绝，驱动一侧的同项判定（1004 报假时回 `E_NOTIMPL`，见[能力回答的设计](design.md)的"1004 的模板参考值"）走不到。

## 与 WARP 的序列对照

`d3d12probe -warp -device`（包 30.0.1106.2320，`35-d3d12-warp-x64.txt`、`35-d3d12-warp-arm64.txt`）在两个架构上都建出设备（`hr=0x00000000`），但 WARP 的 DDI 调用没有日志来源：`d3d10warp.dll` 不写本驱动的日志，开发板上也没有它的跟踪开关，两份文件里没有 `Type` 序列可对照。能看的只有探针自己的输出，逐项列下：

- `loaded=`：WARP 一次建设备装载 `d3d10warp.dll`、`dxilconv.dll`、`USERENV.dll`、`D3DSCache.dll`、`windows.storage.dll`、`SHCORE.dll`、`shlwapi.dll`，两个架构的列表相同（`dxilconv.dll` 在结束时卸掉）。本驱动的一次建设备在 ARM64 上装载同样的六块（除 `d3d10warp.dll` 换成本驱动的实体），x64 上一块也没有——x64 进程里的运行时在 1002 的核对处退出，没有走到装载自己的着色器转换与缓存组件那一步（见[设备创建与销毁](../device/platform.md)的"x64 比 ARM64 更早销毁设备"）。
- `D12P-FEAT`：运行时对建出的 WARP 设备逐项 `CheckFeatureSupport` 全部成功（`d3d12_options binding=3 tiled=3 heap=2`、`options1 wave_ops=1 lanes=32`、`architecture1 uma=1 cc_uma=1`、`shader_model 0x68`、`root_signature version=0x3` 等）。其中 `shader_model 0x68` 是探针的查询输入值，不是 WARP 的能力：取得这两份输出的探针版本打印的是 `HighestShaderModel` 的输入值。探针现行版本打印运行时写回的值，并在 `requested=` 里另写输入值；开发板上 WARP 的写回值以现行版本的输出为准（见[探针的参考](../../testing/probe-compute/reference.md)的"`-device` 的能力查询"）。其余各项是 WARP 的能力，不是运行时对本驱动的查询；其中 `architecture1` 反映 1002 的 `UMA` 与 `CacheCoherent` 两字段。
- 类型集合的边界从运行时一侧看：开发板上对本驱动查过的 19 类（1074、1006、1077～1081、1013、1087、1088、1004、1012、1005、1062、1067、1002、1003、1059、1082）就是这台运行时在核心级上会查询的全部；回答表里其余的类（1000、1001、1007、1009、1010、1057、1060、1061、1066、1068～1073、1075、1084～1086、1089～1095）在这次运行里一次也没查询。运行时二进制里的查询按协商的 DDI 版本与先收到的回答分派（电脑上 `D3D12Core.dll` 的反汇编：几版 `OPTIONS` 的重查与 1082 都有版本门槛），WARP 被查询了哪些本驱动没被查询的类型，从现有日志判不出来。
- 对照得到的最有用一项在回答的取值上：WARP 的 x64 实体（`d3d10warp.dll` 反汇编）对 1002 回答 `UMA`、`IOCoherent`、`CacheCoherent` 三项全真，与本驱动的假回答正差在 x64 被拒的那一位上；`D12P-FEAT` 的 `architecture1 uma=1 cc_uma=1` 与之相符。

## 对能力回答模块的要求

- 运行时实际查询的类型是 1074、1006、1077～1081、1013、1087、1088、1004（仅核心级）、1012（仅核心级，两次）与取表之后的 1005、1062、1067、1002、1003、1059、1082；回答表收这些类型。
- 每一类按运行时给的 `DataSize` 认版本：开发板上运行时给的大小与回答表列出的大小一致，1004 是 64 字节的 `_0084` 版，1002 与 1003 是 20 字节，1082 是 16 字节。
- 1074 的回答取最终等级与运行时给的等级中较低者；实验开关 `RK_D3D12_LEVEL` 只给出最终等级的上限，见[功能等级 11_1 的设计](../feature-level-11-1/design.md)的"最终等级"。
- 1012 的回答由着色器模型的判定生成（见[着色器模型报告](../../sm6/sm-caps/design.md)）；本节查询表里的 `models=5_1,6_0 count=2` 是仅报告 5.1 与 6.0 的驱动在开发板上的实测，运行时越过 1012 继续查询。运行时要求列表里有 5.1：缺 5.1、个数为 0 或正式版模型跳档时，运行时以 `0x887A0020` 终止建设备（D3D12Core.dll 10.0.26100 中的校验串，原文与三条核对见[能力回答的参考](reference.md)的"开关"一节）。
- 1004、1006 与 1079 的回答必须与 1012 的最高档一起满足"1005 之后的着色器模型一致性核对"。1004 填完后按同一组规则自检；缺省回答中，GPU 支持但最高档不够的字段必须报假，诊断开关强制置真时只写自检原因，不替运行时改回答。
- 取表之后回答为 0 的几类逐字段核查的结论见[能力回答的设计](design.md)的"取表之后查询的六类逐字段核查"：1082 的三个堆上限改了取值、无输出渲染的采样数按架构回答，1003 的行主序子能力按 PanVK 线性图像的对齐回答，其余维持原回答；上板若仍有被拒的，按变体 DLL 逐组排除（见[运行时对设备的调用](../device/platform.md)）。
- 表外类型的答复按[能力回答的参考](reference.md)写。
