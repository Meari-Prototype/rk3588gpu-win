# 设计

WDDM 2.0、2.1、2.2、2.6 四档的设备函数表怎么填、建设备怎么分派、2.1 起的新槽与能力类型怎么回答，以及运行时的判据。

## 表结构

四张表逐档在前一张之后追加，前部同名同序同偏移：

| 表 | 项数（本构建） | 相对前一档 |
|---|---|---|
| `D3DWDDM2_0DDI_DEVICEFUNCS` | 168 | 在 1.3 表的 164 项之后加 4 项；12 个槽换签名 |
| `D3DWDDM2_1DDI_DEVICEFUNCS` | 170 | 加 `pfnAcquireResource`、`pfnReleaseResource`；重定位入口换 2.1 表指针 |
| `D3DWDDM2_2DDI_DEVICEFUNCS` | 174 | 加 `pfnCalcPrivateShaderCacheSessionSize`、`pfnCreateShaderCacheSession`、`pfnDestroyShaderCacheSession`、`pfnSetShaderCacheSession`；重定位入口换 2.2 表指针 |
| `D3DWDDM2_6DDI_DEVICEFUNCS` | 176 | 加 `pfnQueryScanoutCaps`、`pfnPrepareScanoutTransformation`；重定位入口换 2.6 表指针 |

- 项数按本构建编入的成员数算。文档与头文件里常写的 170/172/176/178 把两处 `#ifdef D3D10PSGP`（`pfnResetPrimitiveID`、`pfnSetVertexPipelineOutput`）也算上了；本构建的 WDK 头不定义 `D3D10PSGP`，这两个槽没有编入。`static_assert(sizeof(...))` 核的是实际项数。
- 2.0 的 4 个新项是 `pfnSetHardwareProtection`、`pfnGetResourceLayout`、`pfnRetrieveShaderComment`、`pfnSetHardwareProtectionState` `[SDK: um/d3d10umddi.h:6068-6072]`。
- 2.0 的 12 个换签名槽：SRV 的大小与建立、RTV 的大小与建立、UAV 的大小与建立、光栅状态的大小与建立、查询的大小与建立（五组各 2 项）、`pfnFlush`、`pfnRelocateDeviceFuncs`。
- 前部同序由 `DeviceFuncsWddm.cpp` 的 `static_assert(offsetof(...))` 逐档核对：高频段起止、中频段起点、低频段起点、11.1 段起点、1.3 段起点、2.0 段起点与各档的表尾；每一档的新项起点等于前一档的 `sizeof`，整表差值等于新项的指针大小之和。2.1～2.6 的接口值常量由 `Adapter.cpp` 与 `DeviceFuncsWddm.cpp` 的 `static_assert` 与 WDK 宏同判。

## 填表

1. 每档先按**整张本档表**的大小 `memset` 清零，再调前一档的填表入口。前一张的表大小盖不到本档尾部的新项，只靠下一层的清零会留下未初始化的指针。
2. 前一档的填表入口逐层追到 `FillDeviceFuncs11_1`，它按 11.1 表的成员类型逐项赋值，编译器核签名；本文件只在各档补新槽与换签名的槽，不把旧签名的函数强转进新槽。
3. 每档的重定位入口赋给该档表的成员类型，函数体为空：本驱动不保存函数表地址，收到重定位通知无需更新。
4. 设备函数表不填 DXGI 基础函数表：`CreateDevice` 在设备表之后调 `DxgiFns.cpp` 的 `FillDxgiBaseFunctions`，按运行时给的表版本整张填一次，2.0～2.6 接口的 DXGI 1.4 / 1.5 新项也在这里（见"DXGI 基础函数表"）。
5. 表里没有空槽：每个新项都有实现或写明原因的桩。

## 2.0 入口的上下文类型

