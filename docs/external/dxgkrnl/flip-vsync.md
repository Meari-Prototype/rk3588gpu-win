# 翻页与垂直同步

- 文档号：`EXT-DXG-FLIP`。

本文件写翻页输入的语义、垂直同步的上报方式、中断开关的时序要求、周期监控栅栏的值，以及系统怎样判定直接翻转与独立翻转支持。每条写条件、系统的行为、对驱动的要求和依据。"关平面翻页"、"源的活动状态"、"位块 Present"、"周期监控栅栏的值"与"直接翻转"五节的事实除标注外来自 dxgkrnl 与 dxgmms2 的反汇编与转储，句中写明函数名；映像版本见 [README](README.md#映像版本)。

寄存器与提交时序见[显示控制器 VOP2 与 HDMI](../vop2-hdmi/README.md)。

## 翻页的输入

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 主表面地址的口径 | 调 `DxgkDdiSetVidPnSourceAddress`，传入 `PrimarySegment` 与 `PrimaryAddress` | 地址是主表面在段内的位置。板上给的是哪种口径、实测值多少，见[翻页的硬件与系统事实](../../display/scanout/flip/platform.md) | 段描述的 `BaseAddress` 是段的 GPU 逻辑基址，段地址按含这个基址的口径解释；两种口径并存时，块基址小于段长就会让两段数值区间重叠、换算出错 | `[SDK: shared/d3dkmddi.h:2723]` |
| 看不到分配的属性 | 同上 | 系统只传段号与段内地址，不传分配的格式、行距或尺寸 | 只能用提交模式核对能不能直接扫描输出 | `—` |
| 合成的节奏 | 桌面合成完成 | 调一次这个 DDI，交出新的主表面；随后释放上一块缓冲 | 这次调用就要把地址交给硬件，不能攒到下一次 `[推断]` | `—` |
| 失败的处置 | 驱动返回失败 | 系统重试同一帧，没有别的路 | 返回码不改变系统的行为，把原因写进日志 | `[推断]` |

- WDK 没有直接写 `PrimaryAddress` 用哪种口径；开发板实测它等于块基址，即含段基址的口径。
- 地址换算还要核整面在块内、不跨 4 GiB。这两条是全驱动共用的换算函数做的。

## ContextCount

| 项 | 内容 |
|---|---|
| 条件 | `DXGKARG_SETVIDPNSOURCEADDRESS.ContextCount` 为 0 |
| 系统的行为 | 没有查到定义。推断表示这个源当前没有呈现上下文，见下面的两条读法 |
| 对驱动的要求 | 按模式切换处理：可以慢、可以读回确认。非 0 时按每帧翻页处理，只写、不等 |
| 依据 | `[推断]` |

- 推断一：0 表示这个源当前没有呈现上下文，系统在做模式切换。
- 推断二：0 也可能只表示"这次不是每帧翻页"。两种读法对驱动的处理相同。
- 这条划分是驱动的选择，不是系统的规定。系统没有要求 `ContextCount` 为 0 时必须慢 `[推断]`。
- `SetVidPnSourceAddress` 允许在 `DISPATCH_LEVEL` 调用，那里不能睡眠。慢路径要先判 IRQL。
- 慢路径超时后驱动回写旧地址，并返回失败。系统看到的是这一帧没生效。

## 关平面翻页

系统在释放源的属主时，另发一次"关平面"的翻页。它用多平面叠加的设扫描地址接口，不用 `DxgkDdiSetVidPnSourceAddress`。
这一组接口有三版，系统用到前两路：第 1 版（下面这张表）与第 3 版（销毁平面上的分配，见[第 3 版](#第%203%20版：销毁平面上的分配)）。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 什么时候发 | 释放源的属主、改显示拓扑 | `DXGPROCESS::ReleaseVidPnSourceOwners` → `ReleaseVidPnSourceOwner` → `DisablePrimaryOnDevice` → `FlushPresentReferencesAndDisableOverlays` → `VidSchFlushPresentReferencesAndDisableOverlays` → `VidSchiSubmitDisablePlanesFlip` | 这条路径每次 dwm 退出与每次改拓扑都会执行 | 开发板实测 |
| 用哪个接口 | 同上 | 适配器 DDI 表的 `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay` 一格。包装是 `ADAPTER_DISPLAY::DdiSetVidPnSourceAddressWithMultiPlaneOverlay` | 挂 `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay`。挂 `…Overlay3` 不解决这次调用 | `—` |
| 调用前不判空 | 驱动没挂这一项 | 包装直接调用这个空指针，蓝屏 `0xD1`，参数 0 / 0xB / 8 / 0（访问地址 0、IRQL 0xB、8 = 取指令、出错指令地址 0） | 不挂就会在第一次关平面时蓝屏 | 开发板实测 |
| 传给驱动什么 | 同上 | 传 `DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY`：`ContextCount`、`Context[]`、`Flags`、`VidPnSourceId`、`PlaneCount`、`pPlanes[]`（`DXGK_MULTIPLANE_OVERLAY_PLANE`）、`Duration` | 只读这份结构；平面数组每项有 `LayerIndex`、`Enabled`、`AllocationSegment`、`AllocationAddress`、`hAllocation`、`PlaneAttributes` | `[SDK: d3dkmddi.h:6398-6411、:420-428]` |
| 调用上下文 | 同上 | dxgmms2 的 `VidSchiExecuteMmIoFlip` 在 PASSIVE 侧把参数填在栈上，再用 `DpSynchronizeExecution` 在中断同步里调 DDI | 与每帧翻页同一个上下文：可以在 DIRQL，不能睡眠、不能分配 | `[SDK: d3dkmddi.h:6415-6418]` |
| 用哪个版本的多平面叠加接口 | 同上 | 两个 ISR 都是多平面叠加版本：`VidSchiExecuteMmIoFlipMultiPlaneOverlayAtISR` 与 `…AtISR2`。选哪个看适配器的两个字节与一个函数指针，不看驱动报告的能力位 | 驱动不报告多平面叠加能力时这条路仍然执行，改能力位挡不住 | `—` |
| 关平面的平面数 | 同上 | 参数由 `VidSchiSubmitDisablePlanesFlip` 造。平面数写进 `PlaneCount`，平面表指针写进 `pPlanes` | 按 `PlaneCount` 与 `Enabled` 分支，不要假设一定有一个平面 | `—` |
| 这次翻页何时视为完成 | 驱动返回成功之后 | 翻页项不含多平面标志时（含标志的见下一行），下一次 `CRTC_VSYNC` 上报的 `PhysicalAddress` 与这次翻页项里记的地址相等，才推进这次翻页。每源结构里记的目标号（转储里源 0 是 1、源 1 是 0）只用来按 `VidPnTargetId` 找源，不参与比较。比对在 dxgmms2 的 `VidSchiProcessIsrVSync` 与 `VidSchiIsExpectedVSyncCookie` | 不含多平面标志的翻页：上报的地址必须是这次翻页要扫描的地址，不能是旧的 | 开发板实测 |
| 报告 `CRTC_VSYNC` 够不够 | 驱动返回成功之后；分翻页项有无多平面标志（翻页项标志字里的一位）两种 | `VidSchiProcessIsrVSync` 判四种通知类型：`DXGK_INTERRUPT_CRTC_VSYNC`（3）与多平面叠加的 7、10、18。比对在 `VidSchiIsExpectedVSyncCookie`，先看翻页项的多平面标志。不含标志：类型 3 比目标号与 `PhysicalAddress`，相等才完成。含标志：类型 3 直接判不匹配，这一项永远不完成；类型 10 按翻页项的图层位图逐层比 `PresentId`，相等才完成。类型 7、18 本驱动不上报，本文不展开。这一位与呈现标志 `FlipWithMultiPlaneOverlay`（`0x1000`）一致：适配器报告了多平面叠加时 dwm 的呈现是 `0x100c`，没报时是 `0xc` `[推断]` | 按翻页项分两种。不带多平面标志：现有的 `CRTC_VSYNC` 上报够用，`PhysicalAddress` 填这次翻页要扫的地址。带多平面标志：`CRTC_VSYNC` 完成不了，必须上报带 `PresentId` 的多平面叠加类型。本驱动用 `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`（10），填图层 0 的层号与 `PresentId`；`PresentId` 必须等于翻页项里该层的编号，第 3 版设扫描地址为每个平面分配一个 `PresentId`。修法目前只通过主机单测，板上未验证 | `[SDK: d3dkmddi.h:186（FlipWithMultiPlaneOverlay）、:6497-6512（第 3 版平面的 PresentId）]`、开发板实测 |
| 关平面之后分配的去向 | 这次翻页之后 | 调用链的名字是"冲掉呈现引用再关叠加"：系统随即丢掉主表面的呈现引用，VidMm 可以把这个分配换出光圈段（换出的具体时机没有查到） | 不要假设这块内存还会一直是这次的画面；继续扫旧地址不会访问未映射的内存（光圈段经 `vop_mmu` 页表映射） | `[推断]` |

- 不带多平面标志的翻页项停在未完成状态、又不改报类型时的后果：源 0 翻页队列的队首一直不完成，约 2 秒后 `VidSchiCheckFlipQueueTimeout` 上报超时，`VidSchiReportHwHang` 以原因 3 进入超时恢复；dwm 反复超时恢复，转储那次开机的历史表有 10 次，随后蓝屏 `0x116`。转储里源 0 翻页队列队首的多平面标志置位、状态 5；缺省档的转储里这一位是 0（开发板实测）。
- 两个转储的栈只有入口不同：一个是 `ReleaseVidPnSourceOwner`（dwm 退出），一个是 `SetTimingsFromVidPn`（改拓扑）。中间到 DDI 的那一段完全相同（开发板实测）。
- 调用前不判空与核态有关：核态的 `_guard_check_icall` 不判空，因此空槽没有别的保护。
- 适配器里的 DDI 表不是 `DRIVER_INITIALIZATION_DATA` 的整份拷贝 `[SDK: dispmprt.h:2716-2770]`。三个多平面叠加接口在表里各占一格，各有自己的包装函数：挂了其中一个，不会顶替另一个。

### 第 3 版：销毁平面上的分配

销毁一块在平面配置里的分配时，系统用第 3 版 `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3`，仍然不看驱动报告的能力位。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 什么时候发 | `D3DKMTDestroyAllocation` 销毁一块在平面配置里的分配 | `DxgkDestroyAllocation2` → `DxgkDestroyAllocationHelper` → `DxgkDestroyAllocationInternal` → `ADAPTER_DISPLAY::DisableMPOPlanes` | 每次 dwm 换主表面、每次桌面拓扑改动都会走到 | 开发板实测 |
| 前提 | 该源的平面配置里有这块分配 | `DisableMPOPlanes` 先 `GetLatestPlaneConfigInternal`，取不到平面配置就跳过 | 没有平面配置时不调 DDI | `—` |
| 用哪个接口 | 同上 | 第 3 版：`VIDSCH_EXPORT::VidSchSetVidPnSourceAddressWithMultiPlaneOverlay3` → dxgmms2 → `ADAPTER_DISPLAY::DdiSetVidPnSourceAddressWithMultiPlaneOverlay3` → 适配器 DDI 表里第 3 版那一格 | 挂 `DxgkDdiSetVidPnSourceAddressWithMultiPlaneOverlay3`。只挂第 1 版挡不住这一路 | `—` |
| 调用前不判空 | 驱动没挂这一项 | 空槽直接调用地址 0：蓝屏 `0x3B`，`Arg1 = 0xffffffff80000003`，栈里的 `KiArm64ExceptionVectors` 之上是 `dxgkrnl!ADAPTER_DISPLAY_DdiSetVidPnSourceAddressWithMultiPlaneOverlay3` | 不挂就会在第一次销毁平面上的分配时蓝屏 | 开发板实测 |
| 传给驱动什么 | 同上 | `DXGKARG_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3`：`VidPnSourceId`、`InputFlags`、`OutputFlags`、`PlaneCount`、`ppPlanes`、`pPostComposition`、`Duration`、`pHDRMetaData`、`TargetFlipTime` | 只读这份结构；平面是 `DXGK_MULTIPLANE_OVERLAY_PLANE3` 的指针 | `[SDK: d3dkmddi.h:6542-6557、:6497-6512]` |
| 平面开着在哪一位 | 同上 | 第 3 版的平面结构没有 `Enabled` 字段：平面是否开着是 `DXGK_PLANE_SPECIFIC_INPUT_FLAGS.Enabled`（bit0），关掉的平面通常不在表里（`PlaneCount` 为 0） | 按 `InputFlags.Enabled` 与 `PlaneCount` 两项分支 | `[SDK: d3dkmddi.h:6284-6305、:6497-6512]` |
| 段与地址在哪 | 同上 | 第 3 版的平面没有 `AllocationSegment` / `AllocationAddress`：它们在 `DXGK_PRIMARYCONTEXTDATA` 里，`SegmentId` + `SegmentAddress`，或 MMU 那一支的 `MmuId` + 虚拟地址 | 取上下文数据的第 0 项；`ContextCount` 为 0 或指针为空时拒绝并写原因 | `[SDK: d3dkmddi.h:6481-6495、:6502-6506]` |
| 关平面之后 | 这次翻页之后 | 平面配置里没有层了时，`DisableMPOPlanes` 另调 `DisableAllPlanesOnVidPnSourcesImmediate` | 与第 1 版的关平面同一处置：不写寄存器，继续扫上一帧 | `—` |

- 第 3 版的包装把入参原样转发，没有"第 3 版退化成第 1 版"的回退分支。
- 两个版本的入参字段对照：第 1 版的 `pPlanes[i].Enabled` 对应第 3 版的 `ppPlanes[i]->InputFlags.Enabled`；第 1 版的 `AllocationSegment`/`AllocationAddress`/`hAllocation` 对应第 3 版 `ppContextData[0]->SegmentId`/`SegmentAddress`/`hAllocation` `[SDK: d3dkmddi.h:6398-6411、:6542-6557、:6481-6495]`。
- 系统对这三个接口的返回值记一条"非法 NTSTATUS" triage，但不按成功继续：被拒的这次翻页留在该源的翻页队列里，每次垂直同步重发一次，完成仍按地址比，因此队列可以一直停在未完成状态。转储里 60 Hz × 413 s 共重发 24799 次（开发板实测）。

## 源的活动状态与扫描地址的写入

系统只在"这个源是活动的"时候，才把 `SetDisplayMode` 传入的主表面交给扫描。判断在 `DXGDEVICE::SetDisplayMode` 里做，驱动看不到这次跳过。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 源不活动时 `SetDisplayMode` 只返回成功、不调 DDI | 系统处理 `pfnSetDisplayModeCb` | `DXGDEVICE::SetDisplayMode` 调 `ADAPTER_DISPLAY::UpdateModeWithPrimary`；后者先调 `DXGADAPTER::IsVSyncAvailable(源)` 查询，为假就直接返回成功，不进 `VidSchSetVidPnSourceAddress` | 回调成功不代表扫描地址写了。判断要看内核驱动有没有收到 `SetVidPnSourceAddress` | `—` |
| 活动状态是每个源的一个字节 | 同上 | `IsVSyncAvailable` 读适配器每源结构里的活动字节，非 0 才视为活动 | 驱动无法直接读写这个字节 | `—` |
| 置 1 与清 0 的路径不同 | 模式时序提交、链路训练 | 置 1 在 `VIDPN_MGR::SetTimingsFromVidPn` 与 `UpdateTargetLinkTrainingStatus` 里调 `ADAPTER_DISPLAY::SetVidPnSourceActive(源, TRUE, …)`；清 0 在 `DmmDisableAllFailurePathsOnAdapter` 里按源掩码逐个调，参数为 FALSE。置 1 写上面那个字节 | 模式提交或链路训练失败时源会停在非活动状态 | `—` |
| 活动状态变化会调驱动 | `SetVidPnSourceActive` 带非空显示模式信息 | 它随即经驱动接口调 `DxgkDdiSetVidPnSourceVisibility`，可见性与活动状态一起变 | 驱动的可见性 DDI 日志能看出源被停用 | 开发板实测 |
| 隐藏路径先调光标 DDI | 同上 | `ADAPTER_DISPLAY::SetVidPnSourceVisibility` 先调 `DdiSetPointerPosition` 并丢弃返回值，再调 `DdiSetVidPnSourceVisibility` 并检查它；活动字节在进入这条路径之前已由 `SetVidPnSourceActive` 写好 | 光标 DDI 的返回码不参与活动状态；但 DDI 包装会为它记一条 triage，见下节 | `—` |
| 位块 Present 被拒不经过拓扑失败标记 | 内核态位块呈现返回 `STATUS_NOT_SUPPORTED` | `MarkPathsApplyFailure` 的调用者只有 `CCD_MODE_RESULT_SET` 构造、`ApplyTopologyOnAdapter`、`ApplyTopologyWorker`、`CheckAdapterViewSessionOwnership`，没有 `DxgkCddPresentOnScreen` / `DdiPresent` | 不能把 Present 被拒当成源停用的原因；两者要分别查 | `—` |

### 交接时建源视图失败会停用源

这是"源被停用"的一条已知路径，不是唯一路径。下文"杀 dwm 后的复现"里它没有留下任何 triage，见下面的"停用条件"。

`DxgkCreateSessionViewForCurrentSession` 先取当前会话数据，再调 `AddSourceViewToSession`。它有四个失败出口：

| 出口 | 条件 | 读的字段 | 返回 | 依据 |
|---|---|---|---|---|
| 会话数据不存在 | `DXGGLOBAL::GetSessionData` 返回空 | 当前进程的会话号；`DXGSESSIONDATA` 数组 | `0xC000000D`，triage 907 | `—` |
| 当前会话不拥有源 | `GetOwnedDisplaySource` 找不到 LUID 与源号 | 会话数据里的 `SESSION_ADAPTER` 列表；每个 `SESSION_ADAPTER` 下的 `DISPLAY_SOURCE` 列表与其中的源号 | `0xC000000D`，triage 4123 | `—` |
| 源被另一个会话视图占用 | 源的当前视图非空，且该视图的矩形与请求不同 | 源的当前视图、视图矩形 | `0xC000000D`，triage 4154 | `—` |
| 会话视图分配失败 | 为会话视图对象分配内存返回空 | 池分配 | `0xC0000017`，triage 4178 | `—` |

- 交接失败时 `CCD_TOPOLOGY::ApplyTopologyWorker` 把负返回值记进该源的拓扑结果；`FinalizeTopologyOnAdapter` 读到负值，置适配器的失败掩码、移除会话视图，最后调 `DmmDisableAllFailurePathsOnAdapter` 按源掩码停用源，后者再调 `SetVidPnSourceActive(FALSE)`。
- 循环前的 `DxgkRemoveAllSessionViewForCurrentSession` 在会话数据不存在时也返回 `0xC000000D`（triage 995），但返回值被丢弃；记进源的拓扑结果的是循环里的建视图调用。
- 源 0 的会话归属只由 `D3DKMT_SETVIDPNSOURCEOWNER` 的 SHARED（1）分支写。`DxgkUseAdapterViewInCurrentSession` 用 `AddAdapterToSession` 建当前会话的 `SESSION_ADAPTER`，再用 `AddDisplaySource@SESSION_ADAPTER` 挂源；后者只在源记录的属主为空或等于自己时成功 `[SDK: d3dkmthk.h:4159]`。
- 驱动没有接口写 `SESSION_ADAPTER` 或源记录的属主。驱动侧只有 `driver/qai.c` 的 `PresentationCaps.DriverSupportsCddDwmInterop` 一个开关可试，约 1 行；这一位是能力声明，系统按这一位选路 `[推断]`，置 0 后系统可能改发别的 GDI 呈现，要单独上板验证。
- 开发板实测，CDD 与 dwm 在同一会话：建 CDD GDI 设备（`flags 0x2`）的 pid `0x3E4` 是会话 1 的 csrss，dwm 的 `0x5C4` 也在会话 1。

### 三类 triage 的出处

| triage | 在哪个函数 | 检查什么 | 系统随后做什么 | 依据 |
|---|---|---|---|---|
| 刷新率分母为 0（`0x1BF7`） | `DXGDEVICE::SetDisplayMode` | 读 `DXGKARG_DESCRIBEALLOCATION.RefreshRate` 的分母；为 0 时记分子。这个结构由同函数调 `ADAPTER_RENDER::DdiDescribeAllocation` 填。见[刷新率的来源](#刷新率的来源与调用时机) | 记一条，返回 `0xC000000D`，直接到函数出口；不调 `UpdateModeWithPrimary`，这次模式设置失败，主表面不交给扫描 | `[SDK: d3dkmddi.h:4113-4126]` |
| 非法 NTSTATUS | 每个 `ADAPTER_*::Ddi*` 包装的公共出口，例如 `ADAPTER_DISPLAY::DdiSetPointerPosition` | 驱动 DDI 的返回值非 0。值原样记 | 记一条，然后按成功继续，不改这次调用的结果 | `—` |
| 取不到首选模式 | `UpdateGdiInfoForVidPnSource` | CDD 的 GDI 信息里要的监视器首选模式取不到（没有 EDID 或 DisplayID） | 记一条，GDI 信息按没有首选模式填 | `—` |
| 分配初始优先级为 0 | `CreateVidMmAllocations` | 分配创建时 `Priority` 为 0。驱动已设置初始优先级（缺省 NORMAL，主表面与光圈段里的可显示分配 HIGH） | 只记，不改分配 | `—` |

- 四条消息文字都取自 `dxgkrnl.sys` 的字符串区。
- 光标 DDI 是"非法 NTSTATUS"在板上的来源：本驱动 `RkgDispSetPointerPosition` 返回 `0xC0000002`，占位日志 28.378827 s 输出过一次，5 µs 后就是第一条 `visible 0`（开发板实测）。
- 刷新率那条按帧出现：CDD 每帧都调 `SetDisplayMode`。
- 这两个值原先按目标模式的 `VSyncFreq` 解释。开发板实测：目标模式与监视器源模式都报告 60 Hz 时，窗口里仍有 1758 条，与报告其它频率时的 1863 条差不多。
- 这两个值已核实为描述分配返回的 `RefreshRate`，不是目标模式或监视器模式的频率：系统读的是 `DXGKARG_DESCRIBEALLOCATION.RefreshRate` 的分子与分母；调用前这两个字段先清零，再由 `DdiDescribeAllocation` 填返回 `[SDK: d3dkmddi.h:4113-4126]`。
- 开发板实测：光标 DDI 返回 `STATUS_SUCCESS` 时，ETW 里没有非法 NTSTATUS。

### 刷新率的来源与调用时机

- 描述分配的入参来自 `SetDisplayMode` 的主分配：从 `pAllocation` 取句柄放进 `DXGKARG_DESCRIBEALLOCATION`，随后调 `ADAPTER_RENDER::DdiDescribeAllocation`。
- 包装先取得 DDI 同步，再经适配器的函数指针调内核驱动的 `DxgkDdiDescribeAllocation`。半虚拟化适配器（适配器对象的半虚拟化标志字节非 0，只有 `InitializeParavirtualizedAdapter` 写这一字节）用本地复制，不调内核驱动；板上不是半虚拟化 `[推断]`。
- 调用时机是每次 `SetDisplayMode` 执行到核模式这一段就调一次，不是每个分配只调一次；它也不按帧无条件重复，因为 `SetDisplayMode` 本身不是每帧都执行到这里。20～40 s 的板上日志里 `DescribeAllocation` 只有 8 条（#1～#3 标准分配、#4～#8 共享表面），且 #4 起每条都跟在新主表面之后（开发板实测）。
- 取返回的刷新率还要与当前模式比：`DXGDEVICE::SetDisplayMode` 用 `DMMVIDEOSIGNALMODE::IsFreqWithinToleranceRange` 把它和 `GetDisplayModeInfo` 返回结构里的两个频率比；不匹配时记 triage `0x1C16`、返回 `0xC01E0005`。
- 分母为 0 的分支直接跳到函数出口。它跳过了 `UpdateModeWithPrimary` 以及它之前的 `SetDisplayedPrimary`、`UpdateIndependentFlipState`、`DmmPowerOnOffTargetsFromSourceIfNecessary`。
- 同一函数里没有 `SetVidPnSourceVisibility` 或 `SetVidPnSourceActive` 的调用。刷新率返回失败之后，本函数不会隐藏源。

### 杀 dwm 后的复现

开发板实测（光标 DDI 返回 `0xC0000002`、描述分配返回刷新率 0/0 时）。ETW 窗口 21:39:15.235～21:40:05（板上时钟），11017 条事件 494，8 种组合：

| 类别 | 条数 | 事件里的值 | 首个时刻与 pid |
|---|---|---|---|
| 分配初始优先级为 0 | 7266 | 4309 | 21:39:15.242 / 1476 |
| 非法 NTSTATUS | 1874 | `0xC0000002` | 21:39:15.237 / 1476 |
| 刷新率分母为 0 | 1863 | 0（numerator） | 21:39:15.235 / 1476 |
| 找不到 DXGPROCESS | 10 | 2967 | 21:39:35.610 / 1476 |
| 取不到首选模式 | 2 | 两个监视器指针 | 21:39:37.107 / 8736 |
| 位块 Present 的 DMA 断言 | 1 + 1 | 9448、9497 | 21:39:35.529 / 996 |

- 刷新率与非法 NTSTATUS 成对出现，间隔约 2 ms，每帧一次（16.7 ms，60 Hz）；每帧另有 4 条分配优先级。
- 旧 dwm（pid 1476）从窗口开头就有这两类；新 dwm（pid 8736）从 21:39:35.7 起也有。
- 21:39:35.5（板上 259.02 s）是第二次停用。停用前后两类都在刷；257.014 s 源刚被置 1 的那 2 s 里也在刷。
- 窗口里没有 triage 4123、907、4154，也没有事件 666、923（开发板实测）。

### 停用条件

- **4123 不是每次停用都记**。259.02 s 的停用落在窗口里，窗口里没有 4123。4123 的结论只在 20:35 那轮的日志上成立，不能当板上事实。
- 三类 triage 都不在 `ApplyTopologyWorker → FinalizeTopologyOnAdapter → DmmDisableAllFailurePathsOnAdapter` 这条路上。刷新率在 `DXGDEVICE::SetDisplayMode`（CDD 每帧的模式设置），非法 NTSTATUS 在 DDI 包装（光标 DDI 经可见性隐藏路径），首选模式在 `UpdateGdiInfoForVidPnSource`（CDD 的 GDI 信息）。
- 板上同时成立的两件事：每帧的 `SetDisplayMode` 因刷新率分母 0 返回失败；可见性 DDI 每帧收到一次隐藏请求（`visible 0` 约 16.7 ms 一条，256.87～260.23 s 连续）（开发板实测）。
- 因此现在能确定的是：源不活动是这两件事的结果。第一次停用（28.38 s）之前发生了什么，还没有数据。
- 还缺的数据：覆盖 20～35 s 的 ETW 窗口。要看的是停用那一秒有没有 4123、666、923，以及 `0x1BF7` 在停用之前是否已经在刷。
- 光标 DDI 返回成功、DMA 缓冲写 16 字节时，停用仍出现：开机 31.73 s、杀 dwm 后 205.05 s（开发板实测）。dwm 约每 0.1 s 建一个新主表面，每个之后是一次共享表面的描述分配，接着一条 `visible 0`。和上面的刷新率事实合起来看：每次 `SetDisplayMode` 读到共享表面返回的 0/0 就失败。隐藏源不在 `SetDisplayMode` 里，`visible 0` 的调用方未查明 `[推断]`。
- 共享表面的描述返回 `60/1` 时（开发板实测）：源只在 29.40 s 登录画面交给桌面时隐藏两次，29.49 s 恢复，之后不再隐藏；dwm 翻页上屏。和上一条合起来看，反复隐藏源是 0/0 刷新率的后果。
- 采法：进桌面之前开 `logman start <会话名> -p Microsoft-Windows-DxgKrnl 0x4000000040000000 0xff -o <etl> -ets`，覆盖 20～35 s；或杀一次 dwm 复现（257～260 s 已在窗口里）。要改系统设置才能采集的方式（例如打开 DxgKrnl 的完整 WPR profile）不在这里列。

## 位块与颜色填充 Present

系统在 CDD/GDI 路径上用 `DXGKARG_PRESENT.Flags.Blt`（`0x1`）或 `Flags.ColorFill`（`0x2`）发内核态呈现。它和 flip 类用同一个 DDI，但联合体、上下文和提交路径都不同。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 联合体是 `pAllocationInfo` | WDDM 1.2+ 的 Blt/ColorFill 路径 | 系统填 `DXGK_PRESENTALLOCATIONINFO[3]`：源在索引 1、目的在索引 2，每项 0x20 字节；字段是打开句柄、`AllocationVirtualAddress`、`PhysicalAddress`、`SegmentId`（WORD）、`PhysicalAdapterIndex` | 不能按 `pAllocationList` 解释；按句柄 magic 或其它可靠判据识别布局，再读段号与地址。`SegmentId` 在板上是 0，段号要从打开句柄对应的分配记录取 | `[SDK: d3dkmddi.h:163-164、:203-210、:243-250]`、开发板实测 |
| 索引固定 | 同上 | `DXGK_PRESENT_SOURCE_INDEX = 1`、`DXGK_PRESENT_DESTINATION_INDEX = 2`、`DXGK_PRESENT_MAX_INDEX = 2` | 只读 1、2 两项；这两项之外不保证有效 | `[SDK: d3dkmddi.h:163-165]` |
| 句柄是驱动的打开句柄 | 同上 | `hDeviceSpecificAllocation` 就是 `DxgkDdiOpenAllocation` 返回给系统的句柄 | 可用自己的打开句柄结构校验；不是本驱动的句柄要按参数错误处理 | `[SDK: d3dkmddi.h:205]`、开发板实测 |
| 物理地址是提示 | 目的项 | `PhysicalAddress` 提供目的分配在段内的物理地址；源项可以是 0。板上目的项也是 0 | 目的写入前可拿它和页表遍历结果比对；不一致不要写。0 按"没有"处理，不当作地址 0 写 | `[SDK: d3dkmddi.h:207-209]`、开发板实测 |
| 子矩形是目的绝对坐标 | `SubRectCnt != 0` | `pDstSubRects[i]` 是目的表面上的绝对矩形；源坐标按 `SrcRect + (子矩形 - DstRect)` 平移；不拉伸 | 逐个子矩形处理；自己核对子矩形落在 `DstRect` 内、源/目的都落在表面内；越界或数量超过自己的能力要返回失败，不能静默丢边 | `[SDK: d3dkmddi.h:258-263]` |
| 提交由系统做 | `DdiPresent` 返回成功后 | `DXGCONTEXT::SubmitPresentWithDmaBuffer` 调 `ADAPTER_RENDER::DdiPresent`；硬件队列经 `DdiPresentToHwQueue`，非硬件队列经 `VidSchFlushPendingCommand` 提交 | 驱动没有"提交这次 Present 的 DMA"的回调；`DXGKRNL_INTERFACE` 里只有 `SubmitCommand` / `SubmitCommandVirtual` 等 DDI。记录只能等系统的提交到达 `SubmitCommandVirtual` 时执行 | `[SDK: dispmprt.h:2056-2182]` |
| GDI 呈现用空上下文 | CDD 的 GDI 呈现 | 板上 `hContext` 是有效指针，日志标 `(null)`；这个上下文没有硬件队列，提交经 `VidSchFlushPendingCommand` 后进入 `SubmitCommandVirtual` 的空上下文分支 | 把拷贝/填充记录在 `pDmaBufferPrivateData`，在这个空上下文的提交里按序执行 | 开发板实测、`[推断]` |
| 只有两个标志位 | `DXGK_PRESENTFLAGS` | `Blt = 0x1`、`ColorFill = 0x2`；色键、`LinearToSrgb`、旋转、立体、MPO 等是其它位 | 只支持自己声明过的位；其余返回 `STATUS_NOT_SUPPORTED` | `[SDK: d3dkmddi.h:167-199]` |
| DMA 缓冲不能为空 | `DdiPresent` 返回成功 | 系统检查 `pDmaBuffer` 已前移、`DMABufferLength > 0`；不满足时记 triage 9448、9497，随后的空提交 `dma … size 0` | 至少写一条驱动自己能识别的命令，并前移 `pDmaBuffer`。写 16 字节后空提交是 `size 16`，不再记这两条 | 开发板实测 |

- 系统不给 `SegmentId = 1/2`。开发板实测：两次位块 Present 的源、目的 `SegmentId` 都是 0，目的的 `PhysicalAddress` 也是 0。同一份日志里本驱动的分配记录是 #1 目的段 2、#2 源段 1。因此，段号要从打开句柄对应的分配记录取，联合体里的 `SegmentId` 只用于对照日志。
- 旧文档把源 `SegmentId = 1`、目的 `SegmentId = 2`、目的 PA `0xdec20000` 写成板上事实；这些值是按 `pAllocationInfo` 解码后推出来的，板上不成立。`0xdec20000` 是翻页日志里源 0 的扫描地址（开发板实测）。
- `VidSchFlushPendingCommand` 之后具体进入哪条提交分支板上没有对应的日志点；从空上下文日志与 `RkgSubmitNull` 的调用看，最后一步是 `SubmitCommandVirtual` 的空上下文分支 `[推断]`。
- 位块 Present 被拒不经过拓扑失败标记。驱动接受 CDD 的整屏 Blt，因此 `STATUS_NOT_SUPPORTED` 不是常态。
- 开发板实测（驱动不往 DMA 缓冲写字节时）：三次位块 Present 都返回成功，驱动没往 DMA 缓冲写字节。随后的空提交是 `dma … size 0`，驱动输出 `no-op, retired in order`，私有数据里的记录（头 `'DBLT'`、大小 `0x150`）没有执行。第三次时 dxgkrnl 记了 triage 9448（`pPresentDdiArg->pDmaBuffer > pDmaBuffer`）与 9497（`DMABufferLength > 0`），进程是会话 1 的 csrss（CDD）。

## 垂直同步的上报

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 上报地址要是已生效的扫描地址 | 驱动上报 `DXGK_INTERRUPT_CRTC_VSYNC` | 系统把 `CrtcVsync.PhysicalAddress` 当作当前扫描地址 `[SDK: d3dkmddi.h 的 DXGK_CRTC_VSYNC]`。地址不对，翻转计时就排在错的地方 `[推断]` | 填中断里读回并确认过的地址，不是刚写进去待确认的地址。地址不可用时不上报这次中断 | `—` |
| 上报必须配 DPC | 从 ISR 或同步例程上报 | `DxgkCbNotifyInterrupt` 只能在 ISR 或同步例程里调，之后必须排 DPC | 用同步例程包住上报，再 `DxgkCbQueueDpc`；不要在 DPC 里上报 | `[SDK: d3dkmddi.h:1213-1220]` |
| 目标号必须等于翻页项的目标号 | cookie 里包含非 0 的目标号 | dxgmms2 的 `VidSchiIsExpectedVSyncCookie` 取 cookie 里的目标号，非 0 时必须等于 `VidPnTargetId`，不等就返回 0；这张翻页不完成，队列到时限后进 TDR。目标号由 `VidSchiProcessIsrVSync` 写进 cookie | `VidPnTargetId` 填本次扫描的目标；一条路径一帧上报一张。复制时同一源接两个目标，要按目标位图各上报一张 | `—` |
| 系统按上报次数数刷新 | 驱动上报类型 3、7、10、18 之一 | dxgmms2 的 `VidSchiProcessIsrVSync` 每收一张，给这个源的垂直同步计数加 1，并把 `KeQueryPerformanceCounter` 的值记作这次垂直同步的时刻。例外只有一个：`VidSchiControlVSync` 在系统停过这个源的垂直同步之后置一个补数标志，此后第一张按"与上一次记录的时刻之差 ÷ 源的帧长"补数。随后把这个计数拷进本次的完成记录；帧统计里的刷新次数来自它 `[推断]` | 帧开始中断开着时每一帧都要上报。少报的帧不会被补数，应用按刷新次数算出的显示间隔随之变大 | 开发板实测 |
| 硬件翻转队列下系统何时交下一笔 | 已声明硬件翻转队列，驱动上报类型 18 | dxgmms2 的 `VidSchiProcessDpcVSyncHwFlipQueue` 在垂直同步的 DPC 里先按日志下标处理完成（`VidSchiCommitFlipQueueLogUpdate`），再调 `VidSchiSubmitNextFlipRange` 交下一段翻页；第 3 版设扫描地址经 `DpSynchronizeExecution` 在设备中断级调进驱动（开发板实测 IRQL 11） | 系统按自己推算的节拍给目标时刻（`PreviousFlipStartVSyncTime + Interval × F − F/2`）。交来的时刻在它所跟的那次帧开始之后，这一笔最早只能在下一次帧开始显示，驱动无从提前 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:29、:307-311]` |

- 上面两行"系统按上报次数数刷新"与"硬件翻转队列下系统何时交下一笔"的系统行为来自 dxgmms2 的反汇编。开发板实测：`d3d11probe -hwfq` 间隔 2 的一段里队列回放 95 笔、全部按时显示，驱动只在中断目标编号到达的那一帧上报类型 18 时，应用的显示间隔核对只有 1/95 合格；同一段的逐笔行里，系统在目标所在的那次帧开始之后约 2400 个计数（约 0.1 ms）以 IRQL 11 交来下一笔。
- 地址不可用就不上报，是驱动的选择。理由是这样系统会按一个不存在的地址排翻转计时 `[推断]`。
- 一次垂直同步只上报一次。DPC 用交换取走待上报的位，重复的 DPC 不再上报。
- 没有显示源、或帧开始（场）位已关时也不上报。
- 复制时源 0 一帧要上报两张：Commit 把目标位图记成 `0x3`，DPC 用同一张 `ScanPa` 依次填目标 0、1；只有 `0->1` 时位图是 `0x2`，只上报目标 1。
- 恒上报目标 0 时，目标 1 的翻页项永远匹配不上 cookie。开发板实测（复制或仅目标 1）：`fence submitted` 与 `completed` 相等（GPU 节点没有卡），TDR 仍按翻页队列超时触发。

## 中断的开关

| 项 | 内容 |
|---|---|
| 条件 | 系统需要垂直同步时 |
| 系统的行为 | 调 `ControlInterrupt(CRTC_VSYNC, TRUE)`，用完再关。一次开机能见到很多对开关 |
| 对驱动的要求 | 开、关都能在 PASSIVE 做；一位写使能的写法见[垂直同步的 platform](../../display/scanout/vsync/platform.md) |
| 依据 | 开发板实测 |

- 板上看到的开关间隔：一段日志里 `enabled` 与 `disabled` 交替出现，间隔约 8～17 ms（开发板实测）。
- 关的时候硬件状态可能与镜像不同步，驱动仍写一次屏蔽值。
- 系统目前只开 `CRTC_VSYNC`（开发板实测）。
- `ControlInterrupt` 与 `GetScanLine` 的成组约束见 [vidpn-modes.md](vidpn-modes.md)。
- 挂上这个 DDI 的副作用（模式校验要求完整时序）见 [vidpn-modes.md](vidpn-modes.md)。启动时的渲染 DDI 要求见 [adapter-startup.md](adapter-startup.md)。

## 周期监控栅栏的值

用户态用 `D3DKMTCreateSynchronizationObject2` 建 `D3DDDI_PERIODIC_MONITORED_FENCE`，入参是 `hAdapter`、`VidPnTargetId` 与 `Time`，出参是栅栏值的只读 CPU 地址与 GPU 地址 `[参考: ext-src/ms-ddi-vrr-pdur/ns-d3dukmdt-_d3dddi_synchronizationobjectinfo2.md:128-160]`。驱动每到一次通知时刻上报一次 `DXGK_INTERRUPT_PERIODIC_MONITORED_FENCE_SIGNALED`（类型 14），只填 `VidPnTargetId` 与 `NotificationID` `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkargcb_notify_interrupt_data.md:353-363]`。两处文档都没有写栅栏值怎样变化。下表取自 dxgkrnl 与 dxgmms2 的反汇编。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 建栅栏时先把目标映射到源 | 建周期监控栅栏 | dxgkrnl 的 `CreatePeriodicMonitoredFenceNotificationInternal` 调 `ADAPTER_DISPLAY::MapVidPnTargetToVidPnSource`。映射不到（目标没有活动路径）时记 triage（`Invalid VidPnTargetId %d specified when creating a periodic monitored fence`），返回 `STATUS_INVALID_PARAMETER`，不调驱动 | 没有活动路径的目标收不到建入口，驱动不必为它报拒绝 | `—` |
| `Time` 不超过一帧 | 映射到源之后 | 同一函数用 `ADAPTER_DISPLAY::GetDisplayModeInfo` 取源模式的刷新率，算一帧时长（100 ns 单位，分母 × 10000000 ÷ 分子）。`Time` 大于它时记 triage，返回 `STATUS_INVALID_PARAMETER`，不调驱动 | 驱动的建入口收到的 `Time` 都不超过一帧 | `—` |
| 建栅栏走调度器 | 适配器不是只显示的适配器 | `DXGSYNCOBJECT::CreatePeriodicFrameNotification` 经调度器接口表调 dxgmms2 的 `VidSchCreatePeriodicFrameNotification`，后者再调驱动的 `DxgkDdiCreatePeriodicFrameNotification`。驱动返回失败时，dxgmms2 按错误码改用定时器（`VidSchPeriodicMonitoredFenceTimerCallback`）模拟通知 | — | `—` |
| 中断处理 | 驱动上报类型 14 | `DxgNotifyInterruptCB` 把中断交给 dxgmms2 的 `VidSchDdiNotifyInterruptWorker`。后者再调一次 `MapVidPnTargetToVidPnSource`，映射不到时丢弃并记 triage（`Dropping invalid VidPnTargetId …`）；`NotificationID` 不小于 8 时丢弃并记 triage（`Dropping invalid NotificationID …`）。通过检查的中断记成一项（源号、`NotificationID`），排给 DPC | 上报的 `VidPnTargetId` 要是当前有活动路径的目标；`NotificationID` 填建入口给的值 | `—` |
| 写入栅栏的值 | DPC 处理这一项 | dxgmms2 的 `VidSchiProcessPeriodicNotificationCookie` 调 `VidSchiCalculatePeriodicTargetFrameNumber`，计算这次通知所对的帧号，再经 `VidSchiSignalSyncObjectsFromCpu` 把栅栏置为这个值。帧号 = 该源最近一次垂直同步的计数 + k：以最近一次垂直同步的时刻为起点，当前时刻不晚于"半个帧长 − `Time`"时 k = 0，再晚一个帧长以内 k = 1，更晚 k = 2（式中的 `Time` 取自通知记录里建栅栏时填入的一项，按用途判为 `Time` `[推断]`）。垂直同步的计数与时刻由 `VidSchiRecordVSyncTiming` 在每次垂直同步时记下 | — | `—` |
| 栅栏值只增 | 计算的帧号与前一次写入的值比较 | 等于前一次的值时不写，记 triage（`New periodic monitored fence value has the same value as the last signaled value %d`）；小于前一次的值时不写，记 triage（`New periodic monitored fence value %d is less than the last signaled value %d`） | 一帧上报一次。同一帧上报两次，第二次不改变栅栏值 | `—` |

- 因此栅栏值是源的帧号，不从 0 开始，也不是"每次通知加 1"。一帧一次通知时，相邻两次通知的值相差 1；有帧没有通知时相差大于 1。
- 用户态要逐次等通知，应以"前一次读到的值 + 1"为等待值，而不是按 1、2、3…等：后一种等法在栅栏值已经是帧号时一次就全部满足。
- 建好之后、第一次通知之前栅栏的初值没有核：分配栅栏对象的代码不在上面几个函数里。等待按"读到的值 + 1"做时，初值是多少都不影响结果 `[推断]`。
- 开发板实测：按 1、2、3…等 120 次，120 次等待在约 0.3 ms 内全部返回，与上面一条一致。
- 帧号取自源的垂直同步计数，栅栏值因此跟随源，而不是跟随目标。复制时同一源的两个目标，栅栏值来自同一个计数 `[推断]`。
- 映像版本见 [README](README.md#映像版本)。

## 直接翻转与独立翻转的能力判定

用户态用 `D3DKMTQueryAdapterInfo` 查两项能力：类型 19（`KMTQAITYPE_DIRECTFLIP_SUPPORT`）与类型 28（`KMTQAITYPE_INDEPENDENTFLIP_SUPPORT`）。两者都只返回一个 `BOOL Supported` `[SDK: d3dkmthk.h:2037-2040、:2084-2087、:2376、:2391]`。头文件与微软文档没写系统按什么回，下表取自 dxgkrnl 与 dxgmms2 的反汇编。

| 规则 | 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|---|
| 类型 19 的取值 | 查询进入类型 19 分支 | dxgkrnl 的 `DxgkQueryAdapterInfoImpl` 按查询类型分派；类型 19 回系统存的 `SupportDirectFlip` 副本，非 0 回 1。有配对的显示适配器、且它的适配器标志字位 8（含义未查明）置位时返回 0 | 在 `DXGK_DRIVERCAPS` 里报告 `SupportDirectFlip`，并满足"VidMm 的内存门槛"一行 | `—` |
| 初始化时清掉 `SupportDirectFlip` | 驱动报告了 `SupportDirectFlip`，VidMm 判为不能直接翻转 | `DXGADAPTER::Initialize` 调 VidMm 接口表的 `VidMmUseDirectFlip`。返回 0 时把 `SupportDirectFlip` 与 `SupportMultiPlaneOverlay` 两个副本一起清 0。不记 triage，适配器仍然启动 | 驱动收不到这次清除的通知，要自己保证段条件 | `—` |
| VidMm 的内存门槛 | 物理适配器初始化时按 `QUERYSEGMENT` 的结果建段 | dxgmms2 的段初始化函数（无符号名，由 `VIDMM_PHYSICAL_ADAPTER::Initialize` 调用）累加有 `DirectFlip`（0x400）标志的段的 `Size`。合计不小于 `DirectFlipMemoryRequirement` 时，`VidMmUseDirectFlip` 返回 1。准虚拟化适配器（适配器标志字位 3）只要合计大于 0 | 有 `DirectFlip` 标志的段合计不小于 200 MiB（缺省门槛）。按报告给系统的段长计算，从段尾扣给硬件光标的部分不计入 | `[SDK: d3dkmddi.h:2576、:2724]` |
| 门槛的来源 | 系统读 VidMm 配置 | `VIDMM_GLOBAL::ReadConfiguration` 读 `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\MemoryManager` 的 `DirectFlipMemoryRequirement`（DWORD，单位 MB），缺省 200 | 驱动改不了这个值。它是全机设置 | `—` |
| `ForceDirectFlip` | 适配器配置里注册表值 `ForceDirectFlip` 非 0（读哪个键未核） | `DXGADAPTER::ReadConfig` 把 `SupportDirectFlip` 副本置 1。它在建 VidMm 段之前执行，之后仍按门槛清除 | 不能用它绕过门槛 | `—` |
| WDDM 1.2 完整适配器必须报告 | 适配器对象里的 WDDM 1.2 强制项标志置位（该标志由全局开关决定，含义未核 `[推断]`）、是完整 WDDM 适配器、WDDM 版本不低于 1.2 | 没报告 `SupportDirectFlip` 时记 triage 0x2057（`Driver reports WDDM version 1.2 but does not implement all mandatory WDDM 1.2 full adapter features.`），初始化失败。这项核对在 VidMm 清除之前 | 不能用"不报告 `SupportDirectFlip`"来避开门槛 | `—` |
| 类型 28 的取值 | 查询进入类型 28 分支 | `DxgkQueryAdapterInfoImpl` 对类型 28 返回系统存的 `FlipCaps` 副本的位 4，即 `FlipIndependent`。不看段、`SupportDirectFlip` 或显示状态 | 报告 `FlipCaps.FlipIndependent = 1` | `[SDK: d3dkmddi.h:1978]` |
| 系统改写 `FlipCaps` | WDDM 版本不低于 2.4，适配器标志字位 8 未置 | `DXGADAPTER::InitializeDriverWorkarounds` 在副本里补 `FlipImmediateMmIo`（位 3）。另对 AMD、NVIDIA、Intel 的厂商号改位 6。位 4 不动 | 本驱动报告 WDDM 2.6，系统侧的 `FlipCaps` 会多出 `FlipImmediateMmIo`。翻页路径要能接立即翻页的请求 `[推断]` | `—` |

- 两项查询的结果在适配器初始化后就固定。它们不随显示模式、拓扑、dwm 状态或调用进程变化：两个分支只读适配器对象里的副本。
- 系统把驱动返回的整个 `DXGK_DRIVERCAPS` 存进适配器对象（`DXGADAPTER::Initialize` 以它作输出缓冲调 `DdiQueryAdapterInfo`）。上表说的副本，就是这份结构里的 `FlipCaps` 与 `SupportDirectFlip` `[SDK: d3dkmddi.h:2319-2323、:2407-2441]`。
- 头文件对 `SupportDirectFlip` 与段标志 `DirectFlip` 都没有写大小要求。门槛只在 dxgmms2 里 `[SDK: d3dkmddi.h:2441、:2576]`。
- 映像版本见 [README](README.md#映像版本)；dxgmms2 与开发板 `System32` 的副本相同。系统更新后要重新核对。

本驱动在开发板上的取值：

| 项 | 值 | 依据 |
|---|---|---|
| 报告给系统的能力 | `GpuDisplay` = 1 且 `vop_mmu` 就绪时上报 `SupportDirectFlip`；`flip caps 0x00000002`（只有 `FlipOnVSyncMmIo`）。退役前的启用条件是第 2 段存在，已随扫描段退役 | 开发板实测 |
| 有 `DirectFlip` 的段 | 光圈段 1，固定 1 GiB。退役前的第 2 段 128 MB（硬件光标打开时再减 64 KiB）已随扫描段退役 | 开发板实测 |
| 结果 | 开发板实测真 GPU 适配器的类型 19 返回 1；没报告 `FlipIndependent`，类型 28 返回 0。退役前 128 MB 段低于 200 MB 门槛时类型 19 返回 0，该情况已不适用 | 开发板实测 |

## 开发板实测

板上实测见[垂直同步的 platform](../../display/scanout/vsync/platform.md)与[翻页的硬件与系统事实](../../display/scanout/flip/platform.md)（数值已在各模块文档）。

| 项目 | 值 | 依据 |
|---|---|---|
| 一次开机的开关 | `CRTC_VSYNC` 成对开关 | 开发板实测 |
| 一次加载的扫描地址写入 | 只有 2 次，都是模式切换（`ContextCount` = 0），`flip 2 / reject 0` | 开发板实测 |
| 同一个加载的源可见性 | 只有 `visibility: source 0 -> visible 0`，没有 `visible 1` | 开发板实测 |
| 28.5 s 的停用 | 28.520689 / 28.522443 两条 `visible 0`；23.177 / 23.321 是 `visible 1`，23.194 / 23.323 的两次位块 Present 被拒在前 | 开发板实测 |
| 30.988 s 的停用 | 按反汇编推为 `AddSourceViewToSession` 的 4123 出口；杀 dwm 后的复现里 ETW 没有记 4123，这个出口不能当板上事实，见[停用条件](#停用条件) | 开发板实测 |
| 位块 Present 的执行（驱动不写 DMA 缓冲时） | 三次都返回成功，`present calls 3 (flip 0, blt 3, …), reject 0`；空提交 `size 0`、输出 `no-op`；triage 9448、9497 | 开发板实测 |
| dwm 重启后的停用 | 杀 dwm 后 259.02 s 复现；ETW 窗口里没有 triage 4123、907、4154，也没有事件 666、923。同期每帧一条刷新率 triage 与一条非法 NTSTATUS | 开发板实测 |
| 位块执行与停用（DMA 缓冲写 16 字节、光标 DDI 返回成功时） | 三次位块都执行，空提交 `size 16`；ETW 里没有 9448、9497 和非法 NTSTATUS，刷新率 triage 仍有 1758 条。停用照旧：31.73 s、杀 dwm 后 205.05 s。Linkr 全黑 | 开发板实测 |
| 描述分配回 60/1 时 | 描述分配都返回 `refresh 60/1`；50 s ETW 里 494/666/923 都是 0 条；`flip 424 / reject 0`，Linkr 出登录画面和桌面 | 开发板实测 |
| 复制/仅目标 1 的翻页队列超时（恒上报目标 0 时，两次） | 1 条路径的 Commit 后目标 1 有 Present；每 3～6 s 一次 `0x117`（`Arg3=8`），第 6 次 `0x116`。`ResetFromTimeout` 时 `fence submitted 215 completed 215`，说明卡的是翻页队列不是 GPU 节点。两次转储栈都是 `VidSchiCheckHwProgress → VidSchiReportHwHang → TdrIsRecoveryRequired → TdrBugcheckOnTimeout` | 开发板实测 |
| dwm 退出与改拓扑（驱动没挂多平面叠加 DDI 时，两次） | 两次都蓝屏 `0xD1`，执行地址 0：系统先发一次关平面翻页，走 `ADAPTER_DISPLAY::DdiSetVidPnSourceAddressWithMultiPlaneOverlay`，而驱动没挂多平面叠加 DDI。入口一次是 `ReleaseVidPnSourceOwner` → `DisablePrimaryOnDevice`（dwm 退出），一次是 `SetTimingsFromVidPn`（启用设备后改拓扑）。条件与接口见[关平面翻页](#关平面翻页) | 开发板实测 |
| 销毁平面上的分配（驱动只挂接第 1 版时） | 蓝屏 `0x3B`，执行地址 0：`dwm.exe` 销毁一块分配，系统经 `DisableMPOPlanes` 调第 3 版，驱动只挂接了第 1 版。日志停在 `switch port 0 -> 0xe03db000` 之后 | 开发板实测 |
