# 光线追踪的平台事实

上级：[光线追踪](README.md)。设计见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

本文件写四部分：DXR 中与本驱动有关的规范条文，D3D12 运行时在开发板上的实测行为，层级 1.2 的现状，以及 Vulkan 一侧所依据的规范条文。

## DXR 的规范条文

### 加速结构的缓冲

加速结构放在缓冲里，缓冲处于 `D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE`（0x400000），资源带 `D3D12_RESOURCE_FLAG_RAYTRACING_ACCELERATION_STRUCTURE`（DDI 的 0x2000）。这类缓冲终身不转换状态，构建、拷贝、构建后信息与着色器读之间只能用 UAV 屏障同步 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:2326-2372]。

目标地址、源地址与草稿地址都按 256 字节对齐（`D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT`）；实例描述数组按 16 字节对齐，AABB 数组按 8 字节对齐，3×4 变换按 16 字节对齐。

### 层级

`D3D12_RAYTRACING_TIER_1_1` 包含层级 1.0 的全部内容。1.0 的内容是光追管线（状态对象、着色器表、`DispatchRays`）；1.1 另加内联光线查询、`ExecuteIndirect` 的 `DispatchRays`、`AddToStateObject`、`GeometryIndex()`、两个跳过图元的光线标志、管线配置 1 与七种顶点格式 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3209-3212]。因此只有内联光线查询、没有光追管线时不能如实报告任何层级，而层级 1.1 要求两个层级的内容都在。
- 加速结构的预建信息与序列化的驱动匹配标识属于层级 1.0，不是 1.1 的内容。
- 加速结构、光追管线与 `DispatchRays` 属层级 1.0；内联光线查询（`RayQuery`）属层级 1.1 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3212]。运行时按层级决定交不交相应的调用：层级为 1.0 时，探针的 `-rq` 整组跳过。
- 报层级 1.1 就要报着色器模型 6.5，报光追就要报 6.3；两条一致性下限见 `d3d12_sm_rules.h` 的 `raytracing tier 1.1 must expose shader model 6.5` 与 `Drivers that support raytracing must expose shader model 6.3`。

WDK 10.0.26100.6584 的 `D3D12DDI_RAYTRACING_TIER` 有 0、10、11 三个取值，10 是 1.0，11 是 1.1。D3D12 用户态驱动编译用的 WDK 10.0.28000.2526 另有 12（1.2），见[层级 1.2 的现状](#层级%201.2%20的现状)。

### 状态对象的子对象与配置标志

状态对象由子对象数组建成，类型 0 是集合，3 是光追管线，4 是可执行状态对象。每个子对象是「类型加描述指针」的一项 [SDK: um/d3d12umddi.h:7740-7778]。本驱动收类型 0 与 3。

配置标志在 `D3D12_STATE_OBJECT_CONFIG` 子对象里 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3365-3395]：

- `ALLOW_LOCAL_DEPENDENCIES_ON_EXTERNAL_DEFINITONS`（`0x1`，拼写照规范）适用于集合：集合的导出可以有未解析的依赖，留到它被容器状态对象包含时再解开，驱动因此可以延迟编译。没有这个标志时集合的全部依赖必须在集合内解开，否则建立失败。
- `ALLOW_EXTERNAL_DEPENDENCIES_ON_LOCAL_DEFINITIONS`（`0x2`）：容器的其余部分可以依赖集合的导出。它是允许，不是要求。
- `ALLOW_STATE_OBJECT_ADDITIONS`（`0x4`）属于层级 1.1 的 `AddToStateObject`。它在两种状态对象上含义不同：光追管线上表示可以被追加；集合上是"带这一位的集合可以被任意可执行状态对象引用，不带这一位的只能被同样不带这一位的引用"，这一对规则由运行时把关 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3385]。

### 追加（`AddToStateObject`）

DDI 的参数是 `D3D12DDIARG_ADD_TO_STATE_OBJECT_0072`：类型、子对象数组与 `StateObjectToGrowFrom`（父对象的驱动句柄）[SDK: um/d3d12umddi.h:9177-9191]。规范条文 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3755-3803]：

- 追加部分本身是一份可以单独交给 `CreateStateObject` 的完整描述，不引用已有状态对象的内容，必须自洽 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3786]。
- 新对象起步的管线栈大小等于父对象当时的值 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3782]。
- 父对象的标识在新对象里仍然有效；导出名不得与父对象重名（有标识的导出），没有标识的导出允许重定义 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3774、3786-3797]。
- 父对象不能是集合 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3801]。
- 运行时对同一族对象的追加加写锁、对取标识与取栈大小加读锁，对销毁不加锁 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3778-3780]。

父子寿命：运行时只替子对象保住父对象的创建描述 DDI 结构，不保住父对象的 DDI 对象或句柄，父对象可以先于子对象销毁 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9659-9671]。

### 管线标志

- `SKIP_TRIANGLES`（`0x100`）与 `SKIP_PROCEDURAL_PRIMITIVES`（`0x200`）等同于给管线里每一次 `TraceRay` 或上对应的光线标志，但 `RayFlags()` 读不到；两者互斥 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3659-3680、5485-5486]。
- WDK 10.0.26100.6584 的 DDI 枚举只有这两位 [SDK: um/d3d12umddi.h:7886-7891]。WDK 10.0.28000.2526 另有 `ALLOW_OPACITY_MICROMAPS_0110`（`0x400`，不透明度微图），属层级 1.2 [SDK: um/d3d12umddi.h:7910-7916]。本驱动拒绝带 `0x400` 的管线配置。
- 管线配置由 `D3D12_RAYTRACING_PIPELINE_CONFIG1` 给出，要求层级 1.1 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3631-3657]。

### 间接的 `DispatchRays`（`ExecuteIndirect`）

- 参数类型是 `D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_RAYS`（9），一条命令的动作参数是一份 `D3D12_DISPATCH_RAYS_DESC`，104 字节：四块表的地址、大小与步长共十一个 8 字节字段，再是三个 32 位维度 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4019-4036]。
- 它只能排在签名最后一项，不能与顶点、索引缓冲项同用；根参数来自计算根签名 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4034]。
- 执行时列表上必须已设光追管线状态，否则行为未定义 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5137]。
- `ExecuteIndirect` 在可被谓词的操作里，间接的这一路因此要包在谓词区间里 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\predication.md:46-60]。
- `VkTraceRaysIndirectCommand2KHR` 与这份描述逐字段同位，`width` 在偏移 88；Vulkan 对 `indirectDeviceAddress` 只要求 4 字节对齐 [参考: ext-src/vulkan-docs/chapters/raytracing.adoc]。

### 工具可视化的格式

规范只定头与两种描述的类型与字段，数据区由驱动自己排 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4850、4976-4995]：

- 头是 `D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_TOOLS_VISUALIZATION_HEADER`：`Type`（顶层 0、底层 1）与 `NumDescs` 各 4 字节，共 8 字节 [SDK: um/d3d12umddi.h:8072-8096]。
- 底层结构之后是 `NumDescs` 份几何描述，每份 56 字节 [SDK: um/d3d12umddi.h:7977-8013]；顶层结构之后是 `NumDescs` 份实例描述，每份 64 字节 [SDK: um/d3d12umddi.h:8042-8050]。
- 顶层结构的实例描述与原构建用的数据相同、次序相同；底层结构的几何描述只要求"roughly matching"，几何次序必须相同。
- 解码结果必须自包含在目的缓冲里，地址指向这份缓冲自己的数据区。
- 解码大小的查询是 `D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_TOOLS_VISUALIZATION` 交回的 `DecodedSizeInBytes` [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4750]。
- 拷贝模式 `VISUALIZATION_DECODE_FOR_TOOLS` 不要求开发者模式 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9725]。
- 规范把首个分量为 NaN 的三角形与 AABB 定为未启用，本驱动解码出的全 NaN 因此与"这个图元没有启用"同义 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4850]。

