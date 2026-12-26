# 适配器能力报告的设计

本文件写一次查询怎样被处理、哪些类型应答、缓冲与清零的规则、两个变体的分支，以及这些选择的理由。

## 概述

`DxgkDdiQueryAdapterInfo` 是一个按类型号分发的入口：入参给类型号、输入缓冲与输出缓冲，驱动按类型填输出。本模块的全部代码在 `driver/qai.c`，按类型分成若干应答函数。取值依赖两处状态：`StartDevice` 写进 `GPU_DEVICE` 的字段，以及编译级别。

两处 `WDDMVersion` 与 2.9～3.2 新类型的回答方式不在本模块定：前者取 `driver/ddilevel.h` 的级别对照，后者是该头文件里的纯函数。本模块只查表、填结构、写第一次的日志。

## 一次查询的处理顺序

| 序 | 做什么 |
|---|---|
| 1 | 适配器句柄为空时返回参数错，不记计数 |
| 2 | 记一次 DDI 计数 |
| 3 | 参数包为空时返回参数错 |
| 4 | 取类型号，把它计入 QAI 计数表或未知表 |
| 5 | 虚拟机发来的查询记第一次，之后只计数 |
| 6 | 取入出指针与长度；入指针为空时把输入长度按 0 处理 |
| 7 | 类型是 `QUERYSEGMENT4` 时先留存进来的段数、步长与描述符地址，供日志用 |
| 8 | 按类型号分发到各自的处理函数 |
| 9 | 统一记日志：一行 `I`，细节另记，失败再记一行 `W` |
| 10 | 类型 34～46 例外：处理函数第一次被查询时写一行带回答与原因，统一日志对这几类早退，之后只计数 |

- 分发在 PASSIVE 下发生：该 DDI 由系统在 PASSIVE 调用。
- 查询不加锁。计数用原子操作；读的 `Dev` 字段除 `GpuClockMhz` 在 D0 切换时重选外，其余字段在 `StartDevice` 之后不变 [推断]。

## 有专门回答的 28 种类型

15 种类型逐字段应答，另有 2.9～3.2 新增的 34～46。其余类型一律返回 `STATUS_NOT_SUPPORTED`，并把类型号写进未知表。这样做的两个目的：

- 类型号进表后，诊断 Escape `0xE01` 能读出系统查询了哪些类型，不必翻日志找。
- 未知类型不返回成功，避免系统把没实现的能力当成已实现 [推断]。

34～46 的回答规则：

- 34、35 报硬件事实，成功：物理地址 40 位、没有 IOMMU 能力。
- 36～46 的功能都没有握手（页式显存管理、GPU 分区、用户态提交、原生栅栏），返回不支持并写原因。
- 编译级别低于类型的引入级别时，类型号在那一档的头文件里没有名字，按未知类型处理；返回码与更低的档相同。
- 回答方式写成纯函数，主机单测直接判；`driver/qai.c` 只在分发处查表、填结构、写第一次的日志。

