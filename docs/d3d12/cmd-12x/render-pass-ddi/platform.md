# 渲染通道接口的平台规则

本文件写渲染通道接口只属于系统与硬件的外部规则：运行时的三个层级与对驱动填表的核对、层级 0 由运行时转换、应用侧对通道可用性的检查（层级 0 时 API 照样可用）、通道里允许与不允许的命令、挂起与恢复的配对、运行时的调用次序。本驱动自己的判定见 [design.md](design.md)。

原文取自本机的规格与 DDI 头文件：

- 规格：`ext-src\DirectX-Specs\d3d\RenderPasses.md`，引用写作 `[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:<行号>]`。
- 头文件：`%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.ARM64.10.0.26100.6584\c\Include\10.0.26100.0\um\d3d12umddi.h`，引用写作 `[SDK: um/d3d12umddi.h:<行号>]`；应用侧结构在 SDK 的 `um\d3d12.h`。

## 三个层级与运行时的核对

规格列出三档支持 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:711-721]：

> - `D3D12_RENDER_PASS_TIER_0` -- Driver has not implemented DDI Table, supported via SW emulation
> - `D3D12_RENDER_PASS_TIER_1` -- Render Passes implemented by UMD, RT/DB writes may be accelerated. UAV writes *not* efficiently supported within the Render Pass.
> - `D3D12_RENDER_PASS_TIER_2` -- Tier 1, plus that UAV writes (pursuant to the read-after-write prohibition) are likely to be efficiently supported

本驱动报层级 1：附件按应用给的加载、存储与解析执行，对 UAV 的写不做任何优化。`BeginRenderPass` 的 `ALLOW_UAV_WRITES` 位（0x1）只记进计划，不影响做法。

运行时对层级与表做两项核对：

> The runtime will validate that drivers which fill out the DDI table at least report back TIER_1, and at the same time will validate that drivers which do not fill out the DDI table do not claim anything other than TIER_0 support (the runtime will fail device creation in this case).

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:723-727]

因此本驱动的两处判定必须一致：填了表类型 20 而 1006 报 `RenderPassTier=0`，或报告层级 1 而没有填表，都会让运行时以 `0x887A0020` 终止建设备。两处取同一个判定函数（`d3d12_caps_render_pass_supported`），回退开关同时作用于两处。

层级 1 起要求 DDI 版本不低于 `D3D12DDI_SUPPORTED_0101`：

> Even if drivers report support for `TIER_1+`, if the device doesn't support DDI revision `D3D12DDI_SUPPORTED_0101` or greater, the runtime maps all uses of RenderPasses to non-renderpass DDIs (and report `TIER_0` at the API).

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:736]

这一版引入了 `PRESERVE_LOCAL_*` 三对取值。本驱动报 0110，满足这一条；`PRESERVE_LOCAL_*` 的三个开始访问与三个结束访问都在规则头里收下（取值 4～6）。

## 层级 0 由运行时转换

层级 0 时运行时把每一次 `BeginRenderPass` 换成 `OMSetRenderTargets` 加普通清除，驱动收不到通道：

> Indeed for drivers that don't support render passes, the runtime uses these rules to convert BeginRenderPass() into the equivalent OMSetRenderTargets() call.

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:624]

转换用的上光栅规则与本驱动规则头的规则相同（同一节第 607～622 行的 `R` 与 `NR` 表）。转换之后 `ENDING_ACCESS_RESOLVE` 变成一次 `ResolveSubresource` 或 `ResolveSubresourceRegion`，挂起与恢复不再有专门的含义。`RK_D3D12_RPASS=0` 时本驱动退回这一档，供开发板上与层级 1 对照（读回应当逐像素相同，见 [testing.md](testing.md)）。

## 应用侧的通道可用性

应用先要确认通道可用：`D3D12_FEATURE_D3D12_OPTIONS18` 的 `RenderPassesValid` 为真时规格里的 API 才全部可用 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:693-703]。这一位由运行时回答，与驱动的 `RenderPassTier` 是两件事：前者表示运行时的 API 层放行通道，后者只说明驱动把通道利用到了什么程度：

