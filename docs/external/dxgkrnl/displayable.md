# 可显示分配能力的系统处理

- 文档号：`EXT-DXG-DSPL`。

本文件写内核驱动声明 `DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport` 之后，dxgkrnl、dxgmms2 与 D3D 运行时怎样使用这一位。每条写条件、系统的行为、对驱动的要求和依据。

- dxgkrnl 与 dxgmms2 的事实除标注外来自这两个映像的反汇编，句中写明函数名；映像版本见 [README](README.md#映像版本)。
- D3D 运行时的事实来自电脑上 x64 `d3d11.dll` 与 `d3d12core.dll` 的反汇编（公开符号）。开发板上的同名映像未核对。
- 本驱动的取值与缺口见[适配器能力报告的设计](../../kmd/lifecycle/adapter-caps/design.md#可显示分配（DisplayableSupport）)。

## 能力位与内核

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 能力位的位置 | 编译级别 WDDM 3.0 起 | `MiscCaps` 的第 6 位（值 0x40）；2.7～2.9 档的头文件里这一位属于 `Reserved` | 低于 3.0 档不写这一位 | `[SDK: shared/d3dkmddi.h:2478]` |
| 系统存的副本 | 适配器初始化 | `DXGADAPTER::Initialize` 把整份 `DXGK_DRIVERCAPS` 存进适配器对象，下文称"能力副本"。该函数在版本低于 2600 时清 `ComputeOnly`，另有一个分支清第 2、4 位，两处都不改第 6 位 | 系统不核这一位与 WDDM 版本是否相符 | — |
| 用户态查询类型 77 | `D3DKMTQueryAdapterInfo` 查 `KMTQAITYPE_WDDM_3_0_CAPS` | `DxgkQueryAdapterInfoImpl` 先把输出清 0。适配器关联的一个子对象存在时（子对象的含义未核），`DisplayableSupported`（第 3 位）取 `MiscCaps` 第 6 位，两项翻转队列字段取系统的翻转队列状态 | 用户态看到的 `DisplayableSupported` 只由这一位决定 | `[SDK: shared/d3dkmthk.h:2456；shared/d3dkmdt.h:2185-2199]` |
| 内核的其它路径 | 任何时候 | dxgkrnl 读 `MiscCaps` 第 6 位的只有上一行；dxgmms2 不读适配器的能力副本。段选择、驻留、直接翻转与多平面叠加的判定都不看这一位 | 声明之后，内核的分配、驻留与翻页行为不变 | — |
| 内核驱动收到的信息 | 用户态建可显示分配 | `DXGK_ALLOCATIONINFOFLAGS`、`Flags2` 与 `DXGK_CREATEALLOCATIONFLAGS` 都没有可显示位；`D3DKMT_CREATEALLOCATIONFLAGS.SharedDisplayable` 与 `D3DDDI_ALLOCATIONINFO2.Flags.Primary` 都只到 dxgkrnl 为止，不下传 miniport（`DXGK_ALLOCATIONINFO.Flags` 是输出字段，`DXGKARG_CREATEALLOCATION.Flags` 只有 `Resource` 一位） | 内核驱动只能从用户态驱动的私有数据判断可显示与主表面身份 | `[SDK: shared/d3dkmddi.h:3750-3870、3944、3977-3988；shared/d3dkmthk.h:1576]` |

## 建分配的合取检查（SharedDisplayable 要求 Primary 位）

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 谁置 `SharedDisplayable` | 用户态调 `D3DKMTCreateAllocation`，资源带可显示位 | 运行库（`d3d11.dll` 的 `?AllocateCB@CDevice@NDXGI@@`）按资源对象的可显示处置置 `D3DKMT_CREATEALLOCATIONFlags.SharedDisplayable`（位 21），与这份分配的私有标志、格式是否可扫描无关；同一函数还置 `SwapChainBackBuffer`（位 10）——这一位由运行库置、驱动侧不可控，取自 `AllocateCB` 内按键查散列表得到的一个运行库可变条目，不是设备级常量。开发板实测通过合取的那一次（`B8G8R8A8`）这一位为 1；本次两种格式这一位的取值没有直接证据，按同一条代码路径推断 `[推断]`。运行库自己不算 `Primary`：它只把 `pAllocationInfo2[0].Flags` 的第 0 位镜像进运行时对象 | 带可显示位的资源建分配时由用户态驱动置 `Flags.Primary` | d3d11 `?AllocateCB@CDevice@NDXGI@@`（位 10 的取值来自该函数内的散列表查表）、[推断]（资源对象里可显示处置字段的语义没有符号可证；本次两种格式的位 10 取值） |
| 合取检查 | `D3DKMT_CREATEALLOCATIONFlags.SharedDisplayable` 为 1 | `DXGDEVICE::OpenResourceObject` 要求三项同时成立：`SwapChainBackBuffer`（位 10）、`D3DKMT_CREATEALLOCATION.NumAllocations` 非 0、`pAllocationInfo2[0].Flags.Primary`（位 0）。任一项不满足即记 triage 事件 2786（消息原文 `Device 0x%I64x: Attempting to create shared displayable resource without expected flags, returning 0x%I64x`）并回 `STATUS_INVALID_PARAMETER`（`0xC000000D`）。三项都成立时给内部标志加位 14，流程继续 | `NumAllocations` 与 `SwapChainBackBuffer` 已由调用形状与运行库保证；驱动唯一能控制的是 `Flags.Primary` | dxgkrnl `DXGDEVICE::OpenResourceObject`（被检的 `NumAllocations` 取自它的第一参数 `D3DKMT_CREATEALLOCATION` `[SDK: shared/d3dkmthk.h:1608-1638]`） |
| 返回码的翻译 | `OpenResourceObject` 回 `STATUS_INVALID_PARAMETER` | 运行库把 NTSTATUS 过一遍 `?NTStatusToHResult@CDevice@NDXGI@@`：`0xC000000D` 查表得 `0x80070057`（`E_INVALIDARG`），这是用户态驱动从 `pfnAllocateCb` 看到的返回值 | 排障时按 `0x80070057` 回溯到这一层，不要在驱动里找参数校验 | d3d11 `?NTStatusToHResult@CUMDAdapter@NDXGI@@` |
| 检查的位置 | 每次建分配 | `DXGDEVICE::CreateAllocation`（`?DxgkCreateAllocationInternal@@` 的下游，`D3DKMTCreateAllocation` 与 `D3DKMTCreateAllocation2` 两个入口共用）在调 `OpenResourceObject` 之前先把 `pAllocationInfo2` 数组逐分配过一遍：带 `Flags.Primary` 的分配在这一遍就做 `VidPnSourceId` 检查（见下一行）。之后才调 `OpenResourceObject`，它返回失败状态就直接走失败收尾，不调 `CreateAllocationObjects`、不调 `CreateDriverAllocations`，也就不回调 miniport 的 `DxgkDdiCreateAllocation` | 被这两层拒的建分配在内核日志里没有驱动侧的任何行：既没有 `created`，也没有拒绝行 | dxgkrnl `DXGDEVICE::CreateAllocation`（预遍历在调 `OpenResourceObject` 之前）、开发板实测 |
| `VidPnSourceId` | 建分配的入参里带 `Flags.Primary`（上面的预遍历） | 合取检查（`OpenResourceObject`）不读 `VidPnSourceId`；拒它的是预遍历本身：带 `Flags.Primary` 的分配要求 `VidPnSourceId` 无符号小于设备对象里记的一个计数（它与设备显示对象里记的值做一致性核对，不一致只记事件继续），不小于即记事件 5061（`0x13c5`）、以 `STATUS_INVALID_PARAMETER` 走失败收尾，合取检查不再执行 | 填有效源号：描述里的值有效就按原样写（直接翻转要求两份托管主表面同一个源）；描述给 `0xFFFFFFFF` 时改填 0——0 是第一个源，任何设备都认，0xFFFFFFFF 恒不小于源数、必被拒 | dxgkrnl `DXGDEVICE::CreateAllocation`（比较的一侧是 `D3DDDI_ALLOCATIONINFO2.VidPnSourceId`，另一侧是设备对象里的计数；计数字段的含义未核，它是源数是按比较方向与显示对象核对推断 `[推断]`）、开发板实测（同一内核：对照会话 `alloc2 VidPnSourceId=0` 建得出，退步会话 `4294967295` 三种格式全被拒且内核日志没有这些分配） |

- 拒绝分支的锁定：`OpenResourceObject` 里回 `0xC000000D` 的出口有 10 处，单看反汇编不足以确定触发的是哪一处。本次把拒绝锁定到上表的合取检查，靠的是同一进程内的最小对照：`B8G8R8A8`（`alloc2 Flags=0x1`）创建成功，`fmt 10` 与 `fmt 24`（`alloc2 Flags=0x0`）被拒（开发板实测）。
- 内部位与 dxgmms2 的组合：`CreateShared` 让 dxgkrnl 给分配置 `Shareable` 内部位（位 29），`SwapChainBackBuffer` 让它在满足另几个条件时置位 21；用户态置了 `Primary` 之后，旧模式设备置 `Primary` 内部位（位 30），非旧模式设备置 `ManagedPrimary`（位 31）。dxgmms2 只把位 30 与 `Shareable` 的组合当拒绝条件（triage 2799），位 31 与 `Shareable` 同时出现是被接受的——开发板实测带 `Primary` 的 0x21 档共享可显示分配建得出。本驱动的旧模式归属没有直接核对，但这一位缺省时直接翻转的固定缓冲能成功，说明走的是非旧模式那条。段与 `CpuVisible` 的组合规则见 [直接翻转 › 系统为什么拒绝共享分配带 Primary 位](../../display/present/independent-flip/README.md)。
- 本驱动据此置 `Primary` 的位置与判据见 [D3D 共享资源 › design.md](../../d3d-umd/resources/shared-resources/design.md) 的"共享可显示分配必须带 Primary 位"一节。

## D3D 运行时

| 规则 | 条件 | 运行时的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| D3D11 的设备标志 | `CDevice::LLOCompleteLayerConstruction` 建设备时查类型 13 与 77 | 驱动版本不小于 2700 且 `DisplayableSupported` 为 1 时，置设备的可显示标志。厂商号 0x1002 另要求版本不小于 3100 | 本驱动在 3.0 档报版本 3000，满足版本条件 | `[SDK: shared/d3dkmthk.h:1959、1971、2370、2456]` |
| 给别的 API 用的描述 | 建带共享杂项标志的二维纹理 | `CDevice::IsCrossApiShareableTexture2D` 在标志为真时放宽绑定条件，运行时私有数据写入宽、高与格式 | 条件全文见 [D3D9 共享资源](../../d3d9/resources/shared-offer/README.md#D3D11%20运行时什么时候写宽、高与格式) | — |
| `SHARED_DISPLAYABLE` 纹理 | 应用以 `D3D11_RESOURCE_MISC_SHARED_DISPLAYABLE`（0x100000）建纹理 | `CDevice::CreateTexture2D_Worker` 在标志为假时拒绝。为真时附一份 0x2C 字节的主表面描述，即 `DXGI_DDI_PRIMARY_DESC` | 用户态驱动按共享可显示资源建分配 | `[SDK: um/d3d11.h:1267；um/dxgiddi.h:220-226]` |
| 逐格式的放行判据 | 同上，且格式不是 `B8G8R8A8_UNORM` | 运行库在校验层（`CCreateTexture2DValidator::Validate`）按用户态驱动的 `CheckFormatSupport` 应答判这个格式是否支持 `SHARED_DISPLAYABLE`：`D3DWDDM3_0DDI_FORMAT_SUPPORT_DISPLAYABLE`（0x00100000）没报的格式按 `E_OUTOFMEMORY`（0x8007000e）拒，`CreateResource` 调不到、内核收不到建分配。`B8G8R8A8_UNORM` 是经典翻页格式，不查这一位。必需格式也要报位：参照驱动（NVIDIA、Intel）在功能等级 11_1 与 10_1 下对六个必需格式都报（开发板实测本驱动不报时另两种必需格式无法创建） | 必须支持的可显示格式都在 `CheckFormatSupport` 报这一位（`P010` 与 `AYUV` 不含在内：内核不收这两种格式的可扫描分配） | `[SDK: um/d3d10umddi.h:450]`、d3d11 `CCreateTexture2DValidator::Validate`、开发板实测 |
| 主表面描述的取值 | 同上，且 `CDevice::GetDriverDDIVersion` 小于 0xA（枚举含义未核） | `Flags` 为 `DXGI_DDI_PRIMARY_OPTIONAL`；`VidPnSourceId` 调 `NDXGI::CUMDAdapter::GetPrimaryVidPnSourceId`，取该适配器对象的主源。包装对象里存着一个内层适配器对象的指针，由构造写入：一个构造把第二参数存成内层对象；另一个构造把内层对象置空，把第二参数另存一处。`CCreateDeviceCache::CUMDAdapterCache::Load` 按入参里的一个指针是否为空在两个构造之间选择：非空用前者、以它为内层对象，为空用后者。`GetPrimaryVidPnSourceId` 在内层对象为空时返回 `0xFFFFFFFF`，非空时转调内层对象的一个虚函数（更里层未核）。因此两种读数来自设备建在哪个适配器上，不随会话变化：开发板实测同一块板、同一份运行库下两种取值 0 与 `0xFFFFFFFF`；它们分别对应设备建在真 GPU 适配器与虚拟显示器适配器上，这一对应关系由板上对照推断 `[推断]`。基本显示适配器未测。宽、高与格式取纹理，`ModeDesc` 的 `Scaling` 不填。版本不小于 0xA 时整份描述都不填（连 `Flags` 在内都是栈上的残留值） | 不能扫描的格式可在 `DriverFlags` 置 `DXGI_DDI_PRIMARY_DRIVER_FLAG_NO_SCANOUT`，DXGI 不再对它用翻页式呈现；描述源号为 0xFFFFFFFF 时不能按原样写进 `D3DDDI_ALLOCATIONINFO2.VidPnSourceId`（含 `Primary` 的分配要求有效源号，见"建分配的合取检查"表的 `VidPnSourceId` 行），改填 0 | `[SDK: um/dxgiddi.h:194-218]`、d3d11 `CDevice::CreateTexture2D_Worker`、`NDXGI::CUMDAdapter::GetPrimaryVidPnSourceId`、`CCreateDeviceCache::CUMDAdapterCache::Load`、开发板实测（两种取值 0 与 4294967295） |
| 打开别的 API 建的资源 | `CDevice::OpenSharedResourceInternalImpl` 打开不是 DXGI 建的共享资源 | 标志为真时，运行时给打开后的纹理描述加 `SHARED_DISPLAYABLE` 位 | 用户态驱动的打开入参不含杂项位，不受影响 `[推断]` | — |
| D3D12 | `d3d12core.dll` 建设备 | 按同样的版本与厂商条件置设备的可显示标志；该标志的读者未核 | — | — |
| 其它组件 | 电脑上的 `dxgi.dll`、`dcomp.dll` 与 `d3d9.dll` | 按类型号 77 的常量搜索，没有直接查询 | DXGI 交换链、直接翻转与 D3D9 的打开路径不随这一位改变 `[推断]` | — |

- 微软文档只写这一位表示"驱动支持可显示功能"，WDDM 3.0 起有效 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_drivercaps]`。
- `D3DKMT_WDDM_3_0_CAPS` 的文档写明它由系统按驱动在初始化时报的能力填写 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmdt/ns-d3dkmdt-d3dkmt_wddm_3_0_caps]`。
- `dwmcore.dll` 是否读 `DisplayableSupported` 未核：其中有 9 处常量 77，未逐处核对是否是这一查询。

## 同一驱动包上直接翻转与主源读数的变化

用户态向系统查两项：类型 19（`KMTQAITYPE_DIRECTFLIP_SUPPORT`）报告这块适配器是否支持直接翻转，主表面描述里的 `VidPnSourceId` 报告这块适配器的主显示源的编号。两项读数在同一份驱动包上都会变化，但由不同的状态决定，判定路径互不相交。本节写两项的判定条件、开发板上出现过的组合，以及驱动侧能否消除。

### 类型 19 的判定条件

`DxgkQueryAdapterInfoImpl` 的类型 19 分支按两条规则返回 0 或 1。

| 规则 | 条件 | 结果 |
|---|---|---|
| 第三参数（配对显示适配器，含义未核） | 函数第三参数非空，且它的适配器标志字第 8 位置位 | 返回 0 |
| 适配器自己的副本 | 其余情况读能力副本里的 `SupportDirectFlip`，值为适配器初始化时存下的驱动上报值 | 非 0 返回 1，为 0 返回 0 |

- 第三参数为空时跳过配对显示适配器这条检查。
- 读能力副本要经过适配器关联的子对象，类型 77 分支也经过它，子对象的含义未核；配对显示适配器标志字第 8 位的含义未核。
- 类型 28 分支同法取能力副本里的 `FlipCaps.FlipIndependent`，不看段与显示状态。
- 两个分支仅读适配器对象里的副本与配对显示适配器的标志位，不读会话、拓扑、`dwm` 状态或调用进程。因此同一适配器在初始化之后，无论从哪个会话查询，结果固定。
- 会话 0 与会话 1 读出不同的值，前提是两个会话的进程查询的不是同一个适配器对象（见下文"测试程序选中哪个适配器"）。

### 初始化时清掉副本

`DXGADAPTER::Initialize` 里有一条清零路径。

| 项 | 内容 |
|---|---|
| 条件 | `SupportDirectFlip` 副本非 0、适配器对象的半虚拟化标志字节为 0；适配器关联的子对象非空时还要 VidMm 返回 0 才清，为空时直接清 |
| 动作 | 子对象非空时经它调 VidMm 的接口，返回 0 时清除、非 0 时跳过；子对象为空时直接清除 |
| 结果 | 一次写入同时清掉 `SupportDirectFlip` 与 `SupportMultiPlaneOverlay` 两个副本，不记 triage，适配器仍然启动 |
| 驱动能得知吗 | 驱动收不到这次清除的通知，也没有查询它的接口；清除之后类型 19 返回 0 |

VidMm 判定用的门槛在 dxgmms2：`VIDMM_GLOBAL::ReadConfiguration` 把 `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\MemoryManager` 的 `DirectFlipMemoryRequirement` 缺省设为 200 MB；段初始化函数（没有符号名，由 `VIDMM_PHYSICAL_ADAPTER::Initialize` 调用）累加含 `DirectFlip`（0x400）标志的段的长度，与 `DirectFlipMemoryRequirement` 比较，结果记成 VidMm 对象里的一个"直接翻转可用"字节；`VidMmUseDirectFlip` 只读这个字节，值为 0 时返回 0、非 0 时返回 1。段标志与配置项的完整规则见[直接翻转与独立翻转的能力判定](flip-vsync.md#直接翻转与独立翻转的能力判定)。

### 段长低于门槛的后果

光圈段固定 1 GiB（`RKG_VOPMMU_APERTURE_SIZE`），段描述符带 `DirectFlip`（0x400）标志；`SupportDirectFlip` 在 `GpuDisplay = 1` 且 `vop_mmu` 就绪（光圈段可用）时上报，未就绪时翻页与扫描分配拒绝。退役前扫描段为可扫描内存段时，预留连续块的容量门槛与 256/128 MiB 档位仍生效：128 MiB 的段扣掉留给硬件光标的 64 KiB 后按 MiB 取整为 127 MB，低于 200 MB 门槛，系统在适配器初始化时清掉 `SupportDirectFlip`，类型 19 返回 0；这条随扫描段退役已不适用。

类型 19 得到 0 的现行成因：查询的适配器不是 GPU 内核驱动创建的适配器。系统里另有虚拟显示器适配器（`ROOT\DEVGEN\RK3588IDD` 的 IddCx 驱动），它报告 0。该适配器的 `SupportDirectFlip` 副本来源未核；已知它不是 GPU 内核驱动创建的适配器，`Dev->Disp->GpuDisplay` 开关不作用于它。

### 测试程序选中哪个适配器

`d3d11probe`（`mesa/tests/d3d11probe/d3d11probe.c`）按名字选择适配器：`EnumAdapters1` 的循环命中后不跳出（枚举失败时仍有 `break`），每遇到一个名字含 `RK3588`（不区分大小写）的适配器就覆盖一次选择，最终选中最后一个匹配的适配器。`-luid` 可以显式指定适配器，不受这一顺序影响。

虚拟显示器适配器（`ROOT\DEVGEN\RK3588IDD`，PnP 名 `RK3588 Virtual Monitor`）在 DXGI 里同样报告名字 `RK3588 Mali-G610 GPU (WDDM render-only)`、厂商号 `0x50434b52`、设备号 `0x35303033`，与真 GPU 适配器相同。按名字无法区分两者。输出个数只在交互会话（会话 1）里可区分：开发板实测真 GPU 适配器 `hwcomp outputs=2`、虚拟显示器适配器 `hwcomp outputs=0`。会话 0 是非交互会话，真 GPU 适配器也报告 `outputs=0`（开发板实测选中 ACPI 真适配器，类型 19 为 1、`outputs=0`），该会话里只能按 LUID 区分两个适配器。

### 两项读数在开发板上的组合

| 设备建在哪个适配器 | 段长 | 类型 19 | `hwcomp outputs`（会话 1） | 主表面源号 |
|---|---|---|---|---|
| 真 GPU 适配器 | 退役前板上读数：达到 200 MB 门槛，该次日志没有 `scanseg` 与 `qai` 警告 | 1 | 2 | 0 |
| 真 GPU 适配器 | 退役前板上读数：127 MB，日志有 `W scanseg` 与 `W qai` | 0 | 2 | 0 `[推断]` |
| 虚拟显示器适配器 | — | 0 | 0 | `0xFFFFFFFF` |

- 表内第 1 行的状态按类型 19 为 1 判定。退役前该次日志没有 `scanseg` 与 `qai` 警告是同一状态的旁证；日志的捕获窗口是否覆盖适配器初始化未核，不能据这一条排除更早的一次回退。
- 表内 `hwcomp outputs` 一列只适用于交互会话；会话 0 里真 GPU 适配器也报告 `outputs=0`（开发板实测），那一会话的读数不按这一列区分适配器，按 LUID 区分。
- 表内第 2 行的源号没有实测：127 MB 状态下只运行了 `-dflip` 与 `-mpo`，没有运行 `-displayable`；`0` 取自同一真 GPU 适配器在 200 MB 状态下的读数 `[推断]`。
- 表内"虚拟显示器适配器"一行的类型 19 与输出个数为开发板实测；源号 `0xFFFFFFFF` 与设备建在虚拟显示器适配器上的对应关系由同一进程的其余读数推断 `[推断]`，内层适配器对象为空的机制见"D3D 运行时"表的"主表面描述的取值"行。
- 表内"设备建在哪个适配器"指探针按 `EnumAdapters1` 选中的枚举项；在虚拟显示器项上建的设备仍由 GPU 用户态驱动执行（同一进程加载 `rk3588gpu_umd_arm64.dll`），两者不矛盾。
- 同一次开机的两个会话读出的类型 19 不同：开发板实测过一次，会话 0 的枚举顺序把真 GPU 适配器排在后面，查询真 GPU 适配器，类型 19 为 1；会话 1 的顺序相反，查询排在后面的虚拟显示器适配器，类型 19 为 0。差异来自枚举顺序与"取最后一个匹配"的选择规则，不是系统按会话分别回答。
- `NDXGI::CUMDAdapter::GetPrimaryVidPnSourceId` 取被查询适配器自己的主显示源。它与系统主显示器所在适配器的关系未核：缺少主屏落在虚拟显示器上时的 `-displayable` 读数，不能写成两者无关。
- 开发板上的两件变化分别对应两条成因：虚拟显示器从停用改为缺省启用，系统里多出一个同名适配器，设备可以建在它上面，于是类型 19 为 0、源号为 `0xFFFFFFFF`；多次重启与断电改变连续内存的占用情况，256 MiB 连续块分配失败，退回 128 MiB 后真 GPU 适配器的副本也被清掉，此时即使只剩真 GPU 适配器，类型 19 仍为 0。硬件调度开关的切换与这两项读数没有直接证据，不作为成因。

### 驱动侧能否消除

系统在适配器初始化里清位，GPU 内核驱动收不到通知，也没有接口改回，因此 GPU 内核驱动无法越过这次清除。GPU 内核驱动可以影响的是段长：找不到 256 MiB 连续块时，先按不小于 200 MB 的尺寸重试（例如 208 MiB），再退到 128 MiB；或者更早预留，减少连续内存碎片。代价：多一次连续内存分配尝试。用户态侧，源号 `0xFFFFFFFF` 改填 0 已在建分配路径上覆盖（见"建分配的合取检查"表的 `VidPnSourceId` 行），其它路径不需重复这一改填，除非另有把描述里的源号按原样下传的入口。