2.0 表的 `pfnFlush` 与 `pfnCreateQuery` 带上下文类型 `ContextType`，取值是 `D3DWDDM2_0DDI_CONTEXTTYPE_FLAG` `[SDK: um/d3d10umddi.h:5277-5284]`。本驱动每台设备只有一个 3D 上下文，判定是 `UmdPolicy.h` 的 `Wddm20ContextTypeServed`，`Device.cpp` 的 `FlushWddm2_0` 与 `DeviceFuncsWddm.cpp` 的 `CreateQueryWddm2_0` 共用：

| 取值 | 含义 | 处理 | 依据 |
|---|---|---|---|
| 0 | 所有上下文 | 落在 3D 上下文上，正常冲批或建查询 | `pfnFlush`：开发板实测，2.6 档下 dwm 的每次冲批都带 0。`pfnCreateQuery`：D3D11 建查询不带上下文类型，缺省是 `D3D11_CONTEXT_TYPE_ALL` `[SDK: um/d3d11_3.h:155-162、:2033]`，到驱动同样是 0 [推断] |
| 1 | 3D | 正常冲批或建查询 | `[SDK: um/d3d10umddi.h:5280]` |
| 2（COMPUTE）、4（COPY）及 1、2、4 的组合 | 计算、拷贝 | 落在 3D 上下文上，正常冲批或建查询 | 取值是位标志 `[SDK: um/d3d10umddi.h:5277-5284]`；本驱动的计算派发与拷贝都提交到这一个 3D 上下文，`Flush(COMPUTE)` 冲的正是排着计算派发的上下文 |
| 带 8（VIDEO）或未定义位（0x10 起） | 视频引擎、未定义 | 拒绝：`pfnFlush` 回 `FALSE`，`pfnCreateQuery` 经 `SetError` 报 `E_OUTOFMEMORY`；日志写 `REJECT … field=ContextType value=<取值>: <原因>`，原因按 `Wddm20ContextTypeRejectReason` 分视频与未定义两种 | 本驱动的 D3D11 设备没有视频引擎的上下文；未定义位不知道含义 |

## 2.1 的两个同步令牌入口

`pfnAcquireResource`、`pfnReleaseResource` 是 WDDM 2.1 的同步令牌入口。参数是资源句柄（可为空）与同步令牌句柄，与内核回调 `D3DDDIARG_SYNCTOKEN` 的两个字段对应 `[SDK: um/d3d10umddi.h:6083、:6290-6291；um/d3dumddi.h:2923-2927、:3394-3395]`。

- 运行时在两处用它们：
  - `ID3D11DeviceContext4::Wait` 交成 `AcquireResource`，资源为空。
  - flip 模型交换链的缓冲在应用与 dwm 之间轮转时，交帧前后各用一次，资源是缓冲。
  - GPU 虚拟地址模型下内核不按分配隐式排序，一个进程写、另一个进程读同一张缓冲的先后只靠这两个入口 [推断]。
- 驱动要做的（`DeviceFuncsWddm.cpp` 的 `SyncTokenToRuntime`）：
  1. 先 `Flush` 交出此前记下的工作。取用时，这些工作不该排在等待之后；放开时，信号要在它们之后。
  2. 用 `D3DDDICB_SYNCTOKEN{hSyncToken, BroadcastContextCount, BroadcastContextArray}`（`[SDK: um/d3dumddi.h:4082-4089]`）把令牌和本设备的渲染上下文交给 `pfnAcquireResourceCb` / `pfnReleaseResourceCb`（`[SDK: um/d3dumddi.h:4563、:4566]`）。本设备只有一个渲染上下文，计算与拷贝也提交到它上面，所以数组只有一项。
  3. 运行时在这个上下文上排 GPU 等待或发信号。
- 交不了时不交：设备已丢失、回调表里对应的回调为空、取不到运行时上下文（纯软件构建）。判定在 `UmdPolicy.h` 的 `SyncTokenPlan`，按这个先后取第一个成立的原因。这时写一行 `SKIP object=… field=… value=…` 与原因，入口照常返回（`void`）。
- 日志限频：前 3 次全打，之后每 1024 次一行；回调失败的每一次都写，带 `hr`。

## 2.2 的着色器缓存会话入口