### 关联由运行时折算

运行时把 API 一层的子对象关联（含默认关联与覆盖）折算成每个导出的一份显式列表，再交给驱动；驱动不必实现关联规则 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1903-1908、9485-9494]。DDI 的函数摘要子对象 `D3D12DDI_FUNCTION_SUMMARY_0054` 为每个导出给一个结点，结点里列出关联到它的子对象指针 [SDK: um/d3d12umddi.h:7867-7874]。

- 函数摘要只列着色器导出，不列命中组：「For each shader export (not function export) in a state object being created, this struct tells the driver which subobjects have been associated with it」[参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9605-9607]。命中组有没有解开，写在命中组描述的 `SummaryFlags` 里，标志的取值与摘要结点的 `Flags` 相同 [SDK: um/d3d12umddi.h:7859-7864、7889-7897]。开发板实测：HelloWorld 的命中组 `MyHitGroup`（子对象 1）不在函数摘要里。
- 未解析的标志只会出现在集合里；光追管线这类可执行的状态对象由运行时保证依赖全部解开 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9632-9636]。
- 同一子对象可以被多份关联引用；关联到同一导出的是不同的子对象定义时才算冲突 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1827-1829、1842-1844]。开发板实测：探针 `-rtp` 的光追管线里，导出 `rtp_hg0_chit` 的关联列表两次列出同一个局部根签名子对象 7。这与探针在 API 一层把子对象 7 同时关联到命中组 `HG0` 与 `rtp_hg0_chit` 相符，可能是运行时把命中组的关联并进了组件着色器的结点 [推断]。

规范里几条必须一致的规则：

- 命中组与它的三个着色器的局部根签名必须一致。命中组可以自己带关联，组内着色器也可以各带；两处都有时必须相同 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1886-1899]。
- 光追管线只有一份着色器配置与一份管线配置；出现多份（例如每个集合各带一份，以便驱动分别编译）时，合入管线时取值必须相同 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3595-3598、3620-3623]。
- 一处导出只能用一套局部根参数与一份配置。
- 引用已有集合时，`NumExports` 为 0 表示交出集合的全部导出 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3535]。

### 管线配置的两版结构

DDI 没有单独的管线配置 1 类型。类型 10 的注释写明旧驱动收 `D3D12DDI_RAYTRACING_PIPELINE_CONFIG_0054`（只有 `MaxTraceRecursionDepth`），新驱动收 `D3D12DDI_RAYTRACING_PIPELINE_CONFIG_0075`（另加 `Flags`）[SDK: um/d3d12umddi.h:7752-7753、7881-7898]；规范的 DDI 一节只列 `_0054` [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:9513]。`D3D12_RAYTRACING_PIPELINE_CONFIG1` 要求层级 1.1 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3641]。运行时按什么选交哪一版，头文件与规范都没有写——未查到（搜索过头文件类型 10 附近的注释与规范的 DDI 一节）。

开发板实测：层级 1.1 下两个架构各运行一次探针 `-rtp`，两个进程的驱动日志共 24 行 `type 0xa (RAYTRACING_PIPELINE_CONFIG)`，每一行第 4 字节起的双字都是 `0x00000000`，例如 `… input subobject 5: type 0xa (RAYTRACING_PIPELINE_CONFIG), MaxTraceRecursionDepth 2, dword at byte 4 (0075 Flags) 0x00000000`。层级 1.1 下运行时对普通的管线配置也交 8 字节、`Flags` 为 0，因此按 `_0075` 读成立。

层级 1.0 下的读数不同：驱动报 DDI 构建号 118，按 `_0075` 读取时，两块适配器上各建一次光追管线，第一块读出的 `Flags` 为 0（这一项通过，之后在关联一步被拒），第二块读出 `0x287`。`0x287` 含有 `D3D12DDI_RAYTRACING_PIPELINE_FLAGS` 定义之外的位 [SDK: um/d3d12umddi.h:7886-7891]，同一探针两次读出的值不同，因此这 4 字节不是运行时写的标志，层级 1.0 下运行时交的更可能是 `_0054` [推断]。

驱动据此的读法：层级 11 且构建号不低于 0075 时按 `_0075` 读，另判 `Flags`；层级低于 11 时一律按 `_0054` 读，不读结构之后的 4 字节。读法与判定的次序见 [design.md](design.md) 的"关联从哪里取"。

### 着色器标识

标识是 32 字节（`D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES`），只有光线生成、命中组、未命中与可调用四种导出有标识；单独的命中着色器没有 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5155-5168]。指针与其中的数据在状态对象存续期间有效；导出在状态对象里没有完全解开时返回空。

### 着色器栈大小与缺省管线栈大小

- `GetShaderStackSize` 只对光线生成、命中组、未命中与可调用有效。命中组的三个着色器各自的栈大小要写成 `组名::closesthit`、`::anyhit`、`::intersection`（大小写敏感）逐项查询；不带后缀的命中组名返回 `0xffffffff`。着色器没有完全解开、名字未知或类型不适用时同样返回 `0xffffffff`，返回 32 位的全 1 是为了在求和时不被忽略 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5172-5205]。
- DDI 里这个返回值是 `UINT`，驱动不能返回很大的值 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5205]。
- 缺省管线栈大小由系统在建成时按最坏组合计算：光线生成的最大栈，加 `min(1, depth)` 乘 `max(最近命中, 未命中, 相交 + 任意命中)`，加 `max(depth − 1, 0)` 乘 `max(最近命中, 未命中)`，再加可调用栈的两倍，其中可调用按深度 2 假设 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:2650-2708]。
- `SetPipelineStackSize` 之后派发用新值。运行时丢弃大于等于 `0xffffffff` 的设定值，驱动收不到这样的值 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5244-5245]。

### DispatchRays 的参数

`DispatchRays` 可以在图形与计算命令列表以及 Bundle 上调用；没有设光追管线时行为未定义 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5026-5110]。

- 三维之积不大于 2^30，超过时行为未定义；任一维为 0 时不发线程。
- 四块表的起点按 `D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT`（64 字节）对齐，记录的步长按 `D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT`（32 字节）的倍数给，且在 0 到 4096 字节之间。
- 着色器记录的前 32 字节是标识，其余是应用数据。命中组的记录下标是「实例的描述偏移加光线的记录偏移加几何号乘步长」，未命中与可调用按各自的索引取。
- 命中属性块不超过 32 字节（`D3D12_RAYTRACING_MAX_ATTRIBUTE_SIZE_IN_BYTES`），可声明的最大递归深度是 31 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5403-5425]。
- 光线生成表的记录数恒为 1。
- `SetPipelineState1` 设光追管线，并取消 `SetPipelineState` 设的图形或计算管线状态；反过来也一样 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:5004-5024]。

### 谓词

编程指南的 Predication 一节列出 13 项可被谓词的操作：两类绘制、`Dispatch`、四种拷贝、解析、四种清除与 `ExecuteIndirect`。`DispatchRays` 不在其中 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\predication.md:46-60]。
### 三角形求交