> Separately, applications can check the Tier of support described next to understand how much the driver/harddware takes advantage of the feature versus runtime emulation.

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:705-707]

因此层级 0 不等于不能调用。规格的设计目标就是应用只写一条路径，不利用通道的设备由运行时换算：

> The design allows the APIs to be called on drivers that don't take advantage of the feature. As long as the application is running on a sufficiently new runtime (which can be ensured via AgilitySDK), RenderPasses can be used on all devices. Apps can write one path. Devices that don't care will get runtime translation of the feature to non-render passes.

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:102-106]

探针的渲染通道各项只以 `RenderPassesValid` 非 0 为前提，层级只写进能力行：层级 0 时各项仍然运行，应用的调用不变，判的是运行时换算之后驱动的普通路径，见 [testing.md](testing.md)。

## 通道里允许与不允许的命令

规格列出通道里不允许出现的命令：四种清除、拷贝、`CopyTiles`、`DiscardResource`、`Dispatch*`、`OMSetRenderTargets`、`ResolveQueryData`、两种解析、`AtomicCopyBuffer*`、`BeginRenderPass`、`ClearState` 与 `SetProtectedResourceSession`；运行时见到即移除命令列表 [参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:212-250]。

屏障可以落在通道里，驱动可以把它们挪到通道开头：

> the UMD is free to assume that the application is not depending on any writes within a Render Pass, and thus it is free to automatically move any barriers encountered in a Render Pass to the beginning of the Render Pass, where they can be coalesced

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:264-268]

因此本驱动在通道遇到屏障、查询、立即写入一类命令时结束通道，并在下一次绘制前重开，见 [design.md](design.md) 的"显式通道与推断的关系"。

## 挂起与恢复的配对

> Applications can suspend/resume a sequence of render passes.  This means suspending at the end of the last render pass in one command list and resuming with the first render pass in another command list.

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:560-561]

按此，挂起的通道是命令列表里最后一个通道，恢复的通道是下一个命令列表里第一个通道，二者之间没有 GPU 工作。规格同时写明不必要的挂起与恢复不引起渲染问题：

> Unneeded suspend/resume will not cause any rendering issues, but might incur extra overhead during execution as the driver tries to stich together the passes.

[参考: ext-src/DirectX-Specs/d3d/RenderPasses.md:580-581]

本驱动按此只改加载方式与解析，不核对配对。

逻辑上的开始访问取第一个不带恢复位的通道，逻辑上的结束访问取最后一个不带挂起位的通道。因此两侧的解析清单只在最后那一次结束里出现。

## 运行时的调用次序

扩展特性表的调用次序在开发板上实测为：运行时填完表类型 27 立即调 `pfnGetSupportedExtendedFeatures`，再查特性 4 的版本、启用特性 4 版本 1、交表类型 10 的回调表（[扩展特性表的参考](../../loading/ddi-tables/reference.md)的"日志行"）。

限制：渲染通道的两次调用（先填表类型 20 还是先 `pfnEnableExtendedFeature` 特性 10 版本 2）在开发板上还没有实测记录。两种次序本驱动都接受：表类型 20 不论扩展特性 10 是否报出都填满，启用函数只写一行、不依赖表是否已填。开发板上从驱动日志确认次序：`pfnFillDDITable: filled render pass 0053 table` 与 `pfnEnableExtendedFeature: ... Feature=10 Version=2` 两行的先后。

## 表大小

表类型 20 要求精确相等：`D3D12DDI_RENDER_PASS_FUNCS_0053` 是两个函数指针，x64 与 arm64 上 16 字节、x86 上 8 字节 [SDK: um/d3d12umddi.h:18256-18258]。不相等的表写一行原因并回 `E_INVALIDARG`，见[填表与 DDI 表的参考](../../loading/ddi-tables/reference.md)。