4 个入口接在 [运行时着色器缓存](../shader-cache/README.md)（`D11-OPT-CACHE`）里，能力类型 155 回 `RequestRuntimeShaderCache = TRUE`：

| 入口 | 行为 |
|---|---|
| `pfnCalcPrivateShaderCacheSessionSize` | 回私有区大小：一个运行时会话句柄 |
| `pfnCreateShaderCacheSession` | 把运行时给的会话句柄存进私有区 |
| `pfnDestroyShaderCacheSession` | 销毁的会话正是当前会话时 Release 并清空 |
| `pfnSetShaderCacheSession` | 设为当前会话：旧的 Release、新的 AddRef；句柄为空时清空 |

会话的生命周期、panfrost 的缓存钩子与键值格式见[运行时着色器缓存 › 设计](../shader-cache/design.md)。

## 2.6 的两个扫描输出入口

扫描输出变换要求显示硬件在扫描时做旋转、缩放一类的变换。本驱动的显示路径由内核按分配呈现，建资源时已按内核报告的窗口类别选好线性或 AFBC 布局，两种都能直接扫描，因此没有扫描时变换：

| 入口 | 行为 |
|---|---|
| `pfnQueryScanoutCaps` | 不置 `TRANSFORMATION_REQUIRED` 与 `TRANSFORMATION_DESIRED`；AFBC 资源置 `UNPREDICTABLE_TIMING`（扫描时序不可预测），线性资源置 0；回答只看资源布局，记一行原因 |
| `pfnPrepareScanoutTransformation` | 提交设备上未提交的命令（不等 GPU），记一行原因；资源与呈现状态都不动 |

判定是纯函数 `ScanoutCaps.h` 的 `ScanoutCapsFor`。两种布局的时序理由、不建影子分配的取舍见[扫描变换与前缓冲渲染 › 设计](../../../d3d-umd/present/scanout-transform/design.md)。

## 建设备分派

`CreateDevice` 的接口 `switch` 增加 2.1、2.2、2.6 三档，收的条件都是回退开关没开、D3D11.1 接口开关开着、接口档不低于该档（`DDI_LIMIT_21`、`22`、`26`）。接口档取适配器的结论（`Adapter.cpp` 的 `AdapterDecideLevels` 在打开适配器时读一次），与 `GetSupportedVersions` 同一份；缺省 26，三处关闭开关（`RK_UMD_DDI=111`、`C:\rock5t\rk_umd_ddi111.txt`、DLL 同目录的 `rk_umd_ddi111.txt`）命中时回到 111。

- 2.x 设备都是 11.x 家族的设备：`Device::d3d11`、`Device::fl101` 的口径与 11.1 设备相同。
- 表分派：2.6 调 `FillDeviceFuncsWddm2_6`，2.2 调 `2_2`，2.1 调 `2_1`，2.0 调 `2_0`，1.3 调 `FillDeviceFuncsWddm1_3`，11.0 / 11.1 调 `FillDeviceFuncs11_1`，10.x 走原来的 10.0 填表。
- 拒绝分四类，各写一行原因：接口比 2.6 更高（表未接）、回退开关关着、D3D11.1 接口开关关着、接口档不够。日志带 `Interface`、`Version`、三个开关的状态与接口档名。
- 2.0 起的接口各带一版核心层回调结构（2.0、2.2、2.6），本驱动只用三个结构都放在偏移 0 的 `pfnSetErrorCb`：缺这个回调就拒绝并写 `pWDDM2_xUMCallbacks` 的指针与 `pfnSetErrorCb` 是否存在。2.2 的 4 个着色器缓存回调在会话入口里取用（见"2.2 的着色器缓存会话入口"）；2.6 的扫描输出查询回调留在结构里。
- 接口行与选表行各写一行日志，行样见[接口](reference.md)。

## 能力应答

`GetCaps` 先按 `DataSize` 清零整个出参，再按类型表回答：128～137 由 `D3D11CapsAnswer` 回答，143～157 由 `Wddm20CapsAnswer` 回答；表外类型与空档两边都不回答，出参保持全 0，`GetCaps` 仍回 `S_OK`。