两个三角形共边时只有一个被命中，共享顶点时只算一次。判定按规范的 "Watertightness" 与 top-left 规则 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:2374-2550]。普通的 Möller 算法在共边处会重复命中或漏命中，不能直接使用。

缺省时从光线起点看去顶点顺时针为正面（左手系）[参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4427]。Vulkan 的约定相同 [参考: ext-src\vulkan-docs\chapters\raytraversal.adoc:375-385]。

### 内联光线查询的状态机

`TraceRayInline` 只设参数；`Proceed` 做遍历，遇到非不透明三角形或程序化图元时停下交回着色器；着色器用 `CommitNonOpaqueTriangleHit` 或 `CommitProceduralPrimitiveHit` 提交，用 `Abort` 结束；`Committed*` 与 `Candidate*` 读结果 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1131-1190]。

- 程序化图元没有"不透明"的概念，命中一律交回着色器。
- `ACCEPT_FIRST_HIT_AND_END_SEARCH` 在第一个命中被接受后结束搜索。
- 提交的三角形命中必须是当前候选；提交之后本次查询不再产生更远的命中。

### 拷贝、构建后信息与序列化

- 拷贝的四个模式是克隆、压缩、序列化、反序列化；工具可视化模式只供工具解码 BVH。
- 构建后信息一次调用可以有多个源，输出是连续排列的结构，第 i 个目标地址是 `DestBuffer` 加 i 乘目标字节数。四种类型的目标字节数分别是 8、8、16、8。
- 序列化的头是 `D3D12DDI_SERIALIZED_RAYTRACING_ACCELERATION_STRUCTURE_HEADER_0054`：驱动匹配标识（16 字节 GUID 加 16 字节版本数据）之后三个 64 位数（序列化大小、反序列化后的大小、底层指针个数），共 56 字节。驱动匹配标识按内存里的 16 字节比较 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3872-3962]。
- 源加速结构必须带过 `ALLOW_UPDATE` 才能用于更新。这个标志记在 GPU 内存里，规范要求应用保证 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:4216]，驱动在 CPU 一侧不核对。

## 开发板实测：后端不报光追管线时层级为 0

设 `RK_VK_RT=0`（PanVK 不报告这组扩展，前端按同一判据回答 0）与 `RK_D3D12_LEVEL=11_0`，两个架构各运行探针 `-rtas -force` 与 `-rq -force`。两块 Mali 适配器的结果相同。

- 适配器打开行的末尾是 `rt=0`；`pfnGetCaps` 的 1006 回答 `RaytracingTier=0 (NOT_SUPPORTED)`，原因行写出层级为 0 的依据（写法见 [reference.md](reference.md) 的日志行）。探针读到 `tier=0`、`max_sm=0x68`。
- 预建信息由运行时交给驱动：驱动日志有 `pfnGetRaytracingAccelerationStructurePrebuildInfo` 行，三个大小写 0，每个适配器十次。驱动匹配标识同样交下来，回答 `UNSUPPORTED_TYPE`。
- 运行时拒绝初始状态为加速结构状态的缓冲，返回 `E_INVALIDARG`（0x80070057），不调用驱动。探针在建第一份加速结构缓冲时失败，其后的构建、构建后信息、拷贝、更新与 `-rq` 的各项都在同一步失败。
- 三个命令列表入口没有到达驱动，`ddi stub:` 一行为 0。带光线查询的着色器没有到达驱动；日志里只有 `graphics vs_6_0` 与 `CS sm 6.0` 两种管线状态。
- 所有 `removed=` 都是 0。末行 `-rtas` 为 `RESULT pass=5 fail=10 exit=1`，`-rq` 为 `RESULT pass=5 fail=28 exit=1`；通过的 5 项是 `enum_dxgi`、`enum_dxcore`、`kmt_umdname` 与两个适配器的能力项。

判读：层级为 0 时，运行时仍把预建信息与驱动匹配标识两项设备级查询交给驱动，返回值由驱动决定；加速结构的调用被缓冲创建一步挡住，应用无法取得加速结构缓冲。因此只有后端不报光追管线时才会走到这一档，本驱动回答层级 1.2。

## 开发板实测：层级不为 0 时运行时的调用

缺省设置（不设光追开关），不加 `-force`。两个架构的结果相同。

- 适配器打开行末尾是 `rt=12`；1006 回答 `RaytracingTier=12 (1_2)`，探针读到 `tier=12`。这一节的调用记录取自上板时驱动回答 11 的那一档，回答 12 不改变运行时在这几项上的调用（层级 1.2 的内容另加微贴图与命中对象，不改变加速结构与构建后信息的调用）。
- 两个适配器都建设备成功。运行时没有调用 `pfnCreateStateObject` 与其它光追管线入口。
- 运行时接受加速结构状态的缓冲，交给驱动创建。入参例：`Width=256`、`Flags=0x00000090`（DDI 的 `SHADER_RESOURCE | UNORDERED_ACCESS`，不含 0x2000）、`InitialBarrierLayout=4294967295`（`UNDEFINED`）。`D3D12DDIARG_CREATERESOURCE_0088` 没有初始资源状态字段 [SDK: um/d3d12umddi.h:10870-10890]。
- 构建与构建后信息原样交给驱动。运行时在预建大小为 0 时仍交下构建，没有按预建大小核对目标与草稿。预建信息一项在层级不低于 1.0 时由后端答复三个大小；这一项在开发板上尚未核对——未核实。
- 构建的入参原值：底层结构 0 的目标 `0x1fffa0000`、草稿 `0x1fff70000`，`Type=1`（底层）、`Flags=0x3`（`ALLOW_UPDATE | ALLOW_COMPACTION`），两份三角形几何的 `VertexFormat=6`（`R32G32B32_FLOAT`），`StrideInBytes=12`，顶点缓冲 `0x1fffd0000`。顶层结构 `Type=0`、`Flags=0x2`，四个实例，`InstanceDescs=0x1fffb0000`。原地更新的 `Flags=0x23`，`Source` 等于 `Dest`。
- 构建后信息每次调用一个源，四种类型依次调用；同一结构的四个目标是 `+0x0`、`+0x10`、`+0x18`、`+0x8`，三个结构依次相隔 0x30。
- 屏障由运行时换成 `pfnBarrier`。全局一项的同步与访问是 `0x180d000`、`0xc010`；缓冲一项是 `0x180d000 → 0x200`、`0x10 → 0x800`。
- 拷贝与加速结构 SRV 的入参没有取到：探针在拷贝之前读回构建后信息，当时的驱动不写这些值。带光线查询的管线状态与编译接入也没有到达驱动。
- 所有 `removed=` 都是 0。末行与层级为 0 时相同。

判读：层级不为 0 时建设备成功，运行时把构建与构建后信息原样交给驱动。加速结构、预建信息与驱动匹配标识两项查询、光追管线与 `DispatchRays` 都在层级 1.0 之内，运行时在本模块的调用上不区分层级 1.0 与 1.1；层级 1.1 多出的内容由运行时按层级与程序的调用决定交不交。

## 层级 1.2 的现状

本节写层级 1.2 的内容、开发板上两种运行时对它的处理、驱动报告的取值与 DDI 结构、着色器模型 6.9 的现状，以及两项在软件遍历上的实现方式与还缺的一处前提。本节 `um/d3d12umddi.h` 的行号取自 WDK 10.0.28000.2526，即 D3D12 用户态驱动编译时前插的头；`d3d12.h` 的行号在句中写明所属的 SDK。

