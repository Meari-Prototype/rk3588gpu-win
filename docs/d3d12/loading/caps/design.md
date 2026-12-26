# 能力回答的设计

本文件写 `pfnGetCaps` 的分派规则、回答表与等级上限。日志行与开关的取值见 [reference.md](reference.md)。

## 概述

D3D12 运行时经 `pfnGetCaps` 查询适配器能力，入参是 `D3D12DDIARG_GETCAPS`：类型、`DataSize`、输出缓冲 `pData` 与可选的节点号 `pInfo` [SDK: um/d3d12umddi.h:2611-2620]。类型取值共 49 个，另有 56 个视频能力取值经设备的视频函数表查询 [SDK: um/d3d12umddi.h:94-150、:4328-4389]。

适配器能力的 49 类与视频的 56 类合计 105 类；本模块只回答适配器能力的 49 类。

回答表分成核心表（`d3d12_caps_answers`，`d3d12_caps.c`，37 类）与选项段表（`d3d12_caps_options_answers`，`d3d12_caps_options.c`，8 类）两段，每类一行：类型、可收的各版结构大小、回答函数。适配器能力的 45 类在两段回答表内，`d3d12_caps_find` 依次查表；头文件注明已移到视频能力的 4 类（1058、1063～1065）在分派处回 `E_NOTIMPL`。

## 分派规则

1. `pCaps` 为空：写一行错误行，返回 `E_INVALIDARG`。开关快照为空（没有适配器对象的调用）时，按缺省状态回答：各开关按未设，没有硬件事实，等级上限为缺省的 `11_0`。
2. 已移到视频能力的 4 类：写类型、大小与原因（头文件注明移到 `D3D12DDI_CAPS_TYPE_VIDEO`），返回 `E_NOTIMPL`。这几类不核对大小。
3. 按类型查回答表。表外类型返回 `E_NOTIMPL`，以类型号为原因键只写一次；运行时与微软示例驱动都把这一类当作"驱动不回答"，见 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:394-399]。
4. 只收该类型在回答表里列出的结构大小。同一类型在头文件里有几版结构就收几个大小，按大小认版本。`pData` 为空或 `DataSize` 不是其中任何一版：写类型、实际大小与可收的大小（逗号分隔），返回 `E_INVALIDARG`。`DataSize` 是运行时按它那一版头文件计算出的结构大小，大小不符时按结构写入会越界或写错版本的结构，因此不能截断写入 [推断]。
5. 调用回答函数。每类的回答函数先把 `pData` 按 `DataSize` 清零（带输入的结构先取出输入），再写回答里非零的字段；因此"不支持"的枚举值不需要逐个点名，`0` 就是头文件里的"未定""不支持"。例外：1010、1060 的载荷是 `D3D12DDI_SWIZZLE_PATTERN` 数组，其中的 `0` 是 `D3D12DDI_SP_ROW_MAJOR`，不是"未定"；1092 的结构带两个入参，回答函数不清零，只写输出的 `GuidSupported`。回答函数返回失败（带节点号的类型给了 0 以外的节点、1012 的个数指针为空）时，分派处写一行 `answer failed`（类型、大小与返回值），不写回答行，把失败值返回给运行时。
6. 日志：表外、已移到视频、大小不符与回答失败以"类型号 + 用途后缀"为原因键只写一次（键由 `d3d12_type_key_format` 写进栈上的缓冲，日志模块登记时复制内容）；每类第一次回答写一行关键行（类型、大小、回答摘要）；详细开关打开时每次写一行详细行，提前返回的三种情况在详细行里写出原因。回答摘要写进 512 字节的缓冲（`D3D12_CAPS_SUMMARY_MAX`）：回答函数写到缓冲长度减 1 个字符为止，写满时另写一行截断原因（同一类型只写一次），`pData` 的写入不受影响。

`pInfo` 与结构里的输入字段按三种口径处理：
- 节点号（`pInfo` 或结构里的 `NodeIndex`）：1002、1009、1059、1057、1072、1073。本驱动只有一个节点（节点 0），0 以外的取值写类型与节点号，返回 `E_INVALIDARG`。
- 设备相关布局与交错的下标（`pInfo`）：1010、1060、1061。本驱动报的个数为 0，运行时不会按个数查询；收到带下标的查询时写一行取值，仍按 0 回答，返回值不变。1003 的 `pInfo` 是 {布局, 功能单元}，回答行主序的子能力（见回答表的 1003 一行）。
- 其余输入（矩阵乘加的输入数据类型与 M、N、放置资源的格式与内存池、元命令的 GUID）：先取出输入写进关键行的摘要，再按 0 回答。

各版结构都以后一版追加字段的方式扩展，回答函数写的字段在前几版里的位移不变；`d3d12_caps.c` 用编译期断言核对这些位移，头文件改顺序时编译失败。

### 回答摘要的长度与截断检测

回答摘要写进 512 字节的缓冲（`D3D12_CAPS_SUMMARY_MAX`，`d3d12_caps_get` 的局部数组）。最长的是 1006 的 0089 版：开发板的缺省状态（架构 10、开关都未设、等级 11_1）下约 490 字节，各项都取最长的写法时 503 字节，末尾几项是 `OutputMergerLogicOp`、`DepthBoundsTest`、`BarycentricsSupported`、`RaytracingTier` 与 `MeshShaderTier`（各项的次序见 [reference.md](reference.md) 的"日志行"）；其次是 1004 的 0084 版，最长 240 字节。512 字节加上 `pfnGetCaps: Type=<类型号> DataSize=<字节数> answer=` 一行约 45 个字符，仍在日志正文上限 `D3D12_LOG_BODY_MAX`（992）之内。

回答函数把缓冲写满时（摘要长度等于缓冲长度减 1），分派处另写一行截断原因，写出类型、`DataSize` 与缓冲长度，同一类型只写一次；`pData` 的回答不受影响。单测把缓冲长度临时设小，确认这一行出现，并确认全部类型的各版 `DataSize` 下都不出现。长度恰好等于缓冲长度减 1 的摘要也会写这一行，这是检测方式的代价，不影响回答。

## 回答表

共 49 类，下表一行一类。