| 类型 | WDK 名称 | 结构 / 字段 | 本驱动的值 |
|---|---|---|---|
| 143 | `D3DWDDM2_0DDICAPS_D3D11_OPTIONS2` | `D3DWDDM2_0DDI_D3D11_OPTIONS2_DATA::ConservativeRasterizationTier` | 0（不支持保守光栅化） |
| 145 | `D3DWDDM2_0DDICAPS_MEMORY_ARCHITECTURE` | `D3DWDDM2_0DDI_MEMORY_ARCHITECTURE_CAPS::UMA`、`CacheCoherent` | `UMA` = TRUE、`CacheCoherent` = FALSE（见 [统一内存与默认资源映射](../uma-map-default/README.md)） |
| 146 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT_SETS` | `DeviceDependentSwizzleCount`、`SupportsStandardSwizzle64KTile` | 0、0 |
| 147 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT` | 旧版逐布局查询 | 全 0 |
| 149 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT` | `D3DWDDM2_0DDI_TEXTURE_LAYOUT_CAPS` | 全 0（没有设备相关布局，不支持标准交错） |
| 150 | `D3DWDDM2_0DDICAPS_SWIZZLE_PATTERN` | `D3DWDDM2_0DDI_SWIZZLE_PATTERN_DESC` | 全 0 |
| 151 | 当前 WDK 未定义枚举名 | — | 全 0 |
| 152 | `D3DWDDM2_0DDICAPS_D3D11_OPTIONS3` | `VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` | 几何着色器模拟开着（`RK_GS` 不为 `0`，适配器结论的 `rk_gs`）且屏按硬件回答时 1，关着或软件屏时 0（见 [任意阶段写视口与渲染目标下标](../vp-rt-index/README.md)） |
| 153 | `D3DWDDM2_0DDICAPS_GPUVA_CAPS` | `MaxGPUVirtualAddressBitsPerResource` | 40 |
| 154 | `D3DWDDM2_0DDICAPS_TEXTURE_LAYOUT1`（2.2 起弃用） | 逐布局查询 | 全 0 |
| 155 | `D3DWDDM2_2DDICAPS_SHADERCACHE` | `D3DWDDM2_2DDI_SHADERCACHE_DATA::RequestRuntimeShaderCache` | 1（请求运行时缓存；见 [运行时着色器缓存](../shader-cache/README.md)） |
| 156 | `D3DWDDM2_2DDICAPS_TEXTURE_LAYOUT` | `D3DWDDM2_2DDI_TEXTURE_LAYOUT_CAPS` | 全 0：`DeviceDependentLayoutCount=0`、`DeviceDependentSwizzleCount=0`、`Supports64KStandardSwizzle=FALSE`、`IndexableSwizzlePatterns=FALSE` |
| 157 | `D3DWDDM2_2DDICAPS_SWIZZLE_PATTERN` | `D3DWDDM2_2DDI_SWIZZLE_PATTERN_DESC` | 全 0 |

- 类型 156 必须回 `S_OK`。运行时在接口 2.2 起的建设备里询问它，回答错误码会把建设备判成失败（`0x887a0020`）。全 0 与 `S_OK` 的意思是：没有设备相关布局、不支持标准 64 KiB 交错、不要求逐 swizzle 模式。
- 应答结构都比两个本地 DWORD 大（156 是 16 字节，157 是 232 字节），但应答内容全 0，调用点已按 `DataSize` 清零，因此 `DataSize` 比结构小时没有越界写的路径；`Wddm20CapsAnswer` 写回的 DWORD 数取 `DataSize / 4` 与两个 DWORD 的较小值。
- 类型 136、137 的应答（平铺资源 Tier 1、标记 `NONE`）见 [WDDM 1.3 接口表](../ddi-1-3/design.md)。

## 运行时判据

取自电脑上的 x64 运行时 `C:\Windows\System32\d3d11.dll`（文件版本 10.0.26100.9711）的反汇编。微软文档没有写这些判据；开发板上的运行时版本不同（见[测试](testing.md)），以开发板 `opt_caps` 的实测值为准。

运行时把接口版本折算成序号：11.1 为 5，1.3 为 6，2.0 为 7，2.1 为 8，2.2 为 9（构建号小于 5）或 10，2.3 为 11，2.4 为 12 或 13，2.5 为 14，2.6 为 15。

| 应用看到的字段或运行时的询问 | 判据 |
|---|---|
| 询问类型 136 | 序号不小于 6，接口不低于 `0x000b0010`，等级不低于 11_0。回答的第 1 位置位时补第 0 位，第 2 位置位时补第 0、1 位 |
| `TiledResourcesTier` | 由类型 136 的回答得出，`D3D11_OPTIONS1` 里夹到 2 |
| `MinMaxFiltering` | 类型 136 的回答 `& 6` 不为 0，即 Tier 2 以上。驱动没有单独的能力位 |
| `CreateSamplerState` 的最小、最大过滤 | 校验函数的第 5 个参数是 Tier 2 以上。`Filter` 为 `0x100` 时参数为假就计一处错误，回 `0x80070057`；其余 MIN、MAX 值走跳转表，同一口径 [推断] |
| `ClearViewAlsoSupportsDepthOnlyFormats` | 类型 136 的回答 `& 1`，即报告了 Tier 1 |
| `MapOnDefaultBuffers` | 等级不低于 11_0，且序号大于 6 或序号为 6、构建号不小于 1 |
| `PSSpecifiedStencilRefSupported` | 等级不低于 11_1，序号不小于 7，类型 129 的 `0x10` 位 |
| `TypedUAVLoadAdditionalFormats` | 等级不低于 11_0，序号不小于 7，类型 129 的 `0x20` 位 |
| `ROVsSupported`、保守光栅化 | 等级不低于 11_1，序号不小于 7，类型 129 的 `0x40` 位、类型 143。两者不报 |
| 询问类型 143 | 序号不小于 7，等级不低于 11_1；序号为 7 且构建号 5～7 时用 8 字节结构，其余 4 字节 |
| 询问类型 152，`VPAndRTArrayIndexFromAnyShaderFeedingRasterizer` | 序号大于 7，或序号为 7 且构建号不小于 7 |
| 询问类型 145，`UnifiedMemoryArchitecture` | 序号大于 7，或序号为 7 且构建号不小于 1 |
| `MapOnDefaultTextures` | 同类型 145 的条件，无条件置 1 |
| 询问类型 156（纹理布局） | 序号大于 9，或序号为 9 且构建号不小于 3。**回错时建设备失败**，回 `0x887a0020`；回全 0 与 `S_OK` 表示没有设备相关布局、不支持标准交错 |
| 询问类型 155 | 序号大于 9，或序号为 9 且构建号不小于 2，回答非 0 时置运行时着色器缓存 |
| 询问类型 157 | 与 156 同一次布局查询之后，按 `DeviceDependentSwizzleCount` 逐个询问；本驱动报 0，运行时不查询 |
| 询问类型 137，`MARKER_SUPPORT` | 回答的第 1 位 |
| 询问类型 129 | 等级 12_0 要 `0x20`，12_1 要 `0x40`，11_0 要 `0x2`；缺位时回 `0x887a0020`（本驱动不报 12_x） |

依据：`[参考: C:\Windows\System32\d3d11.dll 10.0.26100.9711 的反汇编]`。类型 157 一行是 [推断]：判据与 156 的布局计数在同一段，计数为 0 时运行时不发逐模式的询问。

## DXGI 基础函数表

`DxgiTableFor` 按接口判表：`0x000b0020` 起给 1.4 版（21 项），`0x000b0022` 起给 1.5 版（22 项）`[SDK: um/dxgiddi.h:737-791]`。2.0 接口拿 1.4 表，2.1、2.2、2.6 拿 1.5 表，判法与真实宏同判在 `DxgiFns.cpp` 的 `DXGI_TABLE_MATCH` `static_assert`。

1.4 / 1.5 的四个新入口的取舍：

| 入口 | 取舍 | 原因 |
|---|---|---|
| `pfnTrimResidencySet` | 收下不动：回 `S_OK` | 驻留集是 WDDM 1.x 的概念；本驱动没有驻留集，分配由 VidMm 按预算分页。`TrimFlags` 的三个位与 `NumBytesToTrim` 只进日志 |
| `pfnCheckMultiplaneOverlayColorSpaceSupport` | `Supported=FALSE` 并写原因：回 `S_OK` | 内核路径没有这个查询，驱动也没有颜色空间转换 |
| `pfnPresentMultiplaneOverlay1` | 转 1.2 的同名入口 | 内核只按分配句柄交帧，不用平面属性；1.4 平面表的四个公共字段转成 1.2 的结构，多出来的 `PlaneAttributes1`（颜色空间、颜色键等）丢掉并记日志 |
| `pfnReclaimResources1` | 与 1.2 的 `pfnReclaimResources` 同一套资源级路径 | 结果写成 `D3DDDI_RECLAIM_RESULT`；本驱动不会丢内容，逐项回 OK |

- 让出槽 `pfnOfferResources1` 与 1.2 的 `pfnOfferResources` 在同一偏移，由 `Device.cpp` 的 1.2 块填 `_OfferResources`（两个结构的公共前缀相同）。
- 运行时没给 1.4 / 1.5 表指针时写一行原因，不越界写；对应的槽留空。
- 呈现参数里的 `pDXGIContext` 在头文件里只写作不透明值 `[SDK: um/dxgiddi.h:91、:514]`，形态随表版本变化：11.1 接口（1.2 表）下是内核呈现结构 `D3DKMT_PRESENT` 的地址（开发板实测 `0x000000FD70CFD0E8`）；2.6 接口（1.5 表）下是 1、2、3 这样的序号（开发板实测）。驱动建设备时记下表版本，交帧时由 `UmdPolicy.h` 的 `ClassifyPresentContext` 判形态：1.4 / 1.5 表下的值与低于 `0x10000` 的值都不解引用，窗口记为不明。把序号当地址读会访问冲突（开发板实测：2.6 档下 LogonUI 在交帧路径上崩溃）。
- 不透明上下文下驱动没有窗口可画，帧要按 DDI 约定把 `pDXGIContext` 原样交给 `pfnPresentCb`，窗口与合成由运行时与 dwm 负责 `[SDK: um/dxgiddi.h:91、:837-838]`。共享面的帧（dwm、开始菜单、LogonUI 与 DComp 表面）走 `shared_present_cb`；不交回调时 2.6 档下任务栏不出、新窗口不上屏（开发板实测），11.1 档同样不交而屏幕正常（开发板实测）。路线见 [flip 与合成交换链 › 共享面的帧交给运行时](../../../d3d-umd/present/flip-swapchain/design.md#共享面的帧交给运行时)；BitBlt 模型帧怎么走见 [blit 交换链的设计](../../../d3d-umd/present/blt-swapchain/design.md)。

## 本阶段不做

- 平铺资源 Tier 1 与格式的 `TILED` 位归 [平铺池与平铺资源](../tiled-objects/README.md)（`D11-OPT-TILE`）；类型 136 在那一项之前一直回 0。
- 统一内存与默认资源的映射归 [统一内存与默认资源映射](../uma-map-default/README.md)（`D11-OPT-UMA`）；类型 145 回 `UMA` = TRUE、`CacheCoherent` = FALSE。
- 任意阶段写两个下标归 [任意阶段写视口与渲染目标下标](../vp-rt-index/README.md)（`D11-OPT-VPRT`）；类型 152 的回答按屏能力取，见那一项。
- 受保护内容的硬件保护、着色器注释、保守光栅化不做：`pfnSetHardwareProtection`、`pfnSetHardwareProtectionState` 记一行原因后不做事，`pfnRetrieveShaderComment` 回 `E_NOTIMPL`，类型 143 回 0。