### 层级 1.2 的内容

- 层级 1.2 在 1.1 之上增加不透明度微图与着色器执行重排两项 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3213]。
- 两项中涉及着色器代码的部分属于着色器模型 6.9：着色器执行重排全部属于 6.9，不透明度微图仅有一小部分属于 6.9。不透明度微图的非 HLSL 部分已正式发布 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:3213]。
- 着色器执行重排（SER）新增 `HitObject` 与 `MaybeReorderThread`。`HitObject` 把一次 `TraceRay` 分成两步：遍历（含相交与任意命中），以及最近命中或未命中的着色 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1198-1203、1224-1226]。
- 支持光追的设备只要支持着色器模型 6.9，就必须支持 SER，与是否报告层级 1.2 无关 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1231]。
- SER 仅改变 HLSL 与 DXIL，运行时无需改动 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1229]。
- 不透明度微图（OMM）：把一个三角形按重心坐标均分成 4^N 个微三角形，每个微三角形记 1 位或 2 位状态 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1336、1458-1466]。
- OMM 数组是单独构建的结构。构建、预建信息、构建后信息与拷贝都复用加速结构的接口；底层结构的几何按三角形引用 OMM 数组的一项 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1360-1392]。
- 光追管线以管线标志 `ALLOW_OPACITY_MICROMAPS` 启用 OMM。未设该标志而遍历遇到 OMM 时，行为未定义 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1396-1399]。
- 命中按 OMM 分类：不透明时提交，透明时忽略并继续遍历，未知时调用任意命中着色器 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1401-1405]。
- 光线与实例的强制不透明标志在分类之后才生效，透明的微三角形不会变成命中 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1414-1416]。
- 内联光线查询以 `RayQuery` 的第二个模板参数启用 OMM，该参数从着色器模型 6.9 起才有。更早的着色器在创建状态对象时以标志启用 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1427-1434]。
- HLSL 的 `RayFlag::ForceOMM2State` 与 HLSL 子对象里的 `AllowOpacityMicromaps` 需要着色器模型 6.9 [参考: ext-src\ms-hlsl-specs-sm69\0024-opacity-micromaps.md:299-304]。

### 运行时与 SDK 一侧

| 运行时 | `D3D12SDKVersion` | 1006 的 `RaytracingTier` | 1095 | 着色器模型 6.9 正式版 |
|---|---|---|---|---|
| 开发板的系统运行时 `D3D12Core.dll` 10.0.26100.9457（ARM64X） | 616 | 负值时写校验串；不小于 13 时按 12 记下；12 原样接受 | 未见查询 | 不识别 `0x00060095`，截到 6.8 |
| Agility SDK 1.620.2 的 `D3D12Core.dll`（ARM64） | 620 | 负值时写校验串；大于 12 时按 12 记下；12 原样接受 | 协商到 0118 档时查询 | 协商到 0120 档才承认 |

- `D3D12SDKVersion` 是两个 DLL 导出的常量。
- `RaytracingTier` 的核对在 `VersionedDeviceData::ValidateAndClampD3D12Options`。依据是按公开符号的静态反汇编，系统运行时的 ARM64 与 ARM64EC 两份代码和 1.620.2 都查过。校验串是 `Driver filled out an invalid value in D3D12DDI_D3D12_OPTIONS_DATA::RaytracingTier.`。两个运行时都原样接受 12。
- 两个运行时的着色器模型一致性核对（`VersionedDeviceData::QueryShaderModel66AndLater`）与光追有关的仅两条：层级高于 1.0 时要 6.5，层级不为 0 时要 6.3。其中没有"层级 1.2 要 6.9"一条。当驱动报告 12 而最高着色器模型为 6.8 时，运行时不拒绝，也不降低层级（依据两个运行时的静态反汇编）。本驱动两条都满足：报出的最高着色器模型是 6.9。
- 系统运行时的二进制里没有 `ShaderExecutionReorderingActuallyReorders` 一串，也没有以 1095 调用驱动 `pfnGetCaps` 的代码，由此判断它不查询 1095 [推断]。
- 1.620.2 在 `CDevice::LLOCompleteLayerConstruction` 里查询 1095。查询前比较协商档的序号：0109、0110、0111、0118 四档对应的能力查询，门槛依次是 `0x45`、`0x46`、`0x47`、`0x4e`。因此 1095 要求协商到 0118 档 [推断]。本驱动在 1095 回答假，与重排为空操作的实现一致。
- 当 1095 回答为真而最高着色器模型低于 6.9 时，1.620.2 写 `Driver filled out an invalid value in D3D12DDI_D3D12_OPTIONS_118::ShaderExecutionReorderingActuallyReorders.`，并把这一项改为假。
- 6.9 正式版的识别：系统运行时的部分见[运行时对能力的查询](../../loading/caps/platform.md)的"现装运行时识别 6.9 正式版的范围"；1.620.2 的 0120 门槛是开发板实测，见[着色器模型 6.9](../../sm6/sm69/README.md)的"已知限制"。

两套头文件里的 API：

- Windows SDK 10.0.26100.7705 的 `um/d3d12.h` 已有层级 1.2 与 OMM 的 API：`D3D12_SDK_VERSION` 为 616；有 `D3D12_RAYTRACING_TIER_1_2`、管线标志 `ALLOW_OPACITY_MICROMAPS`（`0x400`）、几何类型 `OMM_TRIANGLES`、结构类型 `OPACITY_MICROMAP_ARRAY` 与光线标志 `D3D12_RAY_FLAG_FORCE_OMM_2_STATE` [SDK: um/d3d12.h:1280、2751、14415、14570、14707、14941]。
- 这份头没有 `D3D12_FEATURE_D3D12_OPTIONS22` 与 `ShaderExecutionReorderingActuallyReorders`（全文搜索）。
- Agility SDK 1.620.2 的 `d3d12.h` 另有 `D3D12_FEATURE_D3D12_OPTIONS22`（65）及其 `ShaderExecutionReorderingActuallyReorders` 字段 [SDK: build/native/include/d3d12.h:2756、3329]。
- 1.620.2 的 `d3d12.h` 还有着色器模型 6.9 以前的着色器启用 OMM 的两个标志：`D3D12_PIPELINE_STATE_FLAG_RAYQUERY_ALLOW_OPACITY_MICROMAPS_ON_PRE_SM69_SHADERS`（`0x80`）与 `D3D12_STATE_OBJECT_FLAG_RAYQUERY_ALLOW_OPACITY_MICROMAPS_ON_PRE_SM69_SHADERS`（`0x800`）[SDK: build/native/include/d3d12.h:2575、15415]。

运行时的装载：

- 当应用声明的 SDK 版本不高于系统运行时的版本时，`d3d12.dll` 使用系统运行时；更高时从应用目录装载 Agility SDK 的 `D3D12Core.dll` [参考: ext-src\DirectX-Specs\d3d\D3D12Redistributable.md:150、219-221]。
- 系统运行时与 Windows SDK 10.0.26100.7705 的头同为 616，OMM 的 API 由系统运行时提供 [推断]。开发板实测：系统运行时与 Agility 1.620.2 两遍都把 OMM 的构建、预建信息与构建后信息原样交给驱动。
- 开发板上应用本地装载 Agility SDK 1.620.2 已运行通过：探针 `d3d12probe-agility.exe` 装载自带的 `D3D12\D3D12Core.dll`，日志为 `sdk=620`，见[版本协商的测试](../../loading/versions/testing.md)。
- 预览版 1.722.1 要求开发者模式，开发板不打开开发者模式，见[视频处理查找表的设计](../../../video/d3d12-video/lut/design.md)。
- 1.620.2 的调试层在设备层级低于 1.2 时拒绝 OMM。`d3d12SDKLayers.dll` 的两条校验串是 `D3D12_RAYTRACING_GEOMETRY_DESC.Type D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES requires raytracing tier 1.2.` 与 `… D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY requries raytracing tier 1.2.`（拼写按原文）。驱动报告 12 之后调试层不再拒绝；不开调试层时核心运行时不做这项核对。