各类型的取值与原因见 [reference.md 第 2.6 节](reference.md#2.6%202.9～3.2%20的新类型%2034～46)。

## 缓冲与清零规则

| 规则 | 内容 |
|---|---|
| 输入检查 | 需要输入的类型先查指针与长度，不足返回参数错 |
| 输出检查 | 输出小于结构大小返回缓冲不足；检查在写之前 |
| 清零 | 除 `QUERYSEGMENT4` 外，先按结构大小清零再填 |
| 不清零的类型 | `QUERYSEGMENT4` 两趟都只写自己的成员：首趟只写 `NbSegment`，第二趟另写步长、段数与分页缓冲三项 |
| 步长 | 第二趟按系统给的步长写，只写结构大小与步长的较小值 |

首趟不访问其它成员是系统的明文要求：输出缓冲里其它字段没有有效值，按原样写会解引用空指针。开发板实测系统给的步长是 104，比本驱动的 96 字节大。

## StartDevice 之前的应答

`WDDMDEVICECAPS` 在 `AddDevice` 之后、`StartDevice` 之前就到。因此：

- 不依赖硬件的类型在 `StartDevice` 之前就回答，全用编译期常量。
- 依赖硬件的三处返回 `STATUS_DEVICE_NOT_READY`：`PHYSICALADAPTERCAPS` 没有 `DeviceHandle` 时，以及 `UMDRIVERPRIVATE` 的 `DEVICE_INFO`、`DEV_QUERY` 子类型。
- 节点性能数据的频率在 `StartDevice` 之前为 0，因为那时没有选频。

## 两个构建变体

| 项 | 只计算变体 | 显示变体 |
|---|---|---|
| `MiscCaps.ComputeOnly` | 1 | 0 |
| `FlipCaps.FlipOnVSyncMmIo` | 0 | 1 |
| 显示能力扩展、`DisplayID` | 不支持 | 应答 |
| 抢占粒度 | 200（图元边界、dispatch 边界） | 同左 |

`ComputeOnly = 1` 时系统豁免 `FlipOnVSyncMmIo` 与渲染 DDI 的强制检查；显示变体不豁免，两位必须一致。两个变体的 INF 与设备类见[构建变体](../build-variants/README.md)。

## 显示打开时的分支

分支条件是 `StartDevice` 缓存的 `RKG_DISP.GpuDisplay`，不是本模块读注册表。

打开时补四组位与两项应答：

- `SupportSmoothRotation` 置 1：旋转经更新呈现路径做，不新建 VidPn。
- `PresentationCaps` 的三位置 1：如实声明不做屏幕到屏幕位块、没有硬件 GDI 加速。
- `SupportDirectFlip` 只在 `vop_mmu` 就绪、光圈段可用时置 1，否则声明与段不符。
- `SupportMultiPlaneOverlay` 与 `MaxOverlayPlanes` 只在开关 `Mpo` 非 0 且至少一个口的池有两个平面时置位；`MaxOverlayPlanes` 含桌面那一层，取两个口的最大值。
- 类型 16 与 20 改为应答。

`GpuDisplay = 0` 时以上逐位与不开显示时相同。

## `UMDRIVERPRIVATE` 的处理顺序

1. 先按输出缓冲取头；输入有效时优先用输入里的头。
2. 输入与输出都无法获得头时，按 `VERSION` 回答，并记一行说明。
3. 头不合法时返回参数错，日志写出实际魔数、版本与来源。
4. 按子类型产出载荷，最后把头写回输出缓冲、填入载荷长度。

第 2 步由系统的行为决定：系统把这一类型当纯输出，用户态放进私有缓冲的头传不进来。开发板实测 `pInputData` 为 NULL、`InputDataSize` 为 0。子类型按需查询走 Escape，见[适配器私有信息](../../uapi/adapter-private-info/README.md)。

## 为什么性能数据报 0 而不返回不支持

- 系统反复轮询 24/25，见[询问的时机](../../../external/dxgkrnl/adapter-startup.md#询问的时机)，返回不支持每次都留一行 `W`，日志会被刷满。
- 本驱动没有运行时电源管理，系统查询时一定在 D0，`PowerStateOverride` 因此报 1。
- 节点频率报所选固定频率，不是测量值。

谁读这三个结构见[性能数据](../../diagnostics/perf-data/README.md)。

## 无上下文呈现（SupportContextlessPresent）

WDDM 2.4 起，呈现驱动要在 `DXGK_DRIVERCAPS.MiscCaps` 报这一位。头文件里它是 `MiscCaps` 的位 0，整组位在 2.4 档的条件里 `[SDK: shared/d3dkmddi.h:2462-2468]`。微软对这一位只写一句：支持在 DDI 调用里传空上下文，置位后系统在呈现相关的 DDI 里传 `NULL` 上下文 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_drivercaps]`。要求这一位为 1 的依据是 HLK 的失败原文：`SUCCEEDED(pCaps->SupportContextlessPresent ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL): SupportContextlessPresent required on WDDM2.4+`；开发板实测同一份日志里只有这一条断言失败。测试条目页本身只写 "Tests whether mandatory WDDM2.4+ caps are set" `[网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/05a86c55-9c50-4050-8932-30f951d72709]`。

### 哪些 DDI 会在没有上下文时被调

| DDI | 上下文从哪来 | 空上下文时驱动要知道什么 |
|---|---|---|
| `DxgkDdiPresent` | 第一个形参 `hContext` `[SDK: shared/d3dkmddi.h:289-292]` | 只有 Blt / ColorFill 需要它：要按上下文所属进程的页表取物理地址。翻转类不访问它 |
| `DxgkDdiSubmitCommand` | `DXGKARG_SUBMITCOMMAND.hContext`，由系统按这段 DMA 缓冲所属的上下文填 | 提交自己判断是不是空提交，不看呈现时给的句柄 |
| `DxgkDdiPatch` | `DXGKARG_PATCH.hContext`，同上 | 本驱动的上下文报 `NoPatchingRequired`，不到这里 |

- 呈现相关的 DDI 里带上下文句柄的只有这三个；`DXGKARG_PRESENT` 本身没有上下文成员。
- 需要 DMA 缓冲的呈现仍然由系统在某个上下文上发起：DMA 缓冲大小与私有数据大小来自 `DxgkDdiCreateContext` 填的 `ContextInfo`，没有上下文就没有这两块缓冲 `[推断]`。开发板实测翻转类 Present 的 `DmaSize` 为 0、`pDmaBuffer` 为 NULL；由此推断这一位实际改变的只有不写 DMA 的呈现——板上出现过的是带上下文的呈现，空上下文的呈现没有出现过，因此这一步是推断，未验证。

### 本驱动的现状

| 呈现分类（`DXGK_PRESENTFLAGS`） | 上下文为空时 | 依据 |
|---|---|---|
| 翻转类：`Flip`、`FlipWithNoWait`、`RedirectedFlip`、`FlipWithMultiPlaneOverlay` | 返回 `STATUS_SUCCESS`，不写 DMA、不访问分配与上下文 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 其余（`Blt`、`ColorFill`、带 `Rotate` 等） | 返回 `STATUS_NOT_SUPPORTED`，日志写呈现标志原值、上下文 `(unknown)`、`dma`（即 `DmaSize`）、源与目的矩形、`subrects`、源与目的两侧的分配数与 `kind`，串尾是 `not blt/fill on the display path` | 同上最后那一段 |

- 上下文句柄的取法本身不假设非空：`RkgContextFromHandle(NULL)` 回 `NULL`，呈现的每个分支都按"没有上下文"走。
- 上下文为空时 `C` 与 `Disp` 都为空，凡是以 `Disp` 非空为条件的处理都不执行：`Rotate` 的拒绝与 `Blt` / `ColorFill` 的拷贝都走不到，整次调用落到最后那一段。日志里的 `no context / device` 与 `STATUS_INVALID_PARAMETER` 属于另一条路——上下文有效、`C->Device` 为空，空上下文到不了那里。
- 报这一位的门槛是本变体实现了 `DxgkDdiPresent`。只计算变体（MCDM）不提供它，呈现由系统与用户态驱动完成，报这一位等于声明一件不存在的 DDI，因此那一个变体报 0；HLK 是否对 `ComputeOnly` 适配器豁免这一位，未查到依据，未验证。门槛写在 `driver/ddilevel.h` 的 `RkgDdiLevelContextlessPresent`，取值见 [reference.md](reference.md#3.%20DRIVERCAPS%20的字段)。

### 结论

- 翻转类（板上实际到达的呈现，也是系统合成的帧）在空上下文下仍然返回成功，满足这一位的约定。
- `Blt` / `ColorFill` 在空上下文下返回 `STATUS_NOT_SUPPORTED` 并写原因；这类呈现要 DMA 缓冲，按上面那条推断，系统仍在上下文上发起。
- 只计算变体报 0 这一步的前提（HLK 是否豁免 `ComputeOnly` 适配器）未验证。

## 跨适配器资源（CrossAdapterResource）

WDDM 1.3 起，`DXGK_DRIVERCAPS.MemoryManagementCaps` 的位 4 是 `CrossAdapterResource`，表示驱动支持跨适配器共享资源 [SDK: shared/d3dkmddi.h:2267]。dxgkrnl 把它合成用户态查询 `KMTQAITYPE_WDDM_1_3_CAPS`（22）的 `SupportCrossAdapterResource`（位 5），系统按驱动侧 `MemoryManagementCaps` 的位 4 回答 [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\supporting-caso.md:45]。

HLK 的 `WDDM2.4 Mandatory Caps` 在 `SupportContextlessPresent` 之后检查这一位。开发板实测第二轮的日志里，`SupportContextlessPresent` 那一行是 `Msg`（通过），下一行 `main.cpp` 第 69 行的 `SupportCrossAdapterResource` 是 `Error`，失败值 `0xc0000001`。剩下的失败是这一位，不是无上下文呈现：驱动侧 `MiscCaps` 的位 0 已由 `RkgDdiLevelContextlessPresent` 报 1，`DRIVERCAPS` 日志行的 `misc caps` 也带这一位。

本驱动报 1。跨适配器资源由系统与 VidMm 建，内核驱动收到的是普通共享分配；本驱动的共享分配路径不区分跨适配器标志，按现有分配收下。本板只有一个 GPU 适配器，两个适配器之间的用法没有在板上运行过，因此这是一条按系统要求声明的能力，不是板上验证过的功能 [推断]。

取值写在 `driver/ddilevel.h` 的 `RkgDdiLevelCrossAdapterResource`：WDDMVersion 不小于 1.3（`0x1300`）时回 `MemoryManagementCaps` 的位 4（`0x10`），不认识的级别回 0。`driver/qai.c` 用 `C->MemoryManagementCaps.Value |=` 写入，与前面几个能力位一样不覆盖已写的位。

## 可显示分配（DisplayableSupport）

可显示分配指应用以 `D3D11_RESOURCE_MISC_SHARED_DISPLAYABLE` 建的共享纹理。这种纹理可以由 dwm 合成，也可以直接交给显示控制器扫描。内核驱动在 `DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport` 声明是否支持。本驱动 3.0 档起在显示打开、`vop_mmu` 就绪（光圈段可用）且开关 `Displayable`（`Parameters\Displayable`，缺省 1）非 0 三个条件都成立时报 1；开关设 0 回到不声明的行为。

### 声明后要满足的条件

微软文档对这一位只写"驱动支持可显示功能"，WDDM 3.0 起有效 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_drivercaps]`。功能本身的约定写在可显示表面一页 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3d11/displayable-surfaces]`：

| 项 | 约定 |
|---|---|
| 必须支持的格式 | `B8G8R8A8_UNORM`、`R8G8B8A8_UNORM`、`R16G16B16A16_FLOAT`、`R10G10B10A2_UNORM`、`NV12`、`YUY2` |
| 可选格式 | `P010`；用户态驱动在格式能力里报 `D3DWDDM3_0DDI_FORMAT_SUPPORT_DISPLAYABLE` `[SDK: um/d3d10umddi.h:450]` |
| 资源形状 | 单 mip、数组长 1；杂项标志同时带 `SHARED` 与 `SHARED_NTHANDLE` |
| 绑定 | 着色器资源、无序访问、渲染目标、解码；与视频编码、硬件保护的几种组合 |
| 使用方式 | 同一分配可以同时被 dwm 合成、被扫描、被管线绑定，可以同时显示在多个输出上；多个输出的翻页完成由系统汇总 |
| 呈现顺序 | 一组缓冲的尺寸与格式可以不同，呈现顺序任意；呈现仍走现有的 `Present1` DDI |

- WDK 没有为这一位增加 DDI 或回调。内核驱动建分配时收不到"可显示"标志，只能从用户态驱动的私有数据判断 `[SDK: shared/d3dkmddi.h:3750-3870、3977-3988]`。
- HLK 的测试条目未查到。搜索过 learn 的 HLK 测试参考与 `Device.Graphics.WDDM30`、"displayable"。
- 由上表得出内核驱动的三项责任 `[推断]`：可显示分配的地址、行距与对齐能直接扫描；翻页按每一次的分配核对，不假定一组缓冲相同；扫描不了的格式不占光圈段，交给 dwm 合成。

### 声明后系统与运行时的变化

细节与依据见[可显示分配能力的系统处理](../../../external/dxgkrnl/displayable.md)。结论如下：

- dxgkrnl 只用这一位合成用户态查询 `KMTQAITYPE_WDDM_3_0_CAPS` 的 `DisplayableSupported`。段选择、驻留、直接翻转与多平面叠加的判定不变。
- D3D11 运行时在驱动版本不小于 WDDM 2.7 且 `DisplayableSupported` 为 1 时置设备的可显示标志。
- 标志为真时，只带 `RENDER_TARGET` 的共享纹理也写入宽、高与格式，D3D9 能打开它。条件全文见 [D3D9 共享资源](../../../d3d9/resources/shared-offer/README.md#D3D11%20运行时什么时候写宽、高与格式)。
- 标志为真时，应用能建 `SHARED_DISPLAYABLE` 纹理。运行时为它附一份 `DXGI_DDI_PRIMARY_DESC`，`Flags` 为 `DXGI_DDI_PRIMARY_OPTIONAL`。
- D3D12 运行时按同样的条件置设备的可显示标志。DXGI 交换链与 D3D9 的打开路径不查这一位。

### 本驱动的现状

| 项 | 代码 | 现状 | 结论 |
|---|---|---|---|
| 能力位 | `driver/qai.c` 的 `RkgQaiDriverCaps` | 3.0 档起按纯函数 `RkgDispCalcDisplayableCaps`（`driver/dispout_calc.c`）报：显示开、`vop_mmu` 就绪（光圈段可用）、开关 `Displayable` 非 0 时 1；`DRIVERCAPS` 日志行带 `displayable` | 满足：三个条件任一不成立时该位为 0 |
| 主表面与可显示候选的段 | `driver/alloc.c` 的 `RkgDxgkCreateAllocation`；`driver/dispout_calc.c` 的 `RkgDispCalcAllocSegPlan` | 带 `F_SCANOUT` 与 `F_DISPLAYABLE \| F_NO_CPU_VISIBLE`（0x21）的分配就绪后放光圈段 1、集合 `0x1`；可显示候选的换算格式不是 `A8R8G8B8`、`X8R8G8B8`、`A8B8G8R8`（含没有表面描述的 0）时降回普通共享的段 1、集合 `0x1`、报 `CpuVisible`，并写一行降回原因（同一原因只写第一次）；主表面不看格式 | 满足：能扫描的 32 位 RGB 保持光圈段，扫描不了的格式不占光圈段 |
| 行距与对齐 | 用户态驱动 `Resource.cpp` 的 `CreateSharedResource`；`driver/alloc.c` | 线性布局，行距按 256 B 对齐，分配按 4 KiB 对齐 | 满足显示控制器的地址约束：非 0、页对齐、不越过 4 GiB，行距是 4 的倍数 |
| 主平面翻页 | `driver/dispout_flip.c` 的 `RkgDispFlipApply`；`driver/dispout_calc.c` 的 `RkgDispCalcDirectFlipAlloc` | 每帧按 `hAllocation` 的分配记录核宽、高、行距与格式；不符时降级，画面停在上一帧，系统不挂起 | 满足乱序呈现与尺寸不同的缓冲 |
| 叠加平面 | `driver/dispout_mpo.c` 的 `RkgDispCheckMultiPlaneOverlaySupport3`；`driver/dispout_mpo_calc.c` 的 `RkgDispCalcMpoCheck3` | 格式只收 `A8R8G8B8`、`X8R8G8B8`、`A8B8G8R8`；翻页时按分配核源矩形 | 满足：其余格式在核对时拒绝，由 dwm 合成 |
| 用户态的建法 | `Device.cpp` 的 `CheckFormatSupportCaps`；`Resource.cpp` 的 `CreateSharedResource`；`UmdPolicy.h` 的 `DisplayableFormatOk`、`SharedAllocPlanFor`（分类、私有标志、`Primary` 与 `NO_SCANOUT`）、`SharedRejectFor` | `CheckFormatSupport` 对必须支持的可显示格式里能建的四种 RGB 报 `DISPLAYABLE` 位——运行库按它放行带 `SHARED_DISPLAYABLE` 的建资源，不报的格式在校验层按 `E_OUTOFMEMORY` 拒（开发板实测，用户态与内核都收不到调用）；能扫描的六个格式进可显示类（0x20 或 0x21），换算格式不能扫描的可显示候选按普通共享建（私有标志 0，内核放普通系统段 1）并写一行原因（同一原因只写第一次）；带可显示位且带非间接主表面描述的建设恒置 `D3DDDI_ALLOCATIONINFO2.Flags.Primary`（dxgkrnl 的 `DXGDEVICE::OpenResourceObject` 对带 `SharedDisplayable` 的建分配要求它，缺它回参数无效，与档位和格式无关）；带主表面描述且格式不能扫描的回 `NO_SCANOUT`；共享的 `NV12`、`YUY2` 回 `E_INVALIDARG`（可显示的这两种因不报位在运行库被拦，到不了这一层） | 满足：必须支持的四种 RGB 可显示纹理建得出，扫描不了的格式不占光圈段；缺：`NV12`、`YUY2`（依赖暂缓的视频编解码，随编解码恢复补齐并报位） |
| D3D9 打开 D3D11 纹理 | `D3D9Resource.cpp` 的 `D3D9OpenResource` | 核私有数据的魔数、版本、布局与几何上限，不按绑定拒绝 | 满足：声明后的运行时私有数据带宽、高与格式，未上板验证 |

## 光标不做与多平面叠加的异或混色（CursorDoesNotSupportXorBlendWithMultiPlaneOverlay）

这一位方向相反：取 1 表示适配器的光标不能与多平面叠加一起做异或混色。头文件在 3.2 档以前把它计入 `Reserved` [SDK: shared/d3dkmddi.h:2479-2484]，因此只在 `RKG_DDI_LEVEL >= 32` 时写它。

- 本板的硬件光标只有一条转换路径：系统给的三种像素（单色 `0x1`、彩色 `0x2`、带掩码彩色 `0x4`，位值见 [SDK: shared/d3dkmddi.h:1695-1697]）一律转成预乘 ARGB 再交给光标混合器按 `Cd = Cs + (1 − As) × Cd` 合成。单色格式 AND 1、XOR 1 的像素是反色，带掩码彩色里掩码 `0xFF` 而颜色非 0 的像素是异或，这两种都做不出来；形状 DDI 遇到时返回失败，由系统改画软件光标（见[光标图层的能力表](../../../display/scanout/cursor/design.md)）。
- 因为报 1 描述的就是这条路径的限制，`RkgQaiDriverCaps` 在报硬件光标的同一个分支里把这一位报 1。判据与 `PointerCaps` 相同：`HwCursor` 非 0 且光标图层已绑上。没报硬件光标时（`HwCursor = 0`、图层没绑上，或显示没开、只计算变体）这一位保持 0——系统自己画光标，不受这条路径的限制 `[推断]`。
- 与叠加平面开不开无关：这一位说的是光标自己的混合能力，`SupportMultiPlaneOverlay` 报与不报都不改变它。
- 3.2 档的包未在开发板上运行；系统读到这一位之后是否改走别的呈现路径，未验证。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两处 `WDDMVersion` 按编译级别取，与 `Init.Version` 同一份对照 | 表布局与能力结构随版本变；两处版本来自同一张表，不会漂移 | 写死一个版本：改级别时漏改一处，系统按另一套布局读结构 | 维护者决定 |
| 缺省一个节点 `NbAsymetricProcessingNodes = 1` | CSF 单队列组，只有一个处理节点；视频节点只在视频可用且硬件调度没有生效时报，报出的节点 1 只报不调度 | 报多节点：没有硬件队列。视频节点是例外：它没有命令处理器，作业由内核直接写寄存器启动，不挂队列也不挂组，见[节点与上下文的设计](../../../video/engine/nodes/design.md) | 代码 |
| 抢占粒度报图元边界与 dispatch 边界（200） | 固件能在指令之间停下，最细只到图元与 dispatch 边界 | 报三角形或线程组档：板上未验证 | 开发板实测 |
| 不声明运行时电源管理 | 空闲关电由驱动自己做，不交给系统的电源组件 | 声明电源组件：要实做 `PowerRuntimeControlRequest` 与组件状态 | 维护者决定 |
| 段 2 不存在时只报 1 个段 | 取值不合契约时宁可只报 1 段，不报无效段 | 固定报 2 个段 | 代码 |
| `PHYSICALADAPTERCAPS` 填 `StartDevice` 的 `DeviceHandle` | VidMm 用它找回本适配器的 PnP 对象 | 回 0 或保留系统带进来的值：开发板实测蓝屏 `0x7E` | 开发板实测 |
| `PageTableSegmentId` 填 0 | 只报 1 个普通段时，段号 2 不存在 | 填 2：与段数不符，开发板实测只计算变体蓝屏、显示变体在 AddAdapter 被拒 | 开发板实测 |
| 24/25/26 报 0 并降噪日志 | 系统每秒轮询，返回不支持会刷日志 | 返回不支持 | 代码 |
| 类型 16 在显示打开时空位返回成功 | 返回不支持会让系统无法创建显示相关对象 | 恒返回不支持 | 代码 |
| `DisplayID` 回长度 0 | 两个口都是 HDMI，只有 EDID | 编一份 DisplayID 描述符 | 代码 |
| `UMDRIVERPRIVATE` 无头时按 `VERSION` 回答 | 系统不传输入，只能靠约定 | 返回参数错：工具分辨不出适配器 | 开发板实测 |
| 34、35 返回成功，36～46 返回不支持 | 34、35 是硬件事实，能如实上报；其余功能都没有握手 | 全部返回不支持：丢掉两个能回答的事实 | 代码 |
| 34～46 第一次被查询写一行，之后只计数 | 这几类多久被查询一次未知，每次记一行会刷日志 | 每次记一行：开发板上没有证据，可能每秒一次 | 代码 |
| 34～46 用本项目的类型号 | 2.7 档头文件没有这些枚举名，引用枚举常量编不过 | 直接引用 `DXGKQAITYPE_*`：低级别编不过 | `[SDK: shared/d3dkmddi.h:1851-1869]` |