| 类型（取值） | 收的结构与大小 | 回答 | 依据 | 以后改这一行回答的模块文档号 |
|---|---|---|---|---|
| `D3D12DDICAPS_TYPE_TEXTURE_LAYOUT`（1000） | `D3D12DDI_TEXTURE_LAYOUT_CAPS` 12 字节与 `_0001` 16 字节 [SDK: um/d3d12umddi.h:166-176、:2696-2708] | 全为 0：设备相关布局的个数为 0、交错个数为 0，64KB 标准交错为假；`_0001` 版的行主序纹理为假（第一版没有这一字段） | 本驱动没有设备相关的布局。行主序纹理报假：这一位为真时运行时要求内核驱动报跨适配器纹理，本项目的内核驱动不报，报真时 11_0 等级的建设备失败（[platform.md](platform.md) 的"行主序纹理与跨适配器纹理"）。见 [CPU 访问纹理](../../textures/texture-cpu-access/design.md) 的"设备能力的 1000、1003 与 1060" | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_SWIZZLE_PATTERN`（1001） | `D3D12DDI_SWIZZLE_PATTERN_DESC_0003` 100 字节与 `_0004` 104 字节 [SDK: um/d3d12umddi.h:206-248] | 交错图案描述全为 0 | 交错图案只属于设备相关布局，个数报 0，运行时不会按个数查询；行主序不作为交错图案回答 | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_MEMORY_ARCHITECTURE`（1002） | `D3D12DDI_MEMORY_ARCHITECTURE_CAPS` 12 字节与 `_0041` 20 字节 [SDK: um/d3d12umddi.h:158-164、:6807-6814]；`*pInfo` 是节点号 | `UMA=TRUE`，`CacheCoherent` 为假，两个序列化层级为 0；`IOCoherent` 按实体架构：arm64 实体为假（照硬件），x86/amd64 实体为真（运行时的要求，回答时写一行原因）；节点号只收 0 | IOCoherent 两支的依据见"取表之后查询的六类逐字段核查"的 1002 一节 | 本模块（`D12-LOAD-CAPS`） |
| `D3D12DDICAPS_TYPE_TEXTURE_LAYOUT_SETS`（1003） | `D3D12DDI_ROW_MAJOR_LAYOUT_CAPS` 20 字节；`pInfo` 是 {`D3D12DDI_TL_ROW_MAJOR`, `D3D12DDI_FUNCTIONAL_UNIT`} 两个 UINT [SDK: um/d3d12umddi.h:268-292] | 两组 `SubCaps` 的 `MaxElementSize=16`、`BaseOffsetAlignment=64`、`PitchAlignment=64`、`DepthPitchAlignment=64`，`Flags=NONE`；`pInfo` 为空、布局不是行主序或功能单元超出枚举时写一行取值，回答不变 | 取值来自 PanVK 线性图像的行距、片距与子资源偏移对齐，见 [CPU 访问纹理](../../textures/texture-cpu-access/design.md) 的"行主序描述" | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_SHADER`（1004） | `D3D12DDI_SHADER_CAPS_0003`、`_0012`、`_0015`、`_0042`、`_0082`、`_0084`，20、36、40、44、60、64 字节 [SDK: um/d3d12umddi.h:2907-2914、:3515-3526、:4036-4048、:6843-6856、:10442-10459、:10516-10534] | 最低精度 16 位、模板参考值为真、类型化 UAV 的附加格式为真、波操作与 64 位整数为真、波宽下限与上限都是 16、总通道数 64；原生 16 位按判定与三项特性回答（运行时要 6.2）；组共享、类型化资源与描述符堆资源的 64 位原子在 GPU 支持且报出的最高档不低于 6.6 时回答真，本驱动三项都为真；网格与放大着色器的导数按网格层级、最高档不低于 6.6 与 PanVK 的 `meshAndTaskShaderDerivatives` 回答，网格特性可用的适配器上为真，波矩阵乘为不支持 | 见"着色器能力（1004）的逐字段取值"与"1004 与 1006 的两项能力" | [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）；网格能力见[网格与放大着色器](../../advanced/mesh-shaders/reference.md)（`D12-ADV-MESH`） |
| `D3D12DDICAPS_TYPE_ARCHITECTURE_INFO`（1005） | `D3D12DDI_ARCHITECTURE_INFO_DATA`，4 字节 [SDK: um/d3d12umddi.h:2917-2920] | `TileBasedDeferredRenderer=TRUE` | Mali-G610 是分块延迟渲染 [推断]；渲染目标的约束见[渲染目标](../../render-targets/README.md) | 本模块（`D12-LOAD-CAPS`） |
| `D3D12DDICAPS_TYPE_D3D12_OPTIONS`（1006） | `D3D12DDI_D3D12_OPTIONS_DATA_0003`～`_0089` 十七版，28、32、36、40、44、52、60、64、68、72、92、100、104、108、116、120、124 字节 [SDK: um/d3d12umddi.h:741-750、:11079-11112] | 内部设备启用 `nullDescriptor` 时 `ResourceBindingTier=2`，未启用时回答 1 并写一行原因；层级 3 另按驱动等级与 PanVK 报告的描述符特性、三项每阶段上限判定，等级与其余条件都满足时报 3；等级被开关截断到 11_1 以下时报 2 并写一行原因，第一条不满足的是 `featureLevel 11_1`；`ResourceHeapTier=2`；`CrossNodeSharingTier` 显式回答 0（`NOT_SUPPORTED`）并第一次写一行原因 `pfnGetCaps: Type=1006 CrossNodeSharingTier=0 (NOT_SUPPORTED): this adapter has one node`；含 `CopyQueueTimestampQueriesSupported` 字段的版本（0031 及以后）按驱动等级回答：11_0 报真（[时间戳查询](../../commands/timestamp-queries/README.md)已实现），核心级与普通级报假并写一行原因 `pfnGetCaps: Type=1006 CopyQueueTimestampQueriesSupported=FALSE: driver level <等级>: …`（运行时在这两个等级的设备上不让建 `COPY_QUEUE_TIMESTAMP` 堆，见[时间戳查询的设计](../../commands/timestamp-queries/design.md)的"本驱动收哪些查询堆"），回答行相应写 `CopyQueueTimestampQueriesSupported=TRUE` 或 `=FALSE`；含 `WriteBufferImmediateQueueFlags` 字段的版本（0032 及以后）报 3D、COMPUTE、COPY 三位（0x7，[缓冲拷贝与立即写入](../../commands/buffer-copy/README.md)已实现），另按三类视频的"已实现"常量各报一位：`VIDEO_DECODE` 0x10、`VIDEO_PROCESS` 0x20、`VIDEO_ENCODE` 0x40 [SDK: um/d3d12umddi.h:1438-1445]，三类都已实现时共报 0x77，某一类未实现时不报它的位并第一次写一行原因（见[视频辅助命令](../../../video/d3d12-video/aux-commands/design.md)的"立即写入"）；含 `BackgroundProcessingSupported` 字段的版本（0062 及以后，92 字节及以上）报真；含 `EnhancedBarriersSupported` 字段的版本（0089，124 字节）报真并写一行说明，更小的 `DataSize` 不写这一字段；`VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation` 在架构号 10 且 `RK_VK_GS` 不为 `"0"` 时为真，判据与 PanVK 报 `shaderOutputViewportIndex`、`shaderOutputLayer` 相同，为假时按依据写一行原因；`OutputMergerLogicOp` 在架构号 10 时为真（PanVK 的 v10 物理设备报 `logicOp`，内部设备按它启用同名特性），没有硬件事实或其它架构为假，两种依据各写一行原因、报真时写一行说明，不受几何着色器开关影响，建设备之后按设备的 `gfx_caps.logic_op` 核对一次（见"1004 与 1006 的两项能力"的"1006 的逻辑运算"）；含 `DepthBoundsTestSupported` 字段的版本（`_0025`，32 字节起）报真并第一次写一行说明；含 `SamplerFeedbackTier` 字段的版本（`_0073`，100 字节起）按 64 位整数、最高着色器模型与可编程采样位置层级判定，本适配器报 0（见"1006 的采样器反馈层级"）；同一版起的 `MeshShaderTier` 按架构号 10、几何与网格两个开关、最高着色器模型不低于 6.5 回答 10 或 0，为 0 时按依据写一行原因（见[网格与放大着色器](../../advanced/mesh-shaders/reference.md)）；`MeshShaderSupportsFullRangeRenderTargetArrayIndex`（`_0081` 起）随层级与两个层数属性为真，`MeshShaderPerPrimitiveShadingRateSupported`（`_0083` 起）恒假，`MSPrimitivesPipelineStatisticIncludesCulledPrimitives`（`_0086` 起）随层级为真；`TiledResourcesTier` 按平铺资源的层级判定回答、不超过 2，开发板的 Mali-G610 上为 1；`SRVOnlyTiledResourceTier3` 为假（见"1006 的平铺资源层级"）；`BarycentricsSupported` 在架构号 10、12 或 13，`RK_VK_GS` 不为 `"0"` 且报出的最高着色器模型不低于 6.1 时为真，其余情况为假并写一行原因，见"1006 的重心坐标"；`RaytracingTier` 由后端是否报光追管线决定，没有开关：后端报光追管线时回答 11，不报时回答 0 并写一行原因，见"1006 的光线追踪层级"；其余为不支持、0 或假 | 见"1004 与 1006 的两项能力"：层级 2 的留空描述符由 `nullDescriptor` 保证，未启用时回答层级 1。堆层级 2 只要求同一个堆能放缓冲与两类纹理，资源按类别放下的规则满足后报它，见[放置与别名](../../textures/placed-aliasing/design.md) 的"堆层级 2"；跨节点共享见"1006 的跨节点共享层级"；复制队列时间戳与普通时间戳在录制与解析上没有差别（`docs/d3d12/commands/timestamp-queries/design.md`的"本驱动收哪些查询堆"）；立即写入在 3D、计算、复制三类队列上都可用（`docs/d3d12/commands/buffer-copy/design.md`的"立即写入"），在三类视频队列上由视频辅助命令实现（`docs/video/d3d12-video/aux-commands/design.md`的"立即写入"）；`BackgroundProcessingSupported` 由[后台处理](../background/design.md)开放模式入口与运行时工作排队回调；增强屏障的字段位置与理由见"1006 的增强屏障能力位"；视口号与层号输出这一位按适配器的硬件事实回答、建设备后与设备的图形能力核对，见"1006 的视口号与层号输出能力" | 本模块（`D12-LOAD-CAPS`，这一行的两个层级、跨节点共享与视口号输出一位）；`CopyQueueTimestampQueriesSupported` 已由 [时间戳查询](../../commands/timestamp-queries/README.md)（`D12-CMD-TSQ`）改报，`WriteBufferImmediateQueueFlags` 的 0x7 已由 [缓冲拷贝与立即写入](../../commands/buffer-copy/README.md)（`D12-CMD-BCOPY`）改报、视频三位由 [视频辅助命令](../../../video/d3d12-video/aux-commands/README.md)（`VID-D12V-AUX`）改报，`BackgroundProcessingSupported` 已由 [后台处理](../background/README.md)（`D12-LOAD-BGP`）改报，`EnhancedBarriersSupported` 已由 [增强屏障](../../cmd-12x/enhanced-barriers/README.md)（`D12-X12-EBAR`）改报；其余特性随所属模块 |
| `D3D12DDICAPS_TYPE_3DPIPELINESUPPORT`（1007） | `D3D12DDI_3DPIPELINELEVEL`，4 字节 | 最终等级（`1_0_CORE`、`1_0_GENERIC`、`11_0`、`11_1` 或 `12_0`）：逐项判定的最高档、缺省上限 `11_0`、开关 `RK_D3D12_LEVEL` 与两处 `rk_d3d12_fl11_off.txt` 给出的上限、只计算开关的上限，几者取最小，见[功能等级 11_1 的设计](../feature-level-11-1/design.md)的"最终等级" | 头文件注释写明只报最高一级 [SDK: um/d3d12umddi.h:2922-2933]。等级按硬件逐项判定，不按阶段目标写死；11_0 及以上让运行时在建设备期间查询格式与纹理入口、建内部图形管线，见"等级上限" | 本模块（`D12-LOAD-CAPS`）的 1007 一行，判定归[功能等级 11_1](../feature-level-11-1/README.md)（`D12-LOAD-FL111`） |
| `D3D12DDICAPS_TYPE_GPUVA_CAPS`（1009） | `D3D12DDI_GPUVA_CAPS_0004`，4 字节 [SDK: um/d3d12umddi.h:250-257]；`*pInfo` 是节点号 | `MaxGPUVirtualAddressBitsPerResource=32`；节点号只收 0 | PanVK 单个缓冲的上限是 `PANVK_MAX_BUFFER_SIZE`（`UINT32_MAX`），每个逻辑设备的地址堆约 4 GiB（开发板实测长 `0xFE000000`）；报 40 位会让运行时放行按 40 位规划、本驱动无法创建的资源，超限的资源配置回 `E_OUTOFMEMORY` [参考: mesa/src/panfrost/vulkan/panvk_buffer.h:13] | [内存与缓冲资源](../../memory/README.md)（`D12-MEM`） |
| `D3D12DDICAPS_TYPE_TEXTURE_LAYOUT1`（1010） | 6 个 `D3D12DDI_SWIZZLE_PATTERN`，24 字节；`pInfo` 是布局下标 [SDK: um/d3d12umddi.h:178-185] | 数组全为 0；收到下标时写一行取值，仍按 0 回答 | 旧的布局接口按设备相关布局回答；本驱动只有行主序，不在这个数组里 | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_0011_SHADER_MODELS`（1012） | `D3D12DDI_D3D12_SHADER_MODELS_DATA_0011`，16 字节（两个指针）[SDK: um/d3d12umddi.h:3503-3507] | 5.1 与 6.0～6.9 共十一项（第十一项是 `0x00060095`；DDI 构建号不到 118 时截到 6.8，为十项），最高一档按适配器的硬件事实取表值判定，再按本驱动报告的 DDI 构建号截断，逐档列出；先返回个数，再按 `pNumShaderModelsSupported` 给出的容量填 `pShaderModelsSupported`；个数指针为空时返回 `E_INVALIDARG`；没有硬件事实或架构号没有表值时仅列 5.1 与 6.0 并写一行原因 | 判定写全 6.9，本驱动判到 6.9；6.9 正式版要求 DDI 构建号 0118，驱动现报 118，构建号不到时截到 6.8 并写原因；开发板现装的运行时不识别 `0x00060095`，应用得到的最高档仍为 6.8，见[着色器模型报告的设计](../../sm6/sm-caps/design.md)；核心级下运行时把 SM 5.x 转成 DXIL（`docs/d3d12/loading/README.md`） | [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`）、[着色器模型报告](../../sm6/sm-caps/README.md)（`D12-SM6-CAPS`） |
| `D3D12DDICAPS_TYPE_OPTIONS1_0103`（1013） | `D3D12DDI_OPTIONS_DATA_0103`，4 字节 [SDK: um/d3d12umddi.h:12686-12689] | `WorkGraphsTier=0`（不支持） | 等级不要求；工作图不在本驱动的范围 | [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`） |
| `D3D12DDICAPS_TYPE_0030_PROTECTED_RESOURCE_SESSION_SUPPORT`（1057） | `D3D12DDI_PROTECTED_RESOURCE_SESSION_SUPPORT_DATA_0030`，8 字节；`NodeIndex` 是入参 [SDK: um/d3d12umddi.h:13696-13701] | 支持标志为 0（NONE）；节点号只收 0 | 受保护资源会话尚未实现 | [资源共享与互操作](../../sharing/README.md)（`D12-SHR`） |
| `D3D12DDICAPS_TYPE_0030_CRYPTO_SESSION_SUPPORT`（1058） | 不核对大小；头文件的结构是 `D3D12DDI_VIDEO_CRYPTO_SESSION_SUPPORT_DATA_0030` [SDK: um/d3d12umddi.h:13725-13735] | 回 `E_NOTIMPL`，写一行原因 | 头文件注明已移到视频能力 [SDK: um/d3d12umddi.h:112] | [D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`） |
| `D3D12DDICAPS_TYPE_0022_CPU_PAGE_TABLE_FALSE_POSITIVES`（1059） | `D3D12DDI_COMMAND_QUEUE_FLAGS`，4 字节 [SDK: um/d3d12umddi.h:1431-1437]；`*pInfo` 是节点号 | 队列类型标志为 0；节点号只收 0 | 队列类型不过滤 CPU 页表假阳性；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:321-331] 作对照 | [队列与同步](../../queues/README.md)（`D12-QUE`） |
| `D3D12DDICAPS_TYPE_0022_TEXTURE_LAYOUT`（1060） | `D3D12DDI_TEXTURE_LAYOUT_CAPS_0026` 20 字节与 18 个 `D3D12DDI_SWIZZLE_PATTERN` 72 字节 [SDK: um/d3d12umddi.h:4747-4755、:5525-5536] | 结构形式全为 0：设备相关布局与交错个数 0，64KB 标准交错、行主序纹理与可索引的交错图案都为假；数组形式报 0；数组形式收到下标时写一行取值，仍按 0 回答 | 与 1000 的 `_0001` 版同一回答、同一原因。运行时在 11_0 及以上等级建设备时以 20 字节查这一类（开发板实测） | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_0022_SWIZZLE_PATTERN`（1061） | `D3D12DDI_SWIZZLE_PATTERN_DESC_0022` 232 字节；`pInfo` 是交错下标 [SDK: um/d3d12umddi.h:4752-4767] | 全为 0；收到下标时写一行取值，仍按 0 回答 | 与 1001 同一回答：交错个数报 0，行主序不作为交错图案回答 | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_0023_UMD_BASED_COMMAND_QUEUE_PRIORITY`（1062） | `D3D12DDICAPS_UMD_BASED_COMMAND_QUEUE_PRIORITY_DATA_0023`，4 字节 [SDK: um/d3d12umddi.h:5140-5143] | `SupportedQueueFlagsForGlobalRealtimeQueues=0` | 不支持全局实时队列；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:369-376] 作对照 | [队列与同步](../../queues/README.md)（`D12-QUE`） |
| `D3D12DDICAPS_TYPE_0030_CONTENT_PROTECTION_SYSTEM_COUNT`（1063） | 不核对大小；头文件的结构是 `D3D12DDI_VIDEO_CONTENT_PROTECTION_SYSTEM_COUNT_DATA_0030` [SDK: um/d3d12umddi.h:13738-13742] | 回 `E_NOTIMPL`，写一行原因 | 头文件注明已移到视频能力 [SDK: um/d3d12umddi.h:120] | [D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`） |
| `D3D12DDICAPS_TYPE_0030_CONTENT_PROTECTION_SYSTEM_SUPPORT`（1064） | 不核对大小；头文件的结构是 `D3D12DDI_VIDEO_CONTENT_PROTECTION_SYSTEM_SUPPORT_DATA_0030` [SDK: um/d3d12umddi.h:13745-13750] | 回 `E_NOTIMPL`，写一行原因 | 头文件注明已移到视频能力 [SDK: um/d3d12umddi.h:121] | [D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`） |
| `D3D12DDICAPS_TYPE_0030_CRYPTO_SESSION_TRANSFORM_SUPPORT`（1065） | 不核对大小；头文件的结构是 `D3D12DDI_VIDEO_CRYPTO_SESSION_TRANSFORM_SUPPORT_DATA_0030` [SDK: um/d3d12umddi.h:13769-13783] | 回 `E_NOTIMPL`，写一行原因 | 头文件注明已移到视频能力 [SDK: um/d3d12umddi.h:122] | [D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`） |
| `D3D12DDICAPS_TYPE_0033_ADAPTER_COMPUTE_ONLY`（1066） | `BOOL`，4 字节 | `RK_D3D12_COMPUTE_ONLY=1` 时为真，缺省为假 | 头文件没有写这一类的数据结构，按 `BOOL` 处理 [推断]；本适配器是显示适配器，D3D11 图形在它上面可用 | [INF 与用户态驱动注册](../../../install/package/inf/README.md)（`INS-PKG-INF`，变体决定这一项的取值） |
| `D3D12DDICAPS_TYPE_0050_HARDWARE_SCHEDULING_CAPS`（1067） | `D3D12DDICAPS_HARDWARE_SCHEDULING_CAPS_0050`，4 字节 [SDK: um/d3d12umddi.h:7005-7008] | `ComputeQueuesPer3DQueue=0`（不使用调度组） | 不用调度组；[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:387-392] 作对照 | [队列与同步](../../queues/README.md)（`D12-QUE`） |
| `D3D12DDICAPS_TYPE_QUERY_META_COMMAND_CAPS_0061`（1068） | `D3D12DDICAPS_QUERY_META_COMMAND_CAPS_0061` 48 字节；`CommandId` 与输入、输出数据的指针与大小是入参 [SDK: um/d3d12umddi.h:17859-17866] | 输出数据的指针与大小为 0；`CommandId` 写进关键行 | 元命令尚未实现 | [查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`） |
| `D3D12DDICAPS_TYPE_EXECUTECOMMANDLISTS_PARALLELISM`（1069） | `BOOL`，4 字节 [SDK: um/d3d12umddi.h:128] | `FALSE`（不支持多条命令列表并行） | 每张列表关闭时在末尾录一条全局屏障（[命令列表](../../commands/command-lists/design.md)的"关闭前的全局屏障"），同一批提交里的列表因此串行 | [命令列表与计算命令](../../commands/README.md)（`D12-CMD`） |
| `D3D12DDICAPS_TYPE_SAMPLER_FEEDBACK_0073`（1070） | `D3D12DDI_SAMPLER_FEEDBACK_TIER`，4 字节 [SDK: um/d3d12umddi.h:9359-9364] | `SamplerFeedbackTier=0`（`NOT_SUPPORTED`）：本适配器的可编程采样位置层级为 0，运行时拦下 `ResolveSubresourceRegion`，反馈图无法转码；后端不报 `shaderInt64` 或最高着色器模型低于 6.5 时同样回答 0；各写一行原因。三条都不成立时回答 90（`TIER_0_9`） | 头文件对这一类只给枚举 `D3D12DDI_SAMPLER_FEEDBACK_TIER`，没有写 `pData` 的结构，按该枚举（4 字节）处理 [推断]；判定与 1006 的同一字段共用，见"1006 的采样器反馈层级" | [采样器反馈](../../advanced/sampler-feedback/README.md)（`D12-ADV-SFB`） |
| `D3D12DDICAPS_TYPE_0073_SUPPORT_BATCHED_MARKERS`（1071） | `BOOL`，4 字节 [SDK: um/d3d12umddi.h:131] | 按判定回答：开关 `RK_D3D12_MARKERS` 打开且内核 VERSION 载荷置历史缓冲能力位时输出 `TRUE`（摘要 `SupportedBatchedMarkers=TRUE`），否则 `FALSE`。判定是 `d3d12_caps_batched_markers`（见"等级上限"一节） | 命令列表按同一判定建不建历史缓冲并记标记；提交一侧按批量标记模式交历史缓冲与标记数据（[ETW 标记的参考](../../integration/etw-markers/reference.md)）。`DataSize` 不是 4 时按大小规则回 `E_INVALIDARG` | [命令列表与计算命令](../../commands/README.md)（`D12-CMD`） |
| `D3D12DDICAPS_TYPE_0074_PROTECTED_RESOURCE_SESSION_TYPE_COUNT`（1072） | `D3D12DDI_PROTECTED_RESOURCE_SESSION_TYPE_COUNT_DATA_0074`，8 字节；`NodeIndex` 是入参 [SDK: um/d3d12umddi.h:13867-13872] | 类型的个数为 0；节点号只收 0 | 受保护资源会话尚未实现 | [资源共享与互操作](../../sharing/README.md)（`D12-SHR`） |
| `D3D12DDICAPS_TYPE_0074_PROTECTED_RESOURCE_SESSION_TYPES`（1073） | `D3D12DDI_PROTECTED_RESOURCE_SESSION_TYPES_DATA_0074`，16 字节；`NodeIndex` 与数组容量 `Count` 是入参 [SDK: um/d3d12umddi.h:13874-13880] | 一个类型也不写，`Count` 与数组指针随清零归 0；节点号只收 0 | 受保护资源会话尚未实现 | [资源共享与互操作](../../sharing/README.md)（`D12-SHR`） |
| `D3D12DDICAPS_TYPE_0081_3DPIPELINESUPPORT1`（1074） | `D3D12DDI_3DPIPELINESUPPORT1_DATA_0081`，8 字节；输入字段 `HighestRuntimeSupportedFeatureLevel` | 输出字段 `MaximumDriverSupportedFeatureLevel` 取最终等级与输入等级中较低者；输入不是头文件中的取值时按最终等级回答并写一行取值 | [SDK: um/d3d12umddi.h:10415-10420]；取较低者 [推断]。最终等级的取法见[功能等级 11_1 的设计](../feature-level-11-1/design.md)的"最终等级" | 本模块（`D12-LOAD-CAPS`）的 1074 一行，判定归[功能等级 11_1](../feature-level-11-1/README.md)（`D12-LOAD-FL111`） |
| `D3D12DDICAPS_TYPE_0103_WAVE_MMA`（1075） | `D3D12DDI_WAVE_MMA_DATA_0103`，32 字节；输入数据类型与 M、N 维度是入参 [SDK: um/d3d12umddi.h:12713-12726] | `Supported=FALSE`，K、累加类型与波宽上下限为 0；入参写进关键行 | 着色器模块尚未实现 | [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0090`（1077） | `D3D12DDI_OPTIONS_DATA_0090`，4 字节 [SDK: um/d3d12umddi.h:11127-11136] | `RelaxedFormatCastingSupported` 为真 | 等级不要求；可转换格式的列表已实现，见[可转换格式列表](../../textures/relaxed-cast/design.md)；1077 与 1079 的高级纹理操作共用一处判断 | 本模块（`D12-LOAD-CAPS`）的 1077 一行，列表归[可转换格式列表](../../textures/relaxed-cast/README.md)（`D12-TEX-CAST`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0091`（1078） | `D3D12DDI_OPTIONS_DATA_0091`，16 字节（四个 `BOOL`）[SDK: um/d3d12umddi.h:11143-11152] | 四个 `BOOL` 全为假 | 等级不要求；所属特性尚未实现 | [高级能力与不支持项](../../advanced/README.md)（`D12-ADV`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0093`（1079） | `D3D12DDI_OPTIONS_DATA_0093`，8 字节（两个 `BOOL`）[SDK: um/d3d12umddi.h:11254-11263] | `AdvancedTextureOpsSupported` 为真；`WriteableMSAATexturesSupported` 为真 | 最高档不低于 6.7 时才可能为真；高级纹理操作还要求 `maintenance8` 与 1077 的可转换格式，三项都满足；可写多重采样纹理还要求存储图像采样数覆盖彩色图像采样数，v10 上两组都是 1 倍与 4 倍 | [SM 6.7](../../sm6/sm67/reference.md)，可转换格式的前提归[可转换格式列表](../../textures/relaxed-cast/README.md)（`D12-TEX-CAST`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0098`（1080） | `D3D12DDI_OPTIONS_DATA_0098`，4 字节 [SDK: um/d3d12umddi.h:11906-11909] | `L1MemoryFullyCpuAccessible=TRUE` | 这一位是运行时判断当前设备能不能建 GPU 上传堆的依据，集成显卡上恒为真 [参考: ext-src/DirectX-Specs/d3d/D3D12GPUUploadHeaps.md:98-105]。本适配器报 UMA 为真、缓存一致为假，运行时把 GPU 上传堆换算成 L0、写合并的堆，与上传堆同形 [参考: ext-src/DirectX-Specs/d3d/D3D12GPUUploadHeaps.md:70-79]；本驱动的堆都能 CPU 映射、都有 GPU 地址（与 1081 同一理由）。开发者模式由运行时核对，驱动不读 [参考: ext-src/DirectX-Specs/d3d/D3D12GPUUploadHeaps.md:96] | [GPU 上传堆](../../memory/gpu-upload/README.md)（`D12-MEM`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0101`（1081） | `D3D12DDI_OPTIONS_DATA_0101`，4 字节 [SDK: um/d3d12umddi.h:12464-12468] | `ComputeOnlyCustomHeapSupported=TRUE` | 运行时只在驱动的最高等级是核心级或普通级时查询这一类。报假时，核心级设备上默认堆以外的缓冲（上传堆、回读堆、自定义堆）在运行时里没有 GPU 地址，也不能建 SRV 与 UAV；本驱动的堆不分种类，都有 GPU 地址（[缓冲资源](../../memory/buffers/design.md)的"地址怎样交给运行时"） | [内存与缓冲资源](../../memory/README.md)（`D12-MEM`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0102`（1082） | `D3D12DDI_OPTIONS_DATA_0102`，16 字节（四个 `UINT`）[SDK: um/d3d12umddi.h:12477-12484] | `MaxSamplerDescriptorHeapSize=4080`、`MaxSamplerDescriptorHeapSizeWithStaticSamplers=2048`、`MaxViewDescriptorHeapSize=1000000`，`SupportedSampleCountsWithNoOutputs` 按适配器的架构号回答：架构 10 为 `0x1d`，其它架构为 0 并写一行原因；三个等级回答相同 | 见"取表之后查询的六类逐字段核查"。三个堆上限取 `d3d12_bind_layout.h` 的 `D3D12_BIND_MAX_SHADER_VISIBLE_SAMPLERS`（4080）、`D3D12_BIND_MAX_SHADER_VISIBLE_SAMPLERS_WITH_STATIC`（2048）与 `D3D12_BIND_MAX_SHADER_VISIBLE_VIEWS`（1000000），与内部绑定布局的个数、描述符堆的建堆上限是同一组常量 | [高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）；描述符堆的容量归 [描述符与根签名](../../binding/README.md)（`D12-BIND`） |
| `D3D12DDI_FEATURE_D3D12_PREDICATION_106`（1084） | `D3D12DDI_FEATURE_DATA_PREDICATION_106`，4 字节 [SDK: um/d3d12umddi.h:12746-12749] | `Supported=FALSE` | 预测尚未实现 | [查询、预测与间接绘制](../../queries-indirect/README.md)（`D12-QRY`） |
| `D3D12DDI_FEATURE_PLACED_RESOURCE_SUPPORT_INFO_106`（1085） | `D3D12DDI_FEATURE_DATA_PLACED_RESOURCE_SUPPORT_INFO_106`，28 字节；格式、资源类型、内存池、CPU 页属性与两个节点掩码是入参 [SDK: um/d3d12umddi.h:12751-12760] | `Supported=FALSE`；入参写进关键行 | 这一类是 `1_0_GENERIC` 等级的可选特性查询 [SDK: um/d3d12umddi.h:12740-12741]，按入参回答能否在给定堆属性上放置该格式的资源 [推断]。本驱动不按入参逐项判定，一律回答不支持（`d3d12_caps.c` 的 `caps_placed_resource`）。平铺与保留资源已实现，层级由 1006 的 `TiledResourcesTier` 回答，不经这一类 | [平铺与保留资源](../../tiled/README.md)（`D12-TILE`） |
| `D3D12DDI_FEATURE_HARDWARE_COPY_106`（1086） | `D3D12DDI_FEATURE_DATA_HARDWARE_COPY_106`，4 字节 [SDK: um/d3d12umddi.h:12762-12765] | `Supported=FALSE` | 硬件复制尚未实现 | [绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0109`（1087） | `D3D12DDI_OPTIONS_DATA_0109`，4 字节 [SDK: um/d3d12umddi.h:13407-13411] | `RecreateAtTier=1`（`TIER_1`） | 堆与缓冲按资源描述的 `CreateAtVirtualAddress` 建在给定的 GPU 地址上，纹理带非 0 地址时拒绝。运行时的门槛是 DDI 0111：运行时选 0110 时由运行时自己按 0 回答应用 | [抓帧与回放的驱动支持](../../integration/capture-replay/README.md)（`D12-INTG-TOOL`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0110`（1088） | `D3D12DDI_OPTIONS_DATA_0110`，4 字节 [SDK: um/d3d12umddi.h:13666-13669] | `ExecuteIndirectTier=D3D12DDI_EXECUTE_INDIRECT_TIER_1_1`（11） | 层级 1.0 含根常量、三种根视图、顶点与索引缓冲这些状态参数，1.1 在 1.0 之上只多出递增常量一项；两类签名都已执行，逐条展开成间接绘制或间接派发（[间接执行的状态参数](../../cmd-12x/indirect-state/design.md)、[间接派发](../../commands/dispatch-indirect/design.md)） | [命令列表与计算命令](../../commands/README.md)（`D12-CMD`）、[间接执行的状态参数](../../cmd-12x/indirect-state/README.md)（`D12-X12-ISTAT`） |
| `D3D12DDICAPS_TYPE_TIGHT_ALIGNMENT_TIER_0111`（1089） | `D3D12DDI_TIGHT_ALIGNMENT_TIER_DATA_0111`，4 字节 [SDK: um/d3d12umddi.h:13854-13857] | `SupportTier=1`（`D3D12DDI_TIGHT_ALIGNMENT_TIER_1`） | 紧密对齐已实现：带 `D3D12DDI_RESOURCE_FLAG_0111_USE_TIGHT_ALIGNMENT`（0x8000）的缓冲按 256 字节对齐、分配信息的数据大小等于 `Width`，小纹理按 4 KiB，放置偏移按 256 字节核对；运行时只在驱动报告层级 1 之后才交来这一位 | [紧密放置对齐](../../textures/tight-alignment/README.md)（`D12-TEX-TALN`） |
| `D3D12DDICAPS_TYPE_GUID_TEXTURE_LAYOUT_TIER_0111`（1090） | `D3D12DDI_GUID_TEXTURE_LAYOUT_TIER_DATA_0111`，4 字节 [SDK: um/d3d12umddi.h:13893-13896] | `GuidTextureLayoutTier=0`（`D3D12DDI_GUID_TEXTURE_LAYOUT_TIER_NOT_SUPPORTED`） | GUID 纹理布局不实现：运行时据此不再交 `Layout=D3D12DDI_TL_GUID` 的资源描述，0111 档的三个建资源入口对这类描述写原因拒绝（[版本协商的设计](../versions/design.md)） | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_SHADER_MODEL_6_8_OPTIONS_0110`（1091） | `D3D12DDI_SHADER_MODEL_6_8_OPTIONS_0110`，8 字节（两个 `BOOL`）[SDK: um/d3d12umddi.h:13673-13679] | `ExtendedCommandInfoSupported` 为真；`SampleCmpGradientAndBiasSupported` 为真 | 最高档不低于 6.8 时前者为真；后者另要求 1079 的高级纹理操作为真，1079 的两项已为真 | [SM 6.6～6.8 其它](../../sm6/sm66-68/reference.md)（`D12-SM6-SM66`）、[着色器模型报告](../../sm6/sm-caps/reference.md)（`D12-SM6-CAPS`） |
| `D3D12DDICAPS_TYPE_GUID_TEXTURE_LAYOUT_GUID_SUPPORT_0111`（1092） | `D3D12DDI_GUID_TEXTURE_LAYOUT_GUID_SUPPORT_DATA_0111`（`pCreateResource` 与 `AllowedAccess` 是入参），64 位 16 字节、32 位 12 字节 [SDK: um/d3d12umddi.h:13898-13903] | `GuidSupported=FALSE`；两个入参只读不改（回答只写输出的这一位） | 与 1090 同一决定；1090 报告不支持时运行时不再往下查，这一类的回答是确定答复 | [纹理与格式](../../textures/README.md)（`D12-TEX`） |
| `D3D12DDICAPS_TYPE_0112_NATIVE_FENCE_SUPPORT`（1093） | `D3D12DDICAPS_NATIVE_FENCE_SUPPORT_DATA_0112`，一个输出的 `BOOL`，4 字节 [SDK: um/d3d12umddi.h:14099-14103] | `NativeGpuFenceSupported=FALSE` | 原生栅栏要 GPU 内核驱动支持硬件调度与原生栅栏，本驱动没有实现；0112 档的两个建栅栏入口因此只收监视栅栏，其余类型写原因拒绝（[版本协商的设计](../versions/design.md)的"0112 档的建栅栏入口与 1093"） | [队列与同步](../../queues/README.md)（`D12-QUE`） |
| `D3D12DDI_APPLICATION_SPECIFIC_DRIVER_STATE_113`（1094） | `D3D12DDI_FEATURE_DATA_APPLICATION_SPECIFIC_DRIVER_STATE_113`，一个输出的 `BOOL`，4 字节 [SDK: um/d3d12umddi.h:14351-14354] | `Supported=TRUE` | 0113 档的三个表项交出 48 字节的固定数据块与建设备时定下的状态（[抓帧与回放的驱动支持](../../integration/capture-replay/design.md)的"应用特定驱动状态"）；本驱动不做"应用检测"，数据块不带工作区 | [系统集成与诊断](../../integration/README.md)（`D12-INTG`） |
| `D3D12DDICAPS_TYPE_OPTIONS_0118`（1095） | `D3D12DDI_OPTIONS_DATA_0118`，一个输出的 `BOOL`，4 字节 [SDK: um/d3d12umddi.h:14995-14998] | `ShaderExecutionReorderingActuallyReorders=FALSE` | 本驱动的 GPU 没有着色器执行重排的排序队列，也不支持着色器模型 6.9 一级的这一项；报假后运行时不按重排规划管线 | [高级能力与不支持项](../../advanced/README.md)（`D12-ADV`）；着色器模型 6.9 见 [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`） |

- 原则：已实现的能力按实现回答；等级不要求、所属模块尚未实现的项报告不支持。所属模块实现后，由该模块改这一行回答。不写"临时值"。
- 1088 的取值集合只有 1_0（10）与 1_1（11），没有"不支持"的取值；本驱动报 1_1：1.0 的状态参数（根常量、三种根视图、顶点与索引缓冲）与 1.1 多出的递增常量都已执行，见[间接执行的状态参数](../../cmd-12x/indirect-state/design.md)。

## 着色器能力（1004）的逐字段取值

这一类的回答是公共 API 里着色器相关字段的来源：`MinPrecision`、`Doubles`（`_0015` 起改名 `DoubleOps`）、`ShaderSpecifiedStencilRef`、`TypedUAVLoadAdditionalFormats` 与 `ROVs` 对应 `D3D12_FEATURE_DATA_D3D12_OPTIONS` 的同名项 [SDK: um/d3d12.h:2519-2537]；`WaveOps`、`WaveLaneCountMin`、`WaveLaneCountMax`、`TotalLaneCount` 与 `Int64Ops` 对应 `D3D12_FEATURE_DATA_D3D12_OPTIONS1` 的同名项 [SDK: um/d3d12.h:2539-2547]。公共 API 里的这些项与功能等级 12.0 的要求一起决定运行时是否接受这个设备。

六版结构按后一版追加字段的方式扩展，同名字段在六版里的位移不变。下表逐字段列出取值、报 0 或假是否合法与依据。

| 字段 | 本驱动的取值 | 报 0 或假 | 依据 |
|---|---|---|---|
| `MinPrecision`（位掩码） | `D3D12DDI_SHADER_MIN_PRECISION_16_BIT`（2） | 合法，但与硬件不符 | 枚举只有 NONE、10 位、16 位三档 [SDK: um/d3d12umddi.h:2898-2903]；Mali 支持 16 位浮点最低精度，本项目的 D3D11 驱动对同一颗 GPU 报的就是 16 位 [参考: ../../../d3d-umd/loading/d3d11-1/reference.md:24]。公共 API 的 `MinPrecisionSupport` 是单值枚举，因此只报 16 位，不报 10 位与 16 位同时置位的掩码 |
| `Doubles`（`_0015` 起为 `DoubleOps`） | 假 | 合法 | Mali-G610 没有 FP64 单元 [参考: ../../../d3d11/sm5/bits/README.md:35] |
| `ShaderSpecifiedStencilRef` | 真 | 合法 | 像素着色器的 `SV_StencilRef` 经 `FragStencilRefEXT` 进 Mali 二进制，图形管线状态按同一回答决定写模板参考值的管线能否建成（[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)的"模板输出"）；功能等级 12.0 不要求这一项，报真不与等级冲突。运行时只在驱动的最高等级（1074 的回答）不低于 `11_1` 时采用这一位：等级为 `11_0` 时公共 API 的 `PSSpecifiedStencilRefSupported` 为 0，写 `SV_StencilRef` 的管线状态在调用驱动之前被运行时拒绝（[platform.md](platform.md) 的"1004 的模板参考值与驱动等级"） |
| `TypedUAVLoadAdditionalFormats` | 真 | 合法 | 这一位表示除 3 种必需格式外还能读更多格式。功能等级表把 11_0 与 11_1 的必需格式定为 3 种、可选更多，12_0 的必需格式定为 18 种 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/hardware-feature-levels.md:66]；本驱动报 11_1，报真只说明另外 15 种也能读，属可选能力，不与等级冲突；等级报到 12_0 时这一位正好满足必需值。格式一侧的逐项回答见[格式支持位](../../textures/formats/design.md) |
| `ROVs` | 假 | 合法 | 功能等级 12.1 才要求这一项 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:192]；本驱动报 11_1 |
| `WaveOps` | 真 | 合法 | 波操作在计算阶段可用：GPU 的子组宽是 16，PanVK 报告子组操作覆盖计算与像素两个阶段 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:833-843]；翻译时把子组大小固定为 16。vkd3d-proton 报 SM 6.0 的条件正是子组操作在计算与像素两个阶段 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9790-9823、:9334] |
| `WaveLaneCountMin` | 16 | 不合法 | D3D12 要求的最小波宽是 4 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:194]；本 GPU 的子组宽是 16，PanVK 把它报成子组大小 [参考: mesa/src/mesa-26.0.8/src/panfrost/compiler/pan_compiler.h:365-368、src/panfrost/vulkan/panvk_vX_physical_device.c:825、:939-940] |
| `WaveLaneCountMax` | 16 | 不合法 | 同上 |
| `TotalLaneCount` | 核数乘 16，本板 64 | 不合法 | 处理器里的总通道数是核数乘波宽。核数取打开适配器时从适配器私有信息读到的着色核掩码里为 1 的位数（`d3d12_caps_total_lanes`），本板 4 个着色器核（`shader_present` = `0x50005`）乘 16 得 64 [参考: ../../../external/mali-g610/board.md:13]。没有硬件事实（旧内核，或设备尚未启动）时只能确定至少有一个核，回答 16 并写一行原因 |
| `Int64Ops` | 真 | 合法 | PanVK 报告 `shaderInt64` [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_vX_physical_device.c:304]；翻译库把 64 位整数的加、乘与移位译成 SPIR-V 的 64 位整数指令，语料的 `cs_int64` 编成 Mali 二进制 |
| `Native16BitOps` | 适配器一侧的判定不低于 6.2，且表值的 `shaderFloat16`、`shaderInt16`、`storageBuffer16BitAccess` 都为真时为真；本驱动为真 | 合法 | 三项同时为真是翻译库打开原生 16 位选项的条件；报告支持而翻译库把 16 位运算放宽到 32 位时，16 位运算的语义不合 D3D12，见[16 位与 64 位运算](../../sm6/int64-fp16/design.md)。运行时在最高档低于 6.2 而本字段为真时终止建设备，见[平台规则](platform.md)的"1005 之后的着色器模型一致性核对" |
| `AtomicInt64OnTypedResource` | 适配器表值的 `shaderImageInt64Atomics` 为真，且报出的最高档不低于 6.6 时为真；本驱动为真 | 合法 | PanVK 在第 9 代起报告 `shaderImageInt64Atomics`，内部设备启用它；前端按 `R32G32_UINT` 写描述符，翻译库声明 `R64ui`，见[16 位与 64 位运算](../../sm6/int64-fp16/design.md)。运行时在最高档低于 6.6 而本字段为真时以 `0x887A0020` 终止建设备，见[平台规则](platform.md)的"1005 之后的着色器模型一致性核对"；为假时写一次原因，原因行见[着色器模型报告的参考](../../sm6/sm-caps/reference.md) |
| `AtomicInt64OnGroupShared` | GPU 的 `shaderSharedInt64Atomics` 为真，且报出的最高档不低于 6.6 时为真；本驱动为真 | 合法 | 内部设备启用 `shaderSharedInt64Atomics`；运行时在最高档低于 6.6 而本字段为真时以 `0x887A0020` 终止建设备，见[平台规则](platform.md)的"1005 之后的着色器模型一致性核对"。vkd3d-proton 仅看同一 Vulkan 特性、不看最高档，是因为它不经过 `D3D12Core.dll` 的这条核对，见[16 位与 64 位运算](../../sm6/int64-fp16/design.md) |
| `DerivativesInMeshAndAmplificationShaders` | 网格层级为 10、报出的最高档不低于 6.6 且 PanVK 报 `meshAndTaskShaderDerivatives` 时为真；网格特性可用的适配器上本驱动为真 | 合法 | 网格与放大两段已实现，两段都能用导数；6.6 是运行时建设备的核对要求，条件是[网格与放大着色器](../../advanced/mesh-shaders/reference.md)的两项规则 |
| `WaveMMATier` | `D3D12DDI_WAVE_MMA_TIER_NOT_SUPPORTED`（0） | 合法 | 枚举的 0 是不支持 [SDK: um/d3d12umddi.h:10436-10439]；Mali 没有波矩阵乘指令 |
| `AtomicInt64OnDescriptorHeapResource` | 报出的最高档不低于 6.6 且表值的 `shaderBufferInt64Atomics` 为真时为真；本驱动为真 | 合法 | 这是着色器模型 6.6 的可选能力；vkd3d-proton 按 `shaderBufferInt64Atomics` 填这一位 [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9532-9534]，运行时另按 6.6 的最低档核对，见[16 位与 64 位运算](../../sm6/int64-fp16/design.md) |

回答函数按 `DataSize` 先清零再写非零字段：共同字段里报告为真的三项（最低精度、模板参考值、类型化 UAV 的附加格式）按最小的 0003 版写，波宽字段按 0012 版写，64 位整数一项按 0015 版写，原生 16 位按 0042 版写，组共享的 64 位原子按 0082 版写；更早的版本没有这些字段，都不写。0082 版起波矩阵乘一项总写一条原因行；网格导数为假时另写一条，原因行写出层级、GPU 号与最高档（原文见[着色器模型报告的参考](../../sm6/sm-caps/reference.md)）；类型化资源的 64 位原子为假时（GPU 不支持，或最高档低于 6.6）另写一条，组共享的 64 位原子在 GPU 支持而最高档低于 6.6 时另写一条，诊断开关改写这两项时各写一条；描述符堆资源为假时在 0084 版另写一条，原文见[着色器模型报告的参考](../../sm6/sm-caps/reference.md)。`Native16BitOps` 与 `AtomicInt64OnGroupShared` 取报告给运行时的最高档与适配器表值（`d3d12_sm_answer_native16`、`d3d12_sm_answer_group_shared_int64`），不读设备对象。1004 填完后把实际写入的字段交给 `d3d12_sm_runtime_reject` 自检；1079 的两项取与 1079 回答同一份结果，1006 参与这组规则的字段（视图实例化、重心坐标、光线追踪、网格与采样器反馈层级）不交给这次自检，按 0 计，由 1006 的回答各自按报出的最高档判定。运行时的十一条一致性核对止于 6.8；驱动另做一次 6.9 的必需能力自检：最高档为 6.9 时 `Native16BitOps`、`WaveOps` 与 `Int64Ops` 必须为真，缺一项写一行原因、不改回答，见[着色器模型报告的设计](../../sm6/sm-caps/design.md)。自检不一致只写原因，不改回答，供诊断开关复现运行时拒绝。写到的字段在六版里的位移由编译期断言核对，结构布局若变，编译就失败。

## 取表之后查询的六类逐字段核查

开发板实测运行时在填完四张函数表之后又查了六类能力：1002、1003、1059、1062、1067、1082（次序见[设备创建与销毁](../device/platform.md)）。逐字段核查这六类的全零回答是否合法、是否与硬件相符，结论如下；1082 的三个堆上限改了取值、无输出渲染的采样数按架构回答，1003 的行主序子能力按 PanVK 线性图像的对齐回答，其余维持原回答。

### 1002 `D3D12DDI_MEMORY_ARCHITECTURE_CAPS_0041`（20 字节）

| 字段 | 取值 | 报 0 或假 | 依据 |
|---|---|---|---|
| `UMA` | 真 | 不合法（报假与硬件不符） | GPU 与 CPU 共用 DDR，PanVK 经 pan_kmod 的 WDDM 后端按共享内存报内存类型 |
| `IOCoherent` | arm64 实体为假；x86/amd64 实体为真 | arm64 的假合法，且与硬件相符；x86/amd64 的真与硬件相悖，是运行时的硬性要求 | 硬件：本板 GPU 的 `GPU_COHERENCY_PROTOCOL` 为 31（NONE），GPU 页表遍历不与 CPU 侦听 [参考: ../../../external/mali-g610/paging.md:57-61]。运行时：x86/amd64 版 `D3D12Core.dll`（10.0.26100.9549，电脑上反汇编）收下 1002 后立即核对这一位，UMA 加 `IOCoherent=FALSE` 判 `0x887A0020` 并销毁设备，校验串写明 "on an x86 or amd64 system ... UMA systems must set TRUE, to avoid the runtime flushing the CPU cache manually"；WARP（`d3d10warp.dll` 的 x64 版）对同类回答三项全真。开发板实测：同一个假回答，arm64 实体走到 1003，x64 实体在 1002 之后即被销毁——这条核对只在 x86/amd64 的运行时里生效，见[设备创建与销毁](../device/platform.md)的"x64 比 ARM64 更早销毁设备"。x86/amd64 实体报真时回答函数写一行原因（[参考](reference.md)的日志行表）；运行时在 x86/amd64 上不冲 CPU 缓存，这块硬件需要的缓存维护归本驱动的内存与同步路径（`D12-MEM`、`D12-QUE` 实现时核对） |
| `CacheCoherent` | 假 | 合法，且与硬件相符 | 内核驱动 `GPUMMUCAPS` 报 `CacheCoherentMemorySupported=0`（`_CCA=0`）[参考: ../../../kmd/lifecycle/adapter-caps/reference.md:53] |
| `HeapSerializationTier`、`ResourceSerializationTier` | 0（`_0041_0`） | 合法 | 两个枚举都从 0 起的最底层级 [SDK: um/d3d12umddi.h:6793-6806]；非一致 UMA 上 CPU 与 GPU 的并发访问需要同步，这正是最底层级的语义 [推断] |

### 1003 `D3D12DDI_ROW_MAJOR_LAYOUT_CAPS`（20 字节）

开发板实测运行时建设备时查询一次 1003，`DataSize=20`；`pInfo` 没有记进日志，布局位与功能单元按日志里没有非法取值行推定为 {`D3D12DDI_TL_ROW_MAJOR`, 0} [推断]。结构没有"支持"标志位，`SubCaps` 的四个 `UINT16` 是功能的门槛，`Flags=0` 是 `D3D12DDI_ROW_MAJOR_LAYOUT_FLAG_NONE` [SDK: um/d3d12umddi.h:268-292]：

| 字段 | 取值 | 依据 |
|---|---|---|
| `MaxElementSize` | 16 | 资源格式的最大块字节：BC2、BC3、BC5、BC6H、BC7 的块是 16 字节，R32G32B32A32 的元素也是 16 字节（[纹理资源的块几何](../../textures/texture-resources/design.md)） |
| `BaseOffsetAlignment` | 64 | PanVK 的显式线性布局要求子资源偏移按行距对齐取整 [参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:644-670] |
| `PitchAlignment` | 64 | PanVK 线性图像的行距对齐：`pan_linear_or_tiled_row_align_req` 对 v10 上本驱动支持的格式回答 64（平面 YUV 与 10 位平面格式是例外，本驱动不支持这类格式）[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_layout.h:175-231] |
| `DepthPitchAlignment` | 64 | 片距按同一对齐取整（线性布局的表面字节数是行距乘块行数再按对齐取整）[参考: mesa/src/mesa-26.0.8/src/panfrost/lib/pan_mod.c:617-691] |
| `Flags` | `NONE` | 片距只能是行距乘块行数再按 64 对齐的结果，本驱动不接受更大的片距 |

两组 `SubCaps` 填同一组取值 [推断]：线性布局在三个功能单元上相同，运行时按 `pInfo` 的功能单元取哪一组都得到同一份回答。运行时的行距与片距按这两个对齐计算，与 PanVK 的缺省线性布局相同，行主序描述因此能按应用要求的布局建出（[CPU 访问纹理的设计](../../textures/texture-cpu-access/design.md) 的"行主序描述"）。

`DataSize=20` 是这一类的唯一一版结构。此前回答全 0 的理由（纹理模块尚未实现、布局个数报 0）已不适用：行主序描述按线性建，这一类给出它的行距与片距对齐。行主序纹理是否可用由 1000 与 1060 的 `SupportsRowMajorTexture` 报告，现报假（见回答表的 1000 一行）。

### 1059 `D3D12DDI_COMMAND_QUEUE_FLAGS`（4 字节）

回答是队列类型标志的按位或（头文件注释：`*pInfo` 是节点号，`pData` 是 `D3D12DDI_COMMAND_QUEUE_FLAGS`）[SDK: um/d3d12umddi.h:1431-1437]，语义按"哪些队列类型存在 CPU 页表假阳性"理解 [推断]。0 是 `D3D12DDI_COMMAND_QUEUE_FLAG_NONE`，作为掩码取值合法；本驱动已有直接、计算、复制三类命令队列（队列与同步归 `D12-QUE`），但队列类型不参与 CPU 页表假阳性过滤，报 0 表示没有队列类型需要这项过滤。微软示例驱动报告 `COMMAND_QUEUE_FLAG_COMPUTE` [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:321-331]，它是一个把资源放在 CPU 页表上的软件驱动，与本驱动的 GPU 页表不同。

### 1062 `D3D12DDICAPS_UMD_BASED_COMMAND_QUEUE_PRIORITY_DATA_0023`（4 字节）

唯一字段 `SupportedQueueFlagsForGlobalRealtimeQueues`：支持"全局实时优先级"的队列类型按位或 [SDK: um/d3d12umddi.h:5140-5143]。0 = 没有队列类型支持，作为掩码取值合法；本驱动已有三类命令队列，但所有队列按普通（`MEDIUM`）优先级建：DDI 的创建标志只有全局实时一位，内核对 REALTIME 回 `STATUS_ACCESS_DENIED`，因此没有队列类型支持全局实时优先级。全局实时请求退回 `MEDIUM` 并记一次（见[队列优先级](../../queues/priority/design.md)）。微软示例驱动对同一字段同样报 0（`D3D12DDI_COMMAND_QUEUE_FLAG_NONE`）[参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:323-331]，且它的设备被运行时接受，因此 0 不会单独使建设备失败。

### 1067 `D3D12DDICAPS_HARDWARE_SCHEDULING_CAPS_0050`（4 字节）

唯一字段 `ComputeQueuesPer3DQueue`，头文件字段注释写明"0 表示不使用调度组" [SDK: um/d3d12umddi.h:7005-7008]，取 0 是头文件写明的合法值；本驱动不使用硬件调度组（调度组三项保持桩）。微软示例驱动也报 0 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:387-392]。硬件调度组归内核的硬件调度路径，维持 0。

### 1082 `D3D12DDI_OPTIONS_DATA_0102`（16 字节，四个 `UINT`）

| 字段 | 原回答 | 新取值 | 报 0 | 依据 |
|---|---|---|---|---|
| `SupportedSampleCountsWithNoOutputs` | 0 | 按架构：架构 10 为 `0x1d`，其它架构为 0 并写一行原因 | 架构 10 的 `0x1d` 在 11_1 及以上合法；其它架构的 0 只在等级低于 11_1 时合法 | 无输出渲染的采样数掩码，与 PanVK 在 G610 上报告的 `framebufferNoAttachmentsSampleCounts` 同一取值（1、4、8、16 四位）。运行时在 11_1 及以上要求它含这四个采样数（见 [platform.md](platform.md) 的"1082 回答的核对"）；取值同时用作建管线状态的采样数上限与功能等级判定的 `runtime_1082` 一项，见[功能等级 11_1 的设计](../feature-level-11-1/design.md)的"无附件一路" |
| `MaxSamplerDescriptorHeapSize` | 0 | 4080 | 不合法（与所报能力矛盾） | 运行时在驱动等级为 11_0 及以上时要求不小于 4000，否则建设备回 `0x887A0020`（见 [platform.md](platform.md) 的"1082 回答的核对"）。4080 是 `D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE`（2048）加根签名的静态采样器个数上限（2032，`d3d12_root_signature.h` 的 `D3D12_RSIG_MAX_STATIC_SAMPLERS`）[SDK: um/d3d12.h:1069]；硬件每套的采样器描述符上限是 2^24，PanVK 每套报 2^20 [参考: mesa/src/mesa-26.0.8/src/panfrost/vulkan/panvk_descriptor_set_layout.h:63-68]，内部绑定布局第 1 套按 4080 建出，着色器可见采样器堆建到 4080 个。任一档位的 D3D12 驱动都要支持 2048 个采样器的着色器可见堆（`D3D12_MAX_SHADER_VISIBLE_SAMPLER_HEAP_SIZE`），HLK 核心要求用例按这个大小建堆 [网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/97c9c6c9-d9fb-4173-bdce-a8cda7c416d5]；VulkanOn12（mesa 的 dzn）在驱动不回答这一类时按 2048 作为最后的处理 [参考: mesa/src/mesa-26.0.8/src/microsoft/vulkan/dzn_device.c:440-444]。本驱动报 `ResourceBindingTier=2`，采样器堆容量为 0 与之矛盾 |
| `MaxSamplerDescriptorHeapSizeWithStaticSamplers` | 0 | 2048 | 不合法（同上） | 根签名带静态采样器时的采样器堆上限。运行时在驱动等级为 11_0 及以上时要求它不小于 2048 且不大于 `MaxSamplerDescriptorHeapSize`；2048 是这条判定的下限，dzn 的最后处理也取 2048 [参考: mesa/src/mesa-26.0.8/src/microsoft/vulkan/dzn_device.c:441-443] |
| `MaxViewDescriptorHeapSize` | 0 | 1000000 | 不合法（同上） | 绑定层级 1 的着色器可见视图描述符堆上限是 `D3D12_MAX_SHADER_VISIBLE_DESCRIPTOR_HEAP_SIZE_TIER_1`（1,000,000）；dzn 的最后处理取同一值 [参考: mesa/src/mesa-26.0.8/src/microsoft/vulkan/dzn_device.c:444]，移动 GPU 的实报值也是 1,000,000 [网页: https://d3d12infodb.boolka.dev/ID.html?ID=61] |

三个堆上限与内部绑定布局前两套的个数、描述符堆的建堆上限是同一组常量：`d3d12_bind_layout.h` 的 `D3D12_BIND_MAX_SHADER_VISIBLE_SAMPLERS`（4080）、`D3D12_BIND_MAX_SHADER_VISIBLE_SAMPLERS_WITH_STATIC`（2048）与 `D3D12_BIND_MAX_SHADER_VISIBLE_VIEWS`（1000000）。运行时按它们核对着色器可见堆的大小，报 0 等于声明连一个描述符都放不下，与所报的绑定层级矛盾。

运行时收下 1082 的回答后立即核对，不满足时建设备回 `0x887A0020` 并销毁设备，驱动的入口不被调用。四条判定写成纯函数 `d3d12_caps_options_0102_runtime_reject`（`d3d12_caps_rules.h`）：回答函数填完后按本驱动的等级核一遍，不满足时写一行原因（[reference.md](reference.md) 的"日志行"）；单测用它核对每个等级的回答。判定的原文与依据见 [platform.md](platform.md) 的"1082 回答的核对"。

## 1004 与 1006 的两项能力

### 1004 的模板参考值

1004 的 `ShaderSpecifiedStencilRef` 报真。像素系统值表放行 `SV_StencilRef`，翻译库发内建 `FragStencilRefEXT` 与能力 `StencilExportEXT`，Mali 编译器由 `FRAG_RESULT_STENCIL` 置 `writes_stencil`，绘制一侧按它设 `stencil_from_shader`；这条链路不要求内部设备报出 `VK_EXT_shader_stencil_export`，理由见[像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)的"模板输出"。

能力回答与图形管线状态的组装读同一个查询 `d3d12_caps_shader_stencil_ref_supported`，两处不各写一份判断：回答函数把这一位写进 1004 的结构与摘要串（`StencilRef=TRUE`）；图形管线状态在像素段写模板参考值而 1004 报假时回 `E_NOTIMPL` 并写原因，报真时建成，见[图形 PSO 组装](../../gfx-pipelines/graphics-pso/design.md)的"像素输出选项与片元段摘要"。单测用 `d3d12_caps_set_test_internal_flags` 覆盖报真与报假两态。

回答函数按最小的 0003 版结构写这一位，六版结构里它都在偏移 8（`BOOL`，第 3 个字段）[SDK: um/d3d12umddi.h:2907-2914、:10516-10534]；单测对六版结构（含开发板实测的 `DataSize=64`）逐版核对第 8 字节为 1、第 9～11 字节为 0。

运行时只在驱动的最高等级（1074 的回答）不低于 `11_1` 时采用这一位，见 [platform.md](platform.md) 的"1004 的模板参考值与驱动等级"。驱动等级为 `11_0`（缺省上限，或 `RK_D3D12_LEVEL=11_0`）时，公共 API 的 `PSSpecifiedStencilRefSupported` 为 0，写 `SV_StencilRef` 的管线状态由运行时以 `E_INVALIDARG` 拒绝，驱动收不到这类管线状态；驱动一侧的判定在驱动等级报到 `11_1` 及以上之后才走到。1004 的回答不随驱动等级改：它报的是硬件与编译链路的能力，等级门槛由运行时施加。

### 1006 的逻辑运算

1006 的 `OutputMergerLogicOp` 回答"设备能否在混合阶段做逻辑运算"。功能等级 11_1 把它列为必需能力，12_2 起运行时另核对它。

- 取值规则：适配器的架构号为 10 时为真，否则为假。判据是 PanVK 的 v10 物理设备报 `logicOp`，内部设备按它启用同名特性，混合翻译已映射 16 种逻辑运算。这一位不受几何着色器开关影响，与视口号一位不同。
- 三种依据各写一行：报真时写说明（GPU 号、架构号与 PanVK 的报告）；没有硬件事实（`hw.valid=0`）与架构不是 10 时各写一行原因。原文见 [reference.md](reference.md) 的"日志行"。
- 建设备之后 `d3d12_device.c` 按设备的 `gfx_caps.logic_op` 核对一次，不一致时写一行，不改回答、不让建设备失败（[功能等级 11_1 的设计](../feature-level-11-1/design.md)的"建设备后的核对"）。
- 格式能力一侧另加 `OUTPUT_MERGER_LOGIC_OP` 位：设备的逻辑运算能力为真、格式是纯 UINT 且已报渲染目标时置位。11 种可渲染的 UINT 格式逐个判定，规则见[格式支持位](../../textures/formats/design.md)。
- 运行时的校验：混合状态的 `LogicOpEnable` 为真而这一位为假时，运行时在调用驱动之前以 `E_INVALIDARG` 拒绝管线状态（[platform.md](platform.md) 的"逻辑运算的校验"）。因此回答为真之前，应用设了 `LogicOpEnable` 的管线状态收不到驱动。

### 1006 的资源绑定层级

1006 的 `ResourceBindingTier` 由纯函数判定（`d3d12_caps_rules.h` 的 `d3d12_caps_bind_tier`）：`nullDescriptor` 不满足时回答 1，否则按驱动等级与各项描述符特性、三项每阶段上限判 2 或 3。`ResourceHeapTier` 恒为 2。

| 层级 | 条件 | 本驱动 |
|---|---|---|
| 1 | `nullDescriptor` 不满足 | 未启用空描述符时回答 1，写一行原因 |
| 2 | `nullDescriptor` 满足，层级 3 的任一条不满足 | 等级被开关截断到 11_1 以下时回答 2，第一个不满足的是 `featureLevel 11_1`，写一行原因 |
| 3 | 驱动等级不低于 `11_1`；`mutableDescriptorType`；四类 `UPDATE_AFTER_BIND`；`descriptorBindingPartiallyBound`；三项每阶段上限不小于 1,000,000 | 等级不低于 11_1 且其余五条满足，回答 3 |

- 层级 2 相对层级 1 的差别是：描述符上限按整个着色器可见堆计算，SRV 与采样器堆里由根签名覆盖但未填写的项可以留空，着色器读这些位置要读出 0，而 CBV 与 UAV 堆仍要求全部填写。本驱动的堆下标映射与 1082 的三个堆上限本就按整个堆回答，见[图形资源访问降低](../../gfx-shaders/gfx-lowering/design.md)的"绑定层级 2"。
- 层级 3 另外不要求描述符表覆盖的项全部填写；CBV 与 UAV 的个数是整个堆。规范把层级 3 与功能等级 11_1 绑在一起 [网页: https://learn.microsoft.com/en-us/windows/desktop/direct3d12/hardware-support]。本驱动的功能等级（1074 与 1007）现报 11_1，层级 3 的其余五条也都满足，因此回答 3；开关把等级截断到 11_0 及以下时回答 2，原因行写 `featureLevel 11_1`。层级的判定次序、每阶段上限与理由见[绑定层级 3 与动态资源](../../sm6/binding-tier3/design.md)。
- 留空项读到 0 由内部逻辑设备的 `nullDescriptor` 保证：PanVK 的 `robust_descriptors` 与描述符降低的 `null_descriptor_support` 都取 `dev->vk.enabled_features.nullDescriptor`。内部设备的启用特性表由 `panvk_d3d12_device.c` 的 `panvk_d3d12_internal_enabled_features` 按物理设备报告取交集建立，计算、图形两条编译路径与绘制读同一份 `dev->vk.enabled_features`；PanVK 的物理设备能力报告（`panvk_vX_physical_device.c`）在 `PAN_ARCH >= 10` 时恒报告这一项。
- 三项每阶段上限取 1,048,576（PanVK 的 `1 << 20`），不低于整堆的 1,000,000；判定按不小于整堆取值。

### 为什么按架构号推断

`d3d12_caps_options.c` 的能力回答发生在适配器上：`caps_d3d12_options` 只取得 `D3D12DDIARG_GETCAPS`、适配器保存的快照（打开时读的开关与硬件事实）与几个按需读取的环境变量开关，无法获得设备对象，也就读不到 `dev->vk.enabled_features`。因此判定输入按 GPU 号换算出的架构号取表值：`d3d12_caps_bind_tier_inputs_for_arch` 对架构 10、12、13 填一份 PanVK 物理设备的报告，驱动等级取开关快照。GPU 号取打开适配器时从适配器私有信息读到的硬件事实（[适配器入口](../adapter/design.md)的"适配器私有信息"），本板是 `0xa8670005`。没有硬件事实（旧内核只回 152 字节载荷，或设备尚未启动）时架构不明，按未启用 `nullDescriptor` 回答层级 1，另写一行原因；架构号不在 10、12、13 里时层级 3 不判，按 `nullDescriptor` 回答 1 或 2，并写一行原因。设备一侧的架构函数表按内核设备报的 GPU 号选，不用这份快照。本前端编出的函数表覆盖架构 10、12、13，三者都在 PanVK 恒报告这七项特性的一侧，推断与内部启用特性表的结果一致；两者同源，都是物理设备报告的那几项，架构号是纯函数一侧能取得的等价近似，不是另一份启用特性表。表值等于 PanVK 的实际报告由真后端单测逐字段核对。内部启用特性表若将来关掉某一项而能力回答仍按架构号报层级 2，就会与运行时看到的行为不符，因此回答层级的条件与启用特性表要一起改。

单测用 `d3d12_caps_set_test_internal_flags(0, -1)` 与 `(-1, -1)` 覆盖未启用与启用两态，核对 `ResourceBindingTier=1` 的原因行与 `ResourceBindingTier=2` 的正常回答；驱动代码不调用这个钩子。

### 运行时的核对

运行时对绑定层级的核对：回答小于 1 时写 `Driver filled out an invalid value in D3D12DDI_D3D12_OPTIONS_DATA::ResourceBindingTier.`，不小于 4 时截到 3；没有功能等级条件。等级 12_0 及以上另有资源绑定层级 2、平铺资源层级 2 与类型化 UAV 读取附加格式三条要求，12_1 另有保守光栅化层级 1 与光栅顺序视图，12_2 要求层级至少 3；本驱动报 11_1，低于这些等级，这些核对都不施加于本驱动。开发板现装的 ARM64 `D3D12Core.dll` 10.0.26100.9457 对层级 3 与功能等级 11_1 的关系没有核对（静态反汇编），因此"层级 3 要求 11_1"这一条按规范判定，不按运行时的核对；运行时的其余事实见 [platform.md](platform.md) 的"资源绑定层级与功能等级的核对"。

### 1006 的跨节点共享层级

1006 的 `CrossNodeSharingTier` 显式回答 0（`D3D12DDI_CROSS_NODE_SHARING_TIER_NOT_SUPPORTED`），第一次回答写一行 `pfnGetCaps: Type=1006 CrossNodeSharingTier=0 (NOT_SUPPORTED): this adapter has one node`，摘要里写 `CrossNodeSharingTier=0`。

- 本驱动只有一个节点（`NodeCount=1`），跨节点共享不成立。清零之后这一项本来就是 0，显式写并写一行原因，使开发板日志能按"驱动回答了 0"读，不必对照"驱动没写这一项"的可能。
- 运行时按这一项决定应用能不能建跨节点共享的对象；回答 0 与单节点的形状一致。跨适配器共享（`CrossAdapterRowMajorTextureSupported`）是另一项，回答假，见[共享堆与资源](../../sharing/shared-resources/platform.md)的"运行时与 dwm 的规则"。
- 单测核对 `CrossNodeSharingTier` 为 0、原因行只写一次；摘要串以 `ResourceBindingTier=<1 或 2 或 3> ResourceHeapTier=2 CrossNodeSharingTier=0` 开头。

### 1006 的可编程采样位置层级

1006 的 `ProgrammableSamplePositionsTier` 回答 0（`D3D12DDI_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_NOT_SUPPORTED`），并写一行原因（[reference.md](reference.md) 的"日志行"）。

- 字段的位置：这一项由 0027 版结构引入，在偏移 32（`DataSize=36`）；此后的 0031～0089 十四版都在同一偏移 [SDK: um/d3d12umddi.h:5700-5719]。28 字节的 0003 版与 32 字节的 0025 版没有这一项，回答函数只在 `DataSize` 装得下这一项时写它，在摘要里写 `ProgrammableSamplePositionsTier=0` 并写原因行；这一项之后还有增强屏障、视口号与层号等项，摘要各项的次序见 [reference.md](reference.md) 的"日志行"。单测逐版核对偏移为 32、取值为 0，另核对 28、32 字节两版不写出 `DataSize` 之外的字节。
- 回答 0 的原因：Mali 帧缓冲描述符里的采样位置表不决定光栅化的取点。开发板实测：按表改动采样位置后，4、8、16 倍采样的覆盖数都不变。层级 1 要求 `SetSamplePositions` 设的位置生效 [参考: ext-src/DirectX-Specs/d3d/ProgrammableSamplePositions.md:472-477]，报层级 1 会让应用设的采样位置被忽略。这是 Mali 硬件的性质，不随 GPU 架构号变化，回答不按适配器分支。Vulkan 一侧同样不报 `VK_EXT_sample_locations`。
- 对运行时的影响：层级低于 1 时，运行时不调用 `SetSamplePositions` 与 `ResolveSubresourceRegion`，应用调用二者时运行时移除设备 [参考: ext-src/DirectX-Specs/d3d/ProgrammableSamplePositions.md:595-598]。因此区域解析、`MIN` 与 `MAX` 解析在本适配器上不可用，命令列表表里的这两个入口不会被调用（[多重采样解析](../../render-targets/resolve/README.md)）。
- 运行时的做法（开发板上的 `D3D12Core.dll` 按公开符号反汇编，ARM64 与 ARM64EC 两份代码相同）：建设备时 `NDXGI::CDevice::OverrideDriverDDIs` 读驱动在 1006 报的这一层级，为 0 时把 3D 命令列表表的下标 53（`pfnSetSamplePositions`）与 54（`pfnResourceResolveSubresourceRegion`）换成运行时自己的桩。应用调用 `ResolveSubresourceRegion` 时，参数核对（`ValidateResolveSubresourceRegion`）仍然进行，随后调到桩：桩以 `E_FAIL` 把命令列表置为出错，不调用驱动。之后的命令也不再交给驱动，`Close` 回 `E_FAIL`，执行这张列表时设备以 `DXGI_ERROR_INVALID_CALL` 移除。桩不看解析方式，采样器反馈的转码（方式 4、5）同样被拦下；采样器反馈层级因此跟随这一层级回答（见"1006 的采样器反馈层级"）。
- 参考实现：vkd3d-proton 在没有 `VK_EXT_sample_locations` 时同样回答 `D3D12_PROGRAMMABLE_SAMPLE_POSITIONS_TIER_NOT_SUPPORTED` [参考: ext-src/vkd3d-proton/libs/vkd3d/device.c:9387-9388]。

### 1006 的增强屏障能力位

1006 的 `EnhancedBarriersSupported` 回答真，第一次回答写一行说明（[reference.md](reference.md) 的"日志行"）。这一位由 0089 版结构在 0086 版的末尾追加一个 `BOOL`：字段位移等于 0086 版的大小（120 字节），0089 版共 124 字节；`d3d12_caps.c` 用两条编译期断言核对位移与大小。`DataSize` 不小于 124 时写这一字段并在摘要串里追加 `EnhancedBarriersSupported=1`（视口号与层号一项写在其后）；28 到 120 字节的十六版没有这一字段，回答函数不写它，结构之外的字节也不动。

- 回答真的原因：增强屏障的入口 `pfnBarrier` 已在命令列表表的下标 68 装表，四类屏障项、布局的队列相容、拆分对与丢弃都已实现，见[增强屏障的设计](../../cmd-12x/enhanced-barriers/design.md)。报真之后全部屏障只经 `pfnBarrier` 一处进来；两条路径按同一批状态表写成，单测逐位对照，没有需要保留传统入口的理由。
- 报真之后运行时把应用的全部传统 `ResourceBarrier` 调用换算成增强屏障，传统屏障 DDI 不再被调用 [参考: ext-src/DirectX-Specs/d3d/D3D12EnhancedBarriers.md:547]。因此命令列表表的 `pfnResourceBarrier` 保留装表、接受调用，但运行时不调用它；同一份状态换算表仍用于核对两条路径的取值（单测的"与传统规则头对照"一组）。
- 开发板实测 1006 的查询大小是 124 字节，正是含这一字段的 0089 版。上板时驱动日志的 `pfnGetCaps: Type=1006` 行应带 `EnhancedBarriersSupported=1`，随后有说明行，见[增强屏障的测试](../../cmd-12x/enhanced-barriers/testing.md)的"开发板上的检查"。

### 1006 的光线追踪层级

1006 的 `RaytracingTier` 回答设备的光线追踪层级。0054 版起有这一项，各版都在同一 4 字节位移；`DataSize` 不小于这个位移加 4 时才写。回答只有两个取值：后端报光追管线时回答 12（`D3D12_RAYTRACING_TIER_1_2`），否则回答 0（`NOT_SUPPORTED`）。合成是纯函数 `d3d12_caps_rt_for_adapter`（`d3d12_caps_rules.h`）；光线追踪层级没有开关，不从环境变量取值。

后端报不报光追管线按 PanVK 的同一判据在适配器上判一次：GPU 号换算出的架构号不小于 10，且 `RK_VK_RT` 不为 `"0"`。D3D12 一侧没有单独查询这件事的入口：后端表的光追管线一节要逻辑设备，而能力回答发生在适配器上，那时设备尚未建立。

| 后端的回答 | 依据 | 回答 | 日志 |
|---|---|---|---|
| 报光追管线 | 架构号不小于 10 且 `RK_VK_RT` 不为 `"0"` | 12（`D3D12_RAYTRACING_TIER_1_2`） | 只写摘要 |
| 不报光追管线 | 没有硬件事实（`hw.valid=0`） | 0（`NOT_SUPPORTED`） | 第一次回答写一行原因，括号里是 `(hw.valid=0)` |
| 不报光追管线 | 架构号小于 10 | 0 | 第一次回答写一行原因，括号里是架构号与 `RK_VK_RT` 的原文 |
| 不报光追管线 | `RK_VK_RT=0` | 0 | 同上，原因句写出 `RK_VK_RT=0` |

- 回答 1.2 的原因：层级 1.0 的内容是光追管线（状态对象、着色器表与 `DispatchRays`），层级 1.1 另加内联光线查询、经 `ExecuteIndirect` 的 `DispatchRays`、`AddToStateObject`、`GeometryIndex()`、两个跳过图元的光线标志、管线配置 1 与七种顶点格式 [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:3209-3212]，层级 1.2 另加不透明度微图与着色器执行重排。三份内容都已实现，回答不超过后端的能力。判定与理由见[光线追踪的设计](../../advanced/raytracing/design.md)的"能力与开关"，两项的实现见同文件的"不透明度微图"与"命中对象"。
- 层级回答 12 之后两条一致性下限生效：报光追要报着色器模型 6.3（层级不为 0 时），报层级高于 1.0 要 6.5。两条都不要求层级 1.2 配 6.9：两种运行时的一致性核对里没有这一条，驱动的 1012 也照样列出 6.9（[光线追踪的平台事实](../../advanced/raytracing/platform.md)的"层级 1.2 的现状"）。本驱动报出的最高着色器模型是 6.9，两条都满足，不会因此拒绝建设备。下限见 `d3d12_sm_rules.h` 的 `Drivers that support raytracing must expose shader model 6.3.` 与 `Drivers that support raytracing tier 1.1 must expose shader model 6.5.`。
- 层级 1.0（10）不再作为回答出现，只作两项设备级查询的判据阈值：加速结构的预建信息与驱动匹配标识的判据是层级不低于 1.0，层级回答 0 时这两项按不支持答复。
- 这一项与 PanVK 的 `RK_VK_RT` 开关相互独立：`RK_VK_RT=0` 让 PanVK 不报包括加速结构在内的五个扩展，层级也随之回答 0。两者的关系见[光线追踪的参考](../../advanced/raytracing/reference.md)的"开关"。

### 1006 的视口号与层号输出能力

1006 的 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation` 表示任意进入光栅化的着色器都能输出视口号与层号、不必用几何着色器模拟。这一位在最小的 0003 版结构里位于 16 字节处，十七版结构里位移不变，每一版都写得到。

取值规则：适配器的架构号为 10 且 PanVK 的几何着色器开关不为 `"0"` 时为真，否则为假。判据与 PanVK 报告 `shaderOutputViewportIndex` 与 `shaderOutputLayer` 相同：`panvk_lvout_caps` 在架构 10 且几何着色器开关打开时把两项置真。判定次序与原因如下，只有第一个成立的依据生效：

| 字段取值 | 依据 | 写出的原因（开头为 `pfnGetCaps: Type=1006 VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=FALSE: `） |
|---|---|---|
| 假 | 适配器私有信息里没有 GPU 号（`hw.valid=0`） | `the adapter private info carries no GPU id (hw.valid=0), the GPU architecture is unknown, PanVK reports shaderOutputViewportIndex and shaderOutputLayer on arch 10 only` |
| 假 | GPU 号换算出的架构号不是 10 | `GPU id 0x%08x is arch %u, PanVK reports shaderOutputViewportIndex and shaderOutputLayer on arch 10 only` |
| 假 | 几何着色器开关为 `"0"` | `RK_VK_GS=0 turns off geometry shaders and the viewport and layer outputs in PanVK` |
| 真 | 架构 10 且开关未关 | 不写原因行；另写一行说明，开头为 `pfnGetCaps: Type=1006 VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=TRUE: `，写出 GPU 号、架构号与 PanVK 在同一状态下报出的三项 |

判定的纯函数是 `d3d12_caps_rules.h` 的 `d3d12_caps_vp_rt_index_for_adapter`：输入是适配器的硬件事实与开关的布尔值，输出 `supported`、`basis`（`D3D12_CAPS_VP_RT_SUPPORTED`、`_NO_HW`、`_ARCH`、`_GS_OFF`）与 `arch`。开关原文的判定是同一头文件里的 `d3d12_caps_gs_switch_from_text`：空或不是 `"0"` 时返回 1，只有 `"0"` 返回 0。`d3d12_caps_gs_switch_on` 每次回答时读环境变量 `RK_VK_GS` 并交给它；PanVK 的 `panvk_gs_enabled_init` 与 `panvk_lvout_caps` 用同一判据，`panvk_sample_locations.c` 另读同一个开关，两边要同时改。

回答函数把这一位写进结构，并在摘要串里写 `VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation=TRUE` 或 `=FALSE`（排在 `EnhancedBarriersSupported` 之后、两个层级之前）；报假时按依据用 `D3D12_LOG_ONCE` 各写一次原因，报真时写一行说明（`D3D12_LOG_ONCE`，依据是 GPU 号与架构号、`RK_VK_GS` 不为 `"0"`，以及 PanVK 在同一状态下报出的 `shaderOutputViewportIndex`、`shaderOutputLayer` 与 `VK_EXT_shader_viewport_index_layer`）。两种行的原文见 [reference.md](reference.md) 的"日志行"。同一函数还写 `EnhancedBarriersSupported=1` 一项（0089 版）与其说明行、`ProgrammableSamplePositionsTier=0` 一项与其原因行，各项按 [reference.md](reference.md) 列出的摘要次序排列。

建设备之后核对两侧：静态函数 `d3d12_device_check_vp_rt_index` 紧接在 `d3d12_device_resolve_shader_model(dev);` 之后调用。它取适配器的硬件事实与同一个开关，用同一个纯函数计算适配器的回答，再取设备图形能力的 `shader_output_viewport_index` 与 `shader_output_layer`。两项都为真视为设备回答真，任一为假视为假；两侧不同时写一行原因，写出设备两项取值、适配器回答与依据，相同则不写。后端没有 `gfx_caps` 一项或该项返回假时写一行原因、不做核对。核对不改变 1006 已向运行时报告的回答，也不让建设备失败。

能力回答取不到设备对象，因此这一位与绑定层级、着色器模型同一做法：按适配器能取得的硬件事实回答，建设备之后再与设备核对一次。两侧不一致说明适配器的快照与内部设备的启用特性分叉，日志保留证据，回答仍由运行时按 1006 使用。单测钩子 `d3d12_caps_set_test_gs_switch(int on)` 只供单测替换开关，驱动代码不使用。

### 1006 的重心坐标

1006 的 `BarycentricsSupported` 表示设备支持重心坐标（`SV_Barycentrics` 与 `GetAttributeAtVertex`）。这一位与 `ViewInstancingTier` 同一版结构引入，`_0033` 版起是这一版的末项；`DataSize` 装得下时才写。

- 取值规则：架构号 10、12、13、`RK_VK_GS` 不为 `"0"` 且报出的最高着色器模型不低于 6.1 时为真。PanVK 在这三档且几何链可用时报告 `VK_KHR_fragment_shader_barycentric` 与 `fragmentShaderBarycentric`；重心坐标在这块硬件上没有硬件来源，由几何链模拟，见 [SM 6.1～6.4 其它](../../sm6/sm61-64/design.md) 与[几何着色器模拟的设计](../../../vulkan/gs-tess-so/README.md)。
- 判定的纯函数是 `d3d12_caps_rules.h` 的 `d3d12_caps_barycentrics_for_adapter`：输入是适配器的硬件事实、开关的布尔值与报出的最高档，输出 `supported`、`basis`（`D3D12_CAPS_BARYCENTRICS_SUPPORTED`、`_NO_HW`、`_ARCH`、`_GS_OFF`、`_SM_LOW`）与 `arch`。
- 报真时写一行说明，写出 GPU 号、架构号与条件；报假时按依据写一行原因：没有 GPU 号、架构不在三档、`RK_VK_GS=0`、报出的最高档低于 6.1。原文见 [reference.md](reference.md) 的"日志行"。
- 摘要串在 `DepthBoundsTest=TRUE` 之后、`RaytracingTier` 之前写 `BarycentricsSupported=TRUE` 或 `=FALSE`，只在该版结构装得下时写。
- 建设备之后 `d3d12_device.c` 在 `d3d12_device_check_view_instancing` 之后调 `d3d12_device_check_barycentrics` 核对一次：取设备的 `gfx_caps.fragment_shader_barycentric`，与适配器的同一判定比较；不同时写一行原因、不改 1006 的回答、不让建设备失败。取不到图形能力时写一行原因、不做核对。

### 1006 的深度范围测试能力

`DepthBoundsTestSupported` 在 `D3D12DDI_D3D12_OPTIONS_DATA_0025`（32 字节）引入，最小的 `_0003` 版没有这一位。回答函数按 `DataSize` 判断写不写：不小于 32 字节时写 `TRUE`，第一次回答另写一行说明（像素着色器核对当前深度、丢弃不通过的样本）；28 字节及更小的版本不写这一字段，结构之外的字节不动。

各驱动等级都报真。深度测试本身由片元着色器序言完成，不从 Vulkan 的固定功能打开，见[深度范围测试的设计](../../advanced/depth-bounds/design.md)。开发板实测 1006 的 `DataSize` 是 124（`_0089`），这一位在其中。

### 1006 的采样器反馈层级

`SamplerFeedbackTier` 在 `D3D12DDI_D3D12_OPTIONS_DATA_0073`（100 字节）引入，位移 96。回答函数按 `DataSize` 判断：不小于 100 字节时写这一字段，更早的版本不写。

判定次序（1070 的同一字段共用）：

1. 后端不报 `shaderInt64` 时回答 0，原因写缺少 64 位整数着色器支持。
2. 报出的最高着色器模型低于 6.5 时回答 0，原因写模型与运行时的 6.5 要求。
3. 本适配器报的可编程采样位置层级低于 1 时回答 0，原因行写出 `ProgrammableSamplePositionsTier` 的取值：运行时在这一层级为 0 时不把 `ResolveSubresourceRegion` 交给驱动（见"1006 的可编程采样位置层级"），而转码是应用读写反馈图的唯一途径 [参考: ext-src/DirectX-Specs/d3d/SamplerFeedback.md:500-503]。层级取自 1006 那一项的同一个取值函数，层级将来变为 1 时这一条自动不再成立。本适配器的层级是 0，因此当前回答 0。
4. 三项都满足时回答 90（`TIER_0_9`）。

两个调用方各按自己的类型号写原因行，同一类型同一原因只写一次；报 90 时不写原因。第 3 条的原因行是 `pfnGetCaps: Type=<1006 或 1070> SamplerFeedbackTier=0 (NOT_SUPPORTED): the adapter reports ProgrammableSamplePositionsTier=0, the D3D12 runtime removes the command list on ResolveSubresourceRegion without calling the driver, and ResolveSubresourceRegion is the only way to encode or decode a feedback map`。层级为什么是 0.9 而不是 1.0 见[采样器反馈的设计](../../advanced/sampler-feedback/design.md)的"层级 0.9"。

### 1006 的平铺资源层级

`TiledResourcesTier` 由 `caps_tiled_resources_tier` 回答：输入由 `d3d12_caps_tiled_tier_inputs` 按适配器的快照给出，判定是 `d3d12_tile_rules.h` 的纯函数 `d3d12_tile_tier_verdict`，回答 = min(判定, `RK_D3D12_TILED_TIER` 的上限, 2)。层级 3 不报，原因见[三维平铺资源的设计](../../advanced/tiled-3d/design.md)。

判定的输入与次序：

1. 层级 1：四个块入口已装表；有硬件事实且架构是 10、12 或 13，按架构取 PanVK 的稀疏特性表值；PanVK 报 `sparseBinding`、`sparseResidencyBuffer`、`sparseResidencyImage2D`（`RK_VK_SPARSE` 为 `"0"` 时三项为假）与 `residencyStandard2DBlockShape`。
2. 层级 2：层级 1 满足；原始与结构化缓冲的带状态读可以翻译；驻留表与着色器降级已编进；PanVK 报 `filterMinmaxSingleComponentFormats`；mip 尾规则表每一项的 mip 尾起点不早于层级 2 的打包起点；报出的功能等级不低于 11_1。

PanVK 在打开适配器时还没有物理设备，因此稀疏特性按 GPU 架构号取表值。每条条件的来源、原因串、mip 尾规则表与判定的理由见[层级 2 语义的设计](../../tiled/tier2/design.md)的"层级判定"。

开关 `RK_D3D12_TILED_TIER` 只向下截断：未设与 `"3"` 不截断，`"0"`、`"1"`、`"2"` 截到对应一档，表外的取值按 0 并写一行原因。缺省判定满足即报。

第一次回答写一行：回答的层级、判定的层级、开关原文、层级 1 与层级 2 各自不满足的那一条、层级 2 全部不满足的条件名，以及第一个不满足的 mip 尾规则表项。去重键带上这些取值，原因不同时各写一次。判定达到 2 时不报层级 3，第一次回答另写一行三维原因。

当前结论：开发板的 Mali-G610 上判定为 1，回答 `TiledResourcesTier=1`。层级 2 是已知限制，停在原始与结构化缓冲的带状态读（翻译库对 SSBO 与缓冲设备地址没有稀疏反馈，见[层级 2 语义的设计](../../tiled/tier2/design.md)的"已知限制"），另有 mip 尾（300×200 `R8G8B8A8_UNORM` 的 mip 尾上界是第 0 级，层级 2 从第 1 级打包）；核心级与 11_0 另有功能等级一条。运行时在 11_0 设备上把驱动回答的层级 2 改为 1（开发板实测）。逐项判定的 12_0 一项取同一回答，停在 `tiled_tier2`。

`SRVOnlyTiledResourceTier3` 在含这一字段的版本（`_0052` 及以后，含开发板实测的 124 字节 `_0089`）写假；`_0003` 没有这一字段，不写。这一位表示"层级 3 的三维平铺只用于 SRV"，本驱动不报层级 3，因此也不报这一位。

三维保留资源在驱动侧的两处拒绝（`d3d12_reserved.c` 的维度检查与 `d3d12_tile_rules.h` 的块形状检查）见[三维平铺资源的设计](../../advanced/tiled-3d/design.md)的"驱动的回答与拒绝"。

## 等级上限

能力回答所用的开关都是进程的环境变量（等级上限另有两处文件），分两种读法：

- 打开适配器时读一次：`d3d12_caps_read_switches` 在 `OpenAdapter12` 放行之后读 `RK_D3D12_LEVEL`、`RK_D3D12_COMPUTE_ONLY`、`RK_D3D12_SM_MAX`、`RK_D3D12_SM_FALSE`、`RK_D3D12_SM_TRUE`、`RK_D3D12_RPASS`、PanVK 的 `RK_VK_RT`、`RK_D3D12_MARKERS`，以及 `C:\rock5t\rk_d3d12_fl11_off.txt` 与 DLL 同目录两份关闭文件的属性，结果存进适配器对象；`pfnGetCaps` 每次带着这份快照。
- 回答时读：`RK_D3D12_TILED_TIER` 与 PanVK 的 `RK_VK_GS`、`RK_VK_MESH`、`RK_VK_SPARSE` 不进快照，回答 1004、1006 时读当前的取值。

开关原文的判定写成纯函数（`d3d12_caps_rules.h`），单测逐个输入取值，不读系统的部分不写日志。各开关的取值与生效时机见 [reference.md](reference.md) 的"开关"；本节写等级上限、只计算开关与标记开关。

- 等级上限：缺省 `11_0`（`D3D12_CAPS_LEVEL_DEFAULT`，图形管线通过的等级；逐项判定的最高档在本驱动是 11_1，由上限压到 11_0）。`RK_D3D12_LEVEL` 取 `core`、`generic`、`11_0` 时作上限；其它取值（含 `11_1`、`12_0`、`CORE`、空串）按不设处理，写一行原因，上限仍是缺省值。`C:\rock5t\rk_d3d12_fl11_off.txt` 或 DLL 同目录的 `rk_d3d12_fl11_off.txt` 把上限压到 `1_0_CORE`。几处同时在场取最低，来源串写起作用的那一处。纯函数是 `d3d12_caps_level_cap`，单测逐组输入这 28 种组合、按上面的取值判。
- `RK_D3D12_COMPUTE_ONLY`：`0`（缺省）或 `1`。其它取值写一行原因，按 `0` 处理。
- `RK_D3D12_MARKERS`：`0` 关闭标记，未设与 `1` 打开（缺省打开）。其它取值写一行原因，按打开处理。纯函数是 `d3d12_caps_markers_from_text`。本适配器是否打开标记还要看内核的 VERSION 载荷：打开适配器时把 `struct rkgpu_version.caps` 存进快照的 `kernel_caps`（VERSION 查询失败时为 0），开关打开且 `kernel_caps` 置 `RKGPU_CAP_HISTORY_BUFFER`（`1ull << 5`）时打开。合成判定是 `d3d12_caps_batched_markers`，1071 的回答、命令列表建不建历史缓冲、`pfnSetMarker` 记不记标记与提交一侧带不带标记数据都按它，各处不会得出不同的结论。
- 等级上限、只计算开关与标记开关的生效值写进适配器打开的关键行（`caps level=<等级> source=<来源> compute_only=<0|1> shader_asm=<0|1> rt=<值> markers=<写法>`），开发板上从这一行确认缺省 `11_0`、关闭文件与开关是否被读到。`markers=` 有三种写法：打开时为 `1`；开关为 `0` 时为 `0 (env RK_D3D12_MARKERS=0)`；开关打开而内核能力位没有历史缓冲时为 `0 (kernel caps 0x<十六进制> without history buffer)`。关键行里的等级是最终等级：硬件事实填好之后由 `d3d12_caps_level_decide` 算一次，1007 与 1074 都读它。`source=` 是 `default`、环境变量原文（`env RK_D3D12_LEVEL=<原文>`）或文件的固定写法。同一行的 `rt=` 是 1006 回答的 `RaytracingTier`（后端报光追管线时为 11，否则为 0），与 `pfnGetCaps` 的回答是同一结果。
- 不再有"`11_0` 是测试开关"一行：`11_0` 是缺省上限，`11_1` 与 `12_0` 留给后续模块改 `D3D12_CAPS_LEVEL_DEFAULT`。

## 功能等级的回答（1007 与 1074）

两个等级类能力回答同一个最终等级。最终等级的取法与三档检查表见[功能等级 11_1 的设计](../feature-level-11-1/design.md)：逐项判定的最高档、缺省上限 `11_0`、`RK_D3D12_LEVEL` 与两处关闭文件给出的上限、只计算开关的上限，几者取最小。缺省时最终等级是 `11_0`：逐项判定的 `11_1` 被缺省上限压住。

- 判定输入从各能力回答函数的同一来源组装（1006、1012、1060、1082 与格式能力），判定头只比较数值。1007 与 1074 因此与这些类的回答一致，不会出现"等级报 11_1 而某一项按 11_0 回答"。
- 1007 回答最终等级本身。1074 另与运行时给的输入等级取较低者，运行时把这一档用于建设备期间的全部核对。
- 等级上限把最终等级压到 11_1 以下时（缺省就是这种情况），1006 的绑定层级随等级回答 2；1082 的无输出采样数仍按架构回答（运行时只在 11_1 及以上核对这一项）。`11_1` 与 `12_0` 要由后续模块抬高 `D3D12_CAPS_LEVEL_DEFAULT` 才报得出来，`RK_D3D12_LEVEL` 不再接受这两个取值。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 表外类型回 `E_NOTIMPL` | 与微软示例驱动相同，运行时按"驱动不回答"处理 | 回一个全零的回答 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:394-399] |
| 已移到视频能力的 4 类也在适配器能力表里回 `E_NOTIMPL` | 头文件把它们留在枚举里但注明已移到视频能力，回"不回答"比回一份空的适配器能力更接近头文件的意思 | 按清零回答 | [SDK: um/d3d12umddi.h:112、:120-122] |
| 大小不符回 `E_INVALIDARG` | 写入会越界或落到另一版结构的字段上；错误值让误用尽早暴露 | 按实际大小截断写入 | [推断] |
| 回答摘要的缓冲取 512 字节，写满时另写一行截断原因 | 1006 的 0089 版摘要最长 503 字节；192 字节的缓冲写到 `EnhancedBarriersSupported` 一项中间为止，其后各项在开发板日志里读不到；写满时的原因行让以后再加长的摘要不会静默截断 | 只加长缓冲；只另写一行说明而摘要仍截断 | 开发板实测的 1006 回答行；`d3d12_log_rules.h` 的 `D3D12_LOG_BODY_MAX` |
| 回答函数自己先清零再写非零字段 | 各类型的结构不同，清零的位置与输入字段的取法只有回答函数知道；"不支持"一律落到 `0` | 分派处统一按 `DataSize` 清零 | [SDK: um/d3d12umddi.h:94-150] |
| 开关判定写成纯函数 | 单测覆盖全部取值与非法值，不依赖这台电脑的环境变量 | 读开关时同时判定 | — |
| 等级上限缺省为 `11_0` | 图形管线在 `11_0` 上通过；`11_1` 与 `12_0` 由后续模块改常量，开关不再接受这两个取值，避免开关一旦写错就报到未上板核对的等级 | 缺省报到逐项最高档 `11_1`；继续用 `RK_D3D12_LEVEL` 当测试开关 | 本包的等级上限设计；`D3D12_CAPS_LEVEL_DEFAULT` |
| 1074 的输入不是头文件取值时按驱动等级回答 | 运行时的输入是它自己的枚举，比驱动新时不能因此给出比自己更高的等级 | 回 `E_INVALIDARG` | [推断] |
| 同一类型收头文件里每一版结构的大小 | 运行时按它那一版头文件计算 `DataSize`；只收一版会让版本较旧的运行时收到 `E_INVALIDARG` | 只收最新一版 | [SDK: um/d3d12umddi.h:94-150] 各类型的历史版本 |
| 带节点号的类型只收节点 0 | 本驱动只有一个节点，其它节点号没有可回答的对象；写原因便于看出运行时按多节点查询 | 不检查 `pInfo`，任何节点都回同一份 | `docs/d3d12/loading/README.md`（单节点） |
| 布局与交错的下标在个数为 0 时回 0 而不拒绝 | 运行时在个数为 0 时不会按下标查询；真收到时返回值不是这一段协议要表达的东西，写下标后仍然回 0 更稳妥，与 1074 的非法输入同一种做法 | 回 `E_INVALIDARG` | [推断] |
| 1012 按 `pNumShaderModelsSupported` 的容量截断写入 | 运行时的数组长度由这个指针给出，无条件写两格可能越界 | 照示例驱动无条件写两格 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:299-319] |
| 1002 的 `IOCoherent` 按实体架构回答：arm64 假（照硬件），x86/amd64 真（运行时要求） | x86/amd64 版运行时对 UMA 加假直接判 `0x887A0020` 销毁设备（见"取表之后查询的六类逐字段核查"的 1002 一节）；ARM64 版运行时收假并自己冲缓存，照硬件回答 | 两个实体都报假（x64 无法创建设备），或都报真（ARM64 的运行时不再冲它本来要冲的缓存） | 电脑上 `D3D12Core.dll`（x64，10.0.26100.9549）与 `d3d10warp.dll`（x64）的反汇编；开发板实测 |
| 1012 的列表由判定生成，最高一档按适配器的硬件事实取表值判定 | 能力回答在适配器上，回答时不一定建过设备；表值等于 PanVK 的报告，列表与驱动实际能处理的着色器模型一致；最高一档变化时列表随之变化，运行时的三条核对始终满足 | 写死 5.1 与 6.0 两项（报告偏低时应用不使用设备支持的写法，报告偏高时应用会提交驱动无法处理的着色器） | 见[着色器模型报告的设计](../../sm6/sm-caps/design.md) |
| 1004 的最低精度报 16 位 | 同一颗 GPU 的 D3D11 驱动报的就是 16 位，硬件支持 16 位浮点最低精度；公共 API 的对应项是单值枚举，掩码里同时置 10 位与 16 位没有对应的枚举值 | 报 NONE，或报 10 位与 16 位同时置位的掩码 | [参考: ../../../d3d-umd/loading/d3d11-1/reference.md:24] |
| 1004 的类型化 UAV 的附加格式报支持 | 这一位表示除 3 种必需格式外还能读更多格式。功能等级表把 11_0 与 11_1 的必需格式定为 3 种、可选更多，12_0 的必需格式定为 18 种 [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/hardware-feature-levels.md:66]；PanVK 的存储图像读支持这些格式，本驱动报 11_1 时报真属可选能力、不与等级冲突，等级报到 12_0 时这一位已满足必需值 | 按"着色器模块尚未实现"报假（等级报到 12_0 时与必需值矛盾） | [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/hardware-feature-levels.md:66] |
| 1004 的波操作与 64 位整数按编译路径报支持 | 子组宽是 16、子组操作覆盖计算与像素两个阶段，翻译时把子组大小固定为 16；PanVK 报告 `shaderInt64`，64 位整数有编译路径 | 只按硬件报波宽，把波操作与 64 位整数写成不支持 | 见"着色器能力（1004）的逐字段取值"的 `WaveOps` 与 `Int64Ops` 两行 |
| 1004 的 0003 版不写波宽，摘要也不带波宽 | 0003 版结构里没有这三个字段，按 0084 版的位置写会越过 `DataSize` | 不分版本一律写 | [SDK: um/d3d12umddi.h:2907-2914] |
| 1004 的模板参考值报真，与图形管线状态读同一个查询 | 系统值表与 Mali 编译链已能写模板参考值；能力回答与管线建成若各写一份判断，会出现"报告能力却建成不了"或"报告不支持却建成" | 按"着色器模块尚未实现"报假，或只在管线一侧判断 | [像素着色器系统值](../../gfx-shaders/ps-sysvals/design.md)的"模板输出" |
| 1006 的绑定层级按 `nullDescriptor` 与层级 3 的条件判定，回答函数按架构号取表值 | 层级 2 允许留空描述符读到 0，只有空描述符能保证；层级 3 的其余条件在 Vulkan 一侧由 PanVK 报告，能力回答无法获得设备对象，架构号与启用特性表同源 | 一律回答层级 2 或 3；按驱动等级硬编码；或让能力回答去读设备对象 | 见"1004 与 1006 的两项能力" |
| 1006 的视口号与层号输出能力按适配器的硬件事实与开关回答，建设备时与设备图形能力的同两项核对 | 能力回答取不到设备对象，架构号与几何着色器开关是纯函数能取得的判据；判据与 PanVK 报告 `shaderOutputViewportIndex`、`shaderOutputLayer` 相同；核对让两侧分叉在日志里可见，而不改回答、不让建设备失败。与绑定层级、着色器模型同一做法 | 取设备的 `gfx_caps` 回答；不报这一位 | 见"1006 的视口号与层号输出能力" |
| 1006 的重心坐标按架构号、几何开关与着色器模型回答，建设备后与设备的这一项核对 | 能力回答取不到设备对象；重心坐标按几何链模拟，同样只在几何链可用时成立 | 取设备的 `gfx_caps` 回答；条件不满足时报真 | 见"1006 的重心坐标" |

## 不在本模块的取值

视频能力的 56 个取值经设备的视频函数表查询，不在本模块，见[D3D12 视频](../../../video/d3d12-video/README.md)（`VID-D12V`）。

## 1006 的渲染通道层级与视图实例化层级

两个 12_x 的层级由 0053 版起与 0033 版起的结构追加，回答规则如下：

| 字段 | 引入版本（位移） | 回答 |
|---|---|---|
| `RenderPassTier` | 0053 版（`D3D12DDI_D3D12_OPTIONS_DATA_0053`，字段在体积最大的 0089 版前部） | 与扩展特性 10 取同一个判定（`d3d12_caps_render_pass_supported`）：`RK_D3D12_RPASS` 不为 `"0"` 时报 1，为 `"0"` 时报 0 并写一行原因 |
| `ViewInstancingTier` | 0033 版 | 架构号 10、`RK_VK_GS` 不为 `"0"` 且报出的最高着色器模型不低于 6.1 时报 1，否则报 0 并按不满足的条件写一行原因 |

- 摘要串在视口号与层号一项之后写 ` RenderPassTier=<0|1>` 与 ` ViewInstancingTier=<0|1>`，两者只在该版结构装得下时写。
- 两处的判定必须一致：填了表类型 20 而报 `RenderPassTier=0`、或报告层级 1 而没有填表，运行时都以 `0x887A0020` 终止建设备 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:723-727]。
- 层级 1 要求着色器模型 6.1（运行时的校验串 `Drivers that support D3D12DDI_VIEW_INSTANCING_TIER_1 or greater must expose shader model 6.1.`），本驱动判到 6.9，满足。
- 建设备之后 `d3d12_device.c` 的两项核对（视口号与层号、视图实例化）按设备的图形能力各核对一次，不符时只写一行、不改回答，见[视图实例化的参考](../../cmd-12x/view-instancing/reference.md)与 [reference.md](reference.md) 的"日志行"。
- 回退开关 `RK_D3D12_RPASS` 同时作用于扩展特性 10 与 `RenderPassTier`，见 [reference.md](reference.md) 的"开关"。