### 驱动报告的取值与 DDI 结构

| 项 | DDI | 取值 | 本驱动的现状 |
|---|---|---|---|
| 1006 的 `RaytracingTier` | `D3D12DDI_D3D12_OPTIONS_DATA_0054` 的 `RaytracingTier` [SDK: um/d3d12umddi.h:7712-7732] | `D3D12DDI_RAYTRACING_TIER_1_2`，12 [SDK: um/d3d12umddi.h:7703-7709] | 回答 12（`d3d12_caps_rules.h` 的 `d3d12_caps_rt_for_adapter`） |
| 1095，`D3D12DDICAPS_TYPE_OPTIONS_0118` | `D3D12DDI_OPTIONS_DATA_0118` 的 `ShaderExecutionReorderingActuallyReorders` [SDK: um/d3d12umddi.h:154、14994-14998] | 不重排时为假 | 回答假（`d3d12_caps.c` 的 `caps_options_0118`） |
| 1012 的 6.9 正式版 | `D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118` [SDK: um/d3d12umddi.h:3510] | `0x00060095` | 驱动报告 0118 档，列出这一项 |
| 管线配置 1 的 `Flags` | `D3D12DDI_RAYTRACING_PIPELINE_FLAG_ALLOW_OPACITY_MICROMAPS_0110` [SDK: um/d3d12umddi.h:7910-7916] | `0x400` | 收下，换成 Vulkan 的同名管线标志（`d3d12_rtso_rules.h`） |

OMM 的输入经已有的 `_0054` 入口交给驱动，DDI 没有新增入口。构建、预建信息、构建后信息与拷贝四个函数原型不变 [SDK: um/d3d12umddi.h:8297-8313、8344]。新增的取值都在已有的枚举与联合体里，名字以 `_0110` 结尾：

| 项 | DDI 名 | 取值 | 依据 |
|---|---|---|---|
| 结构类型 | `D3D12DDI_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY_0110` | 2 | [SDK: um/d3d12umddi.h:8111-8116] |
| OMM 数组的输入 | `D3D12DDI_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC_0110`：直方图、输入缓冲与逐项描述 | — | [SDK: um/d3d12umddi.h:8134-8162] |
| 逐项描述 | `D3D12DDI_RAYTRACING_OPACITY_MICROMAP_DESC_0110`：字节偏移、16 位细分级、16 位格式 | — | [SDK: um/d3d12umddi.h:8054-8059] |
| 格式 | `OC1_2_STATE`、`OC1_4_STATE` | 1、2 | [SDK: um/d3d12umddi.h:8048-8052] |
| 几何类型 | `D3D12DDI_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES_0110` | 2 | [SDK: um/d3d12umddi.h:7967-7972] |
| 几何描述 | `D3D12DDI_RAYTRACING_GEOMETRY_OMM_TRIANGLES_DESC_0110`：三角形描述，加下标缓冲、下标格式、基址与 OMM 数组地址 | — | [SDK: um/d3d12umddi.h:8061-8073] |
| 特殊下标 | `FULLY_TRANSPARENT`、`FULLY_OPAQUE`、`FULLY_UNKNOWN_TRANSPARENT`、`FULLY_UNKNOWN_OPAQUE` | −1～−4 | [SDK: um/d3d12umddi.h:8032-8038] |
| 实例标志 | `FORCE_OMM_2_STATE_0110`、`DISABLE_OMMS_0110` | `0x10`、`0x20` | [SDK: um/d3d12umddi.h:7974-7983] |
| 构建标志 | `ALLOW_OMM_UPDATE_0110`、`ALLOW_DISABLE_OMMS_0110`、`ALLOW_DATA_ACCESS_0110` | `0x40`、`0x80`、`0x100` | [SDK: um/d3d12umddi.h:8087-8099] |
| 序列化 | `D3D12DDI_SERIALIZED_RAYTRACING_ACCELERATION_STRUCTURE_HEADER_0110` 与 OMM 块 | — | [SDK: um/d3d12umddi.h:8238-8267] |
| OMM 数组的构建后信息 | `CURRENT_SIZE`、`TOOLS_VISUALIZATION` | 0、1 | [SDK: um/d3d12umddi.h:8315-8335] |

- 这些名字的后缀是 0110。本驱动版本档表的最低一档是 0110，任一协商结果都包含它们。
- 三个 0110 构建标志不按位掩码下传：`ALLOW_OMM_UPDATE`（`0x40`）与 `ALLOW_DISABLE_OMMS`（`0x80`）与 Vulkan 的第 6、7 位同值，`ALLOW_DATA_ACCESS`（`0x100`）在 Vulkan 里是第 11 位，而 Vulkan 的第 8 位是 `ALLOW_OPACITY_MICROMAP_DATA_UPDATE_BIT_EXT`。本驱动按名字逐位换算；`ALLOW_DATA_ACCESS` 维持起点的处理，取三角形顶点位置的数据访问不实现，这一位拒绝。
- WDK 10.0.28000.2526 定义的最高档是 0119，没有 0120 [SDK: um/d3d12umddi.h:15013-15014]。
- 着色器模型 6.9 以前的着色器启用 OMM 的标志没有 DDI 定义：`D3D12DDI_STATE_OBJECT_FLAGS` 仅有 `0x1`、`0x2`、`0x4` [SDK: um/d3d12umddi.h:7786-7795]，`D3D12DDI_PIPELINE_STATE_FLAGS` 仅有 `0x4`、`0x8` [SDK: um/d3d12umddi.h:12074-12079]。遍历的 OMM 分类因此常开，不按这两版标志挑选。
- SER 没有 DDI 入口与结构，仅有 1095 一项能力；`HitObject` 与 `MaybeReorderThread` 以 DXIL 操作交给驱动。

### 着色器模型 6.9 的现状

- 驱动一侧的截断：当驱动报告的 DDI 构建号低于 118 时，`d3d12_sm_rules_cap_for_ddi`（`d3d12_sm_rules.h`）把 6.9 截到 6.8。原因是 6.9 正式版的取值 `D3D12DDI_SHADER_MODEL_6_9_RELEASE_0118` 要求 0118 档。
- 本驱动报告 118（`d3d12_ddi_version.h` 的 `D3D12_DDI_BUILD_HIGHEST`），驱动一侧不截断，1012 列出 6.9。
- 应用得到 6.8 的原因在运行时：系统运行时不识别 `0x00060095`；1.620.2 在协商到 0118 档时把 6.9 截到 6.8。
- 放开的条件有两条。一是微软公开定义 0120 档的 WDK 头，驱动加入 0119、0120 两档，并把 6.9 正式版的门槛改为 0120。二是应用随带 Agility SDK 1.620.2 或更新的运行时。
- 系统运行时 10.0.26100.9457 在任何驱动回答下都报告 6.8。
- `longVector` 一级：6.9 的七条条件都已满足，`longVector` 不构成阻碍。PanVK 报告 `VK_EXT_shader_long_vector` 与 `longVector`（`panvk_vX_physical_device.c`），`maxVectorComponents` 为 1024，内部逻辑设备启用它。开发板上驱动日志为 `shader model 6.9 (no condition unmet)`，见[着色器模型 6.9 的测试](../../sm6/sm69/testing.md)的验证记录。
- 本驱动在 1006 回答层级 1.2，在 1012 列出 6.9。当某个运行时承认本驱动的 6.9 时，SER 即为必需 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1231]；命中对象已完整实现，重排为空操作是规范允许的实现。

### SER 在翻译链上的现状

| 环节 | 现状 | 依据 |
|---|---|---|
| HLSL 到 DXIL | 本机 Vulkan SDK 1.4.363.0 的 dxc 1.9.0.5512 把 `HitObject::TraceRay`、`MaybeReorderThread` 与 `HitObject::Invoke` 编成 `lib_6_9` 的 `dx.op.hitObject_TraceRay`、`dx.op.maybeReorderThread` 与 `dx.op.hitObject_Invoke` | 本机编译的结果 |
| DXIL 到 SPIR-V | dxil-spirv 把 DXIL 操作 262～289 共 28 个译成 `SPV_EXT_shader_invocation_reorder` 的指令，声明能力 `ShaderInvocationReorderEXT`（5388）。版本是 mesa 树钉住的一版，见 [dxil-spirv 接入的接口与来源](../../shaders/dxil-spirv/reference.md) | [参考: ext-src\dxil-spirv\dxil.hpp:497-524]；[参考: ext-src\dxil-spirv\opcodes\opcodes_dxil_builtins.cpp:298-326] |
| SPIR-V 到 NIR | 前端接受命中对象类型、`HitObjectAttributeEXT` 存储类与全部 `OpHitObject*EXT`、`OpReorderThreadWith*EXT`，换成 `hit_object_*` 内建；能力 5388、5381、6032 与执行模式 6031 一并接受 | [着色器模型 6.x 编译缺口的设计](../../../umd-common/shader-compiler/sm6-gaps/design.md)的"着色器执行重排与不透明度微图的 SPIR-V 前端" |
| 编译入口的能力核对 | 能力 5388 与 5381 随两个扩展的启用放行：内部逻辑设备启用 `VK_EXT_ray_tracing_invocation_reorder` 与 `VK_EXT_opacity_micromap` 之后，声明这两条能力的码流通过（`panvk_d3d12_shader.c` 的 `panvk_d3d12_spirv_caps_supported`） | [参考: mesa/src/vulkan/registry/vk.xml:32245-32247] |
| PanVK 的光追降低 | 命中对象降成功能局部变量，单体路径与循环调度路径都成立；重排提示删除（`panvk_nir_lower_hit_objects.c`） | [光线追踪的设计](../../advanced/raytracing/design.md)的"命中对象" |

dxil-spirv 对内联光线查询的 OMM 标志发出 `SPV_KHR_opacity_micromap` [参考: ext-src\dxil-spirv\dxil_converter.cpp:7268-7314]；本驱动用 EXT 版扩展，启用它之后 `OpRayQueryProceedKHR` 总用微贴图数据，翻译时不打开给 6.9 以前着色器用的那个强制执行模式的选项（[dxil-spirv 接入的设计](../../shaders/dxil-spirv/design.md)的"翻译选项"）。

**D3D12 SER 待 0120 档**：两种运行时都把着色器模型 6.9 截到 6.8，D3D12 应用无法创建带 `HitObject` 的着色器。因此 SER 只在主机侧验证：`lib_6_9` 的语料经状态对象的建立入口译成 SPIR-V，再在主机解释器上执行并与普通 `TraceRay` 的一份对照。微软公开 0120 档的 WDK 头、驱动加入 0119 与 0120 两档之后补一片开发板切片。

### 在软件遍历上的实现

Mali-G610 没有光线追踪单元，BVH 的构建与遍历在计算着色器中完成，见[建筑与遍历不依赖的硬件](#建筑与遍历不依赖的硬件)。OMM 的四项都可用，做法见[光线追踪的设计](../../advanced/raytracing/design.md)的"不透明度微图"：

1. OMM 数组的驱动格式：64 字节头、逐项描述与按"细分级 × 格式"分组的数据区。起点按 128 字节对齐，细分级上限 12 [SDK: um/d3d12.h:1231、1233]；预建大小由直方图求出。
2. 底层结构里的链接：每份几何一项 16 字节的 OMM 链接表，位置记在头部的 `instance_offset`；三角形叶结点的 `reserved[0]` 是下标、`reserved[1]` 表示是否带链接。软件求交不读这三个字，遍历的其余部分不受影响。
3. 遍历：三角形命中后，按重心坐标求微三角形的编号，取 1 位或 2 位状态；光线标志 `0x400` 或实例的 `FORCE_OMM_2_STATE` 把四态折成两态 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1466-1472]；实例带 `DISABLE_OMMS` 时按几何的不透明位判定 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1418]。分类的结果交给 `panvk_rt_hit_is_opaque` 合成强制位。
4. OMM 数组与引用它的底层结构的拷贝、序列化、构建后信息与工具可视化：拷贝与构建后信息按头部的魔数区分两种结构。

- Vulkan 的 `VK_EXT_opacity_micromap` 采用相同的两种格式与四个特殊下标取值 [参考: mesa/src/vulkan/registry/vk.xml:13322-13329]，微三角形数据按编号从低位到高位打包。
- Vulkan 规范的附录给出重心坐标到下标的参考代码，本驱动的编号函数逐句移植 [参考: ext-src\vulkan-docs\appendices\VK_EXT_opacity_micromap.adoc:86-143]。
- SER 的重排不做，理由有三条：
- 重排要在线程之间交换每个线程的全部存活状态（载荷、`HitObject` 与光线生成着色器的局部变量），并按键排序。Mali-G610 没有排序与线程迁移的硬件，交换须经共享内存或显存，代价不低于所得的执行一致性 [推断]。
- 规范允许 `MaybeReorderThread` 为空操作，设备可以不重排 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1226-1227、1275-1280]；SER 提案的写法相同 [参考: ext-src\ms-hlsl-specs-sm69\0027-shader-execution-reordering.md:1558-1563]。
- 层级 1.2 要求支持 SER，SER 的最小实现是空操作。因此规范允许报告层级 1.2 而重排为空操作，此时 1095 回答假。
- `HitObject` 的语义与是否重排无关，仍须实现：`HitObject::TraceRay` 只做遍历，`HitObject::Invoke` 做着色 [参考: ext-src\DirectX-Specs\d3d\Raytracing.md:1224-1226]。

### 现状一览

| 项 | 现状 | 缺口的来源 |
|---|---|---|
| 运行时接受层级 12 | 满足：系统运行时与 1.620.2 都原样接受 | — |
| OMM 的 API | 满足：Windows SDK 10.0.26100.7705 的头与系统运行时同为 616 | — |
| OMM 的 DDI 结构 | 满足：WDK 10.0.28000.2526 | — |
| OMM 的构建、遍历、拷贝与序列化 | 实现：OMM 数组、链接、分类、五种拷贝与两版序列化都可用 | — |
| SER 的 DXIL 到 SPIR-V | 满足：dxil-spirv | — |
| SER 的 SPIR-V 到 NIR 与 PanVK 的降低 | 实现：命中对象的两条路径都成立，重排为空操作 | — |
| 应用创建 6.9 的着色器（SER 全部、OMM 的 HLSL 部分） | 不满足：系统运行时不识别 6.9 正式版；1.620.2 要 0120 档，WDK 尚未公开 0120 | 微软未开放 |
| 着色器模型 6.9 以前的着色器启用 OMM 的标志 | 不满足：DDI 没有定义 | 微软未开放；遍历的 OMM 分类常开，效果相同 |

## Vulkan 一侧的规范条文

### 加速结构与序列化

- 加速结构的序列化头由规范规定：驱动 UUID、兼容 UUID、序列化大小、反序列化后的大小、底层指针个数；底层指针数组紧跟在头之后 [参考: ext-src\vulkan-docs\chapters\accelstructures.adoc:3036-3072]。本驱动的序列化大小按"结构本体 + 56 字节头 + 8 字节乘底层指针个数"计算，不做 128 字节对齐那一段，理由见格式头。
- 克隆与压缩都不改结点号：结点号与父链接是相对结构起点的偏移。
- 反序列化之后的加速结构要能直接用；本驱动把序列化数据里的底层结构绝对地址换回结点号。

### 构建与更新

- 构建模式分"构建"与"更新"。更新只改叶结点的坐标，拓扑不变；带 `ALLOW_UPDATE` 的结构才能更新。
- 压缩只能用于带 `ALLOW_COMPACTION` 的结构，压缩后的结构与当前大小相同（本格式的结点不重排）。
- 草稿偏移的对齐由 `minAccelerationStructureScratchOffsetAlignment` 回答，本驱动报 128。

### 遍历

- 光线的可见性掩码：实例的掩码高 8 位与光线的掩码相与，为 0 时跳过该实例 [参考: ext-src\vulkan-docs\chapters\raytraversal.adoc:332-333]。
- 命中是否按不透明处理由几何的不透明位、实例标志与光线标志三方折算；四个剔除标志与两个强制标志按规范互斥 [参考: ext-src\vulkan-docs\chapters\raytraversal.adoc:492-493]。
- 三角形求交的水密性要求与 DXR 相同，共边只命中一个。
- 正反面约定与 D3D12 相同：从光线起点看去顶点顺时针为正面。

### 光追管线

- 递归深度：着色器从 API 直接调用时深度为 0，经管线 trace ray 指令执行的着色器深度加 1；应用不得发出深度超过管线 `maxPipelineRayRecursionDepth` 的光线。可调用着色器的递归没有显式上限，上界由栈大小决定 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:88-109]。
- 着色器表的地址：命中记录的地址是"命中表基址 + 步长 × (实例的 SBT 记录偏移 + 几何号 × sbtRecordStride + sbtRecordOffset)"，未命中记录是"未命中表基址 + 步长 × missIndex" [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:790-812、835-862]。
- 每条记录的前 `shaderGroupHandleSize` 字节是组句柄，其余是应用数据。句柄全 0 的零组等价于"全部着色器都是 `VK_SHADER_UNUSED_KHR`"的组 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:660-665]。
- `sbtRecordOffset` 与 `sbtRecordStride` 只取低 4 位，`missIndex` 只取低 16 位；实例的 SBT 记录偏移是实例结点里的 24 位。RADV 与 lavapipe 的同一写法见 [参考: mesa/src/amd/vulkan/nir/radv_nir_rt_stage_monolithic.c:316-322]。
- 组句柄的大小恰为 32 字节。`maxShaderGroupStride` 不小于 4096，`shaderGroupBaseAlignment` 不大于 64，`shaderGroupHandleAlignment` 不大于 32，`shaderGroupHandleCaptureReplaySize` 不大于 64，`maxRayDispatchInvocationCount` 不小于 2^30，`maxRayHitAttributeSize` 不小于 32 [参考: ext-src\vulkan-docs\chapters\limits.adoc:7259-7263、7291-7294]。
- 派发的上限：`width` 不大于 `maxComputeWorkGroupCount[0] × maxComputeWorkGroupSize[0]`，高与深同理；三者之积不大于 `maxRayDispatchInvocationCount` [参考: ext-src\vulkan-docs\chapters\commonvalidity\trace_rays_limits_common.adoc:8-23]。本驱动报告的每维工作组数是 65535，`maxRayDispatchInvocationCount` 是 2^30，两者决定派发要折成工作组网格。
- 间接派发的两种命令结构：`vkCmdTraceRaysIndirectKHR` 的三个维度在 `VkTraceRaysIndirectCommandKHR` 里，`vkCmdTraceRaysIndirect2KHR` 的整份 `VkTraceRaysIndirectCommand2KHR` 由应用给出 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:336-506]。
- 管线的缺省栈大小按规范公式计算：光线生成的最大栈，加 `min(1, depth)` 乘以下面三个值的最大者（最近命中的栈、未命中的栈、相交与任意命中之和），加 `max(0, depth − 1)` 乘以最近命中与未命中的较大者，再加可调用栈的两倍 [参考: ext-src\vulkan-docs\chapters\raytracing.adoc:921-945]。
- 组栈大小查询按 `VkShaderGroupShaderKHR` 取组里那一类着色器的栈大小 [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:7888-7890]。管线带 `VK_DYNAMIC_STATE_RAY_TRACING_PIPELINE_STACK_SIZE_KHR` 时，`vkCmdSetRayTracingPipelineStackSizeKHR` 设置的值在后续光追命令上生效，应用给出的值必须覆盖任何动态执行路径的栈用量 [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:6250-6256、7950-7965]。
- 链接管线库时，各库的 `maxPipelineRayRecursionDepth` 与最终管线相等，各库 `pLibraryInterface` 的两个上限（载荷与命中属性）也与最终管线相等 [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:6971-6985]。从库取出的组句柄在链接它的管线里相同。
- 内部缓存缺少对应项时，`vkCreatePipelineBinariesKHR` 可以返回 `VK_PIPELINE_BINARY_MISSING_KHR` [参考: ext-src\vulkan-docs\chapters\pipelines.adoc:9368-9373]。
- 建管线时带 `VK_PIPELINE_CREATE_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR` 或 `..._SKIP_AABBS_BIT_KHR` 的管线不遍历对应的图元类型，等价于给每一次 `TraceRay` 上 `SKIP_TRIANGLES` 或 `SKIP_PROCEDURAL_PRIMITIVES` [参考: ext-src/vulkan-docs/chapters/pipelines.adoc:676-690]。
- `vkCmdTraceRaysIndirect2KHR` 要 `VK_KHR_ray_tracing_maintenance1` 的 `rayTracingPipelineTraceRaysIndirect2` 特性；物理设备没有报告这一项时不能启用，否则建设备被 `vk_physical_device_check_device_features` 拒绝 [参考: ext-src/vulkan-docs/chapters/raytracing.adoc:336-506]。

### PanVK 的条件

- 子组宽 16。公共构建代码按子组宽配置各步的工作组，基数排序按 16 配置。
- 公共构建代码需要 `subgroupSizeControl`、`computeFullSubgroups`、`shaderInt64`、`shaderInt16`、`shaderInt8`、16 与 8 位存储、`scalarBlockLayout`、`vulkanMemoryModel` 与 `bufferDeviceAddress`，这些 PanVK 都已报告。
- 基数排序的 `scatter` 一步缺省用投票模拟 `match`，不需要 `GL_NV_shader_subgroup_partitioned`。
- 五份 `.comp`（编码、头部、更新、拷贝与可视化解码）由 glslang 在构建时编成 `*.spv.h`，目标环境是 SPIR-V 1.5。

### 建筑与遍历不依赖的硬件

Mali-G610 没有光线追踪单元，也没有加速结构的硬件遍历或求交指令。驱动不使用 `ds_bvh_stack_rtn` 一类的硬件栈，栈由软件代码管理。

## 开发板实测：光追的性能读数

测法与判法见 [design.md](design.md) 的"性能的取法"。GPU 夹在 594 MHz，全程内核日志没有错误级的行、页错误、超时恢复与温控降档行。单位：微秒，每格"中位数 `[最小值, 最大值]`"。

### 性能基线

旋钮取未启用优化的取值（光追管线私有栈 76 项、按行排布、不产生 `box16`、拓扑照公共运行时、构建立即录），`vkray -perf` 同一片里两遍：

| 用例 | 第一遍 | 第二遍 | 预建大小 | 压缩后大小 | 命中 | `checksum_id` |
|---|---|---|---|---|---|---|
| `build_m256_none` | 38592.8 `[38411.6, 38913.9]` | 38381.9 `[38290.3, 38494.8]` | 20796992 | 17971264 | — | — |
| `build_m256_fast_trace` | 38607.3 `[38347.5, 38929.0]` | 38414.5 `[38332.3, 38520.1]` | 20796992 | 17971264 | — | — |
| `build_m256_fast_build` | 16813.1 `[16659.4, 16977.9]` | 16824.8 `[16691.8, 16865.0]` | 20796992 | 17551424 | — | — |
| `build_m256_allow_update` | 16939.7 `[16817.5, 17019.6]` | 16821.0 `[16792.7, 16940.0]` | 20796992 | 17551424 | — | — |
| `update_m256` | 2518.8 `[2515.6, 2535.5]` | 2527.6 `[2505.7, 2550.9]` | 20796992 | 17551424 | — | — |
| `build_tlas_8x8` | 1188.8 `[1183.3, 1197.9]` | 1191.2 `[1186.8, 1196.7]` | 14720 | 11904 | — | — |
| `build_tlas_64x64` | 3010.0 `[2995.1, 3022.0]` | 3008.3 `[2997.5, 3009.4]` | 928640 | 753792 | — | — |
| `build_m64_x16_calls` | 81078.1 `[80981.8, 81258.3]` | 81065.8 `[81012.8, 81199.7]` | 20800512 | 18019328 | — | — |
| `build_m64_x16_batch` | 72031.2 `[71965.8, 72185.8]` | 71897.3 `[71822.9, 72035.8]` | 20800512 | 18019328 | — | — |
| `trace_primary` | 67475.6 `[67395.1, 68144.1]` | 67916.9 `[67562.5, 67960.1]` | — | — | 500980 | `0xa01b1725` |
| `trace_scatter` | 123879.9 `[123669.0, 124370.8]` | 124211.8 `[123664.9, 124472.3]` | — | — | 271059 | `0x68ea0321` |
| `rq_primary` | 59412.5 `[59093.1, 63684.3]` | 59461.2 `[59125.5, 59715.0]` | — | — | 500980 | `0xa01b1725` |
| `rq_scatter` | 104760.8 `[104455.5, 105010.5]` | 104565.1 `[104403.3, 104886.8]` | — | — | 271059 | `0x68ea0321` |

- `δ` = 0.71%（`build_m256_allow_update` 两遍中位数之差），`θ` = max(5%, 2δ) = 5%。
- 预建大小与 [design.md](design.md) "结构大小的算式"手算的值相同：`M256` 20,796,992 字节，`T(8, M256)` 14,720 字节，`T(64, M64)` 928,640 字节，16 份 `M64` 是 16 × 1,300,032 字节。光追管线与光线查询的命中号逐条相同。
- 两个 DXR 样例窗口模式下各两遍，帧时间中位数都是 16.67 ms（帧率 60.00，即显示器的刷新率）：`DXGI_PRESENT_ALLOW_TEARING` 没有让帧率越过刷新率，只有个别 1 秒窗口到 75～91。这组读数只能判不退，判不出改进。

### 旋钮对照

每步一个旋钮，相对同一片里旋钮未设的基准步比较，同一个驱动两遍；百分数是中位数之差，两遍依次写。四步正确性（候选值同时打开时 `vkray -strict`、`d3d12probe -rtp`、`-rq`、`-rtas`）两遍都全部通过，各步的 `checksum_id` 都与基线相同。

| 旋钮取值 | 构建用例 | 遍历用例 | 结论 |
|---|---|---|---|
| `RK_VK_RT_STACK=16,auto` | 不运行 | `trace_primary` −5.45%、−6.25%，`trace_scatter` −7.00%、−7.33%（都判改进）；光线查询两例 +0.0%～+0.4% | 改进，采用 |
| `RK_VK_RT_STACK=8,auto` | 不运行 | `trace_primary` −6.91%、−6.77%（改进），`trace_scatter` −3.68%、−3.79%（持平） | 不全改进 |
| `RK_VK_RT_STACK=32,auto` | 不运行 | `trace_primary` −4.50%（持平）、−5.34%，`trace_scatter` −6.68%、−7.04% | 不全改进 |
| `RK_VK_RT_STACK=private,8`、`private,16`、`private,32` | 不运行 | 四例都在 ±0.5% 以内 | 持平 |
| `RK_VK_RT_SWIZZLE=1` | 不运行 | `trace_primary` −1.02%、−1.46%，`trace_scatter` −2.09%、−2.69%，光线查询两例 ±0.4% 以内 | 持平 |
| `RK_VK_RT_BOX16=1` | `build_m256_fast_build` +12.75%、+11.79% 与 `build_tlas_64x64` +7.38%、+7.07% 判退步，其余 −1.0%～+5.2% | 光追管线 +11.7%～+18.8%，光线查询 +13.9%～+21.6% | 退步 |
| `RK_VK_RT_BUILD=lbvh,lbvh` | 非快速构建的各例 −22.7%～−64.0%（改进）；已经是 LBVH 的两例与更新持平 | `trace_primary` +21.90%、+21.48%（退步），光线查询两例 −8.2%～−10.5% | 矛盾，不采用 |
| `RK_VK_RT_BUILD=ploc,ploc` | `build_m256_fast_build` 与 `_allow_update` +126.0%～+128.3%，`update_m256` +35.7%、+34.8% | 持平 | 退步 |
| `RK_VK_RT_BUILD=hploc,auto` | 按非法值取缺省，各例持平 | 持平 | 不可用 |

- 批量合并的依据是 Vulkan 一侧同一种对比：16 份 `M64` 一次调用对 16 次调用，`build_m64_x16_batch` 72034.1 `[71923.5, 72170.0]` 对 `build_m64_x16_calls` 81113.1 `[81027.0, 81172.6]`，第二遍 71983.6 对 81039.3，快 11.2%，两遍都是最大值低于对方的最小值。`RK_D3D12_RT_BATCH=1` 时 `d3d12probe -rtas`、`-rq`、`-rtp` 全部通过。
- 旋钮未设时 `vkray -perf` 两遍的各用例相对基线在 −0.65%～+1.92% 之间，全部持平；光追管线两个遍历用例慢 0.96%～1.92%，在门槛之内，原因未查。
