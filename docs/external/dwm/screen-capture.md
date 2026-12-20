# 截屏时系统怎样取得画面

- 文档号：`EXT-DWMC-CAPT`。

本文件写桌面复制（DDA，`IDXGIOutputDuplication`）、Windows.Graphics.Capture（WGC）与屏幕 DC 的 `BitBlt`（GDI）三种截法在系统里怎样取得画面，以及每一步要显示驱动做什么。三种截法的帧都由 dwm 渲染；驱动只在 dwm 交帧的那一步参与，参与方式是普通的位块呈现。应用处在整屏翻转（直接翻转、独立翻转或叠加平面）时同样如此。结论来自开发板上同版本映像的反汇编与公开符号、开发板日志，以及在装别的厂商驱动的电脑上的实测。

## 映像与依据的写法

| 映像 | 版本 | 来源 | 符号 |
|---|---|---|---|
| `dwmcore.dll`、`udwm.dll` | 见 [dwm](README.md#映像版本) | 开发板 `System32` | 微软公共符号 |
| `dxgi.dll`、`d3d11.dll` | 见[系统建 DXGI 解码交换链的条件](../d3d-runtime/decode-swapchain.md#映像与依据的写法) | 同上 | 同上 |
| `dxgkrnl.sys` | 见 [dxgkrnl](../dxgkrnl/README.md#映像版本) | 同上 | 同上 |
| `win32kbase.sys`、`win32kfull.sys` | 同上 | 同上 | 同上，只按符号名核对 |

- 本文件的结论按上表版本得出，换版本要重新核对。依据列写二进制与函数名。
- 函数名取自公共符号。标 [推断] 的结论由调用关系与字段含义推出，没有逐条指令核对。
- 结构与标志的名字取自 WDK 头文件 `shared/d3dkmthk.h`、`km/d3dkmddi.h`。

## 已判定

| 条件 | 系统的行为 | 对驱动的要求 | 依据 |
|---|---|---|---|
| 有桌面复制会话加入或退出 | dwm 按输出查有没有复制会话，有就建 DDA 渲染目标（`CDDARenderTarget`、`CDDASwapChain`），没有就撤掉；目标不变时把整个输出标脏，下一帧全屏重渲 | 没有。会话个数由 dxgkrnl 回答 | `dwmcore!CLegacyRenderTarget::HandleDDAArrivalOrDeparture` 调输出对象的一个虚函数，按结果 Create 或 reset DDA 目标，目标不变时调 `SetFullDirty`。`dxgi!CDXGIOutput::HasDDAClient` 经回调表查询类型 16（`KMTQAITYPE_OUTPUTDUPLCONTEXTSCOUNT`）（回调表这一项即 `D3DKMTQueryAdapterInfo` [推断]），返回 `OutputDuplicationCount > 0`；那个虚函数就是 `HasDDAClient` [推断]。dxgkrnl 在会话建成与撤销时通知 dwm：`OUTPUTDUPL_MGR::NotifyDWMOfDDAChange`，调用方 `CompleteInitialization` 与 `MoveContextToPendingDestroyList` |
| dwm 交一帧 DDA 画面 | dwm 渲染进 DDA 交换链，呈现时带 `D3DKMT_PRESENTFLAGS.PresentDDA`（位 23，`0x00800000`）。D3D 运行时见到这一位，不调 `D3DKMTPresent`，改调 `D3DKMTOutputDuplPresent` | 用户态驱动按普通的位块呈现把这一次 `Present` 交给运行时的 `pfnPresentCb`，标志由运行时填 | `d3d11!NDXGI::CDevice::PresentCB`（即给用户态驱动的 `pfnPresentCb`）判 `PresentDDA`；置位时填 `D3DKMT_OUTPUTDUPLPRESENT`，把位 24、25、28 分别映射为 `ProtectedContentBlankedOut`、`RemoteSession`、`PresentIndirect`，再调 `CallAndLogImpl<D3DKMTOutputDuplPresent>` |
| 内核收到输出复制的呈现 | dxgkrnl 把 dwm 交来的表面按脏区拷进复制会话的表面：在 dwm 的上下文上提交一次位块呈现 | `DxgkDdiPresent` 收到带 `Blt` 的请求（dwm 的上下文，源是 dwm 的 DDA 表面），照普通位块呈现完成拷贝；返回码就是这次拷贝的结果 | dxgkrnl `OutputDuplPresent` → `OutputDuplPresentInternal` → `OUTPUTDUPL_MGR::ProcessPresent` → `OUTPUTDUPL_CONTEXT::ProcessUpdateLowLevel` → `SubmitBltForRegions` → `DXGCONTEXT::Blt` → `SubmitPresent` → `ADAPTER_RENDER::DdiPresent`。`SubmitBltForRegions` 返回 `Blt` 的状态；DxgKrnl 的 ETW 打开时写 `EventOutputDuplicationBlit`，带状态值 |
| 普通呈现时有复制会话 | 普通呈现路径同样把这一帧交给复制会话 | 同上一行 | `ProcessPresent` 的调用方另有 `DXGCONTEXT::Present` 与 `OutputDuplPresentToHwQueue` |
| 准备独立翻转的令牌 | dxgkrnl 不带 DMA 缓冲调一次 `DxgkDdiPresent`：`Flags` 带 `RedirectedFlip`（`0x2000`），另可带 `0x100` `FlipStereo`、`0x200` `FlipStereoTemporaryMono`、`0x400` `FlipStereoPreferRight`、`0x1000` `FlipWithMultiPlaneOverlay`；dxgkrnl 填的 `pAllocationInfo` 是 `DXGK_PRESENTALLOCATIONINFO` 数组（分配句柄与 GPU 虚拟地址），`FlipInterval` 取自令牌；适配器声明不带上下文的呈现时 `hContext` 为空 | 返回成功。没有 DMA 缓冲，驱动不能也不需要拷贝。返回失败时系统走错误路径释放数组，令牌准备失败 [推断] | dxgkrnl `PrepareIndependentFlipToken`：先把 `Flags` 写成 `0x2000`，再按源的标志字置 `0x100`、`0x200`、`0x400`、`0x1000` 四位，与 `FlipInterval` 一起写入；`pAllocationInfo` 由 `AllocateElements<DXGK_PRESENTALLOCATIONINFO>` 分配并逐项填句柄与 GPU 虚拟地址，同时填 `NumSrcAllocations`；随后调 `DdiPresent`。适配器的一个字节标志非 0 时 `hContext` 为 0（这个标志是 `SupportContextlessPresent` [推断]）。位名取自 `shared/d3dkmddi.h` 的 `DXGK_PRESENTFLAGS` |
| dwm 为桌面复制与屏幕 DC 的读取渲染一帧 | dwm 把整棵可视树重画进一个离屏目标，不使用叠加平面的安排：应用处在直接翻转、独立翻转或叠加平面上时，它的交换链缓冲同样由 dwm 采样后画进这一帧。驱动不用回读正在扫描的缓冲 | dwm 的设备能打开并采样应用的交换链缓冲（跨进程共享资源的打开与着色器采样） | `dwmcore!CDDARenderTarget::Render` 与 `dwmcore!CaptureBitsResponse::RenderForCapture` 都先调 `CDrawingContext::BeginFrame`，再调 `CDrawingContext::DrawVisualTree`；`BeginFrame` 的最后一个参数是 `COverlayContext*`，两处都传空。`COverlayContext` 是 dwm 安排叠加平面与直接翻转的对象（`COverlayContext::ApplyConfiguration`，见[直接翻转](direct-flip.md)） |
| 屏幕 DC 的 `BitBlt`（GDI） | win32k 向 dwm 要一份桌面画面，dwm 现场渲染后交回；没有驱动的专门入口 | 同上一行 | 按符号名与调用关系：`win32kbase!NtDesktopCaptureBits`、`win32kbase!DirectComposition::CConnection::DesktopCaptureBits`，dwm 一侧 `dwmcore!CGlobalComposition::Partition_DesktopCaptureBits`、`CaptureBitsResponse::GetBits`（调 `RenderForCapture`）；`dwmcore.dll` 里有渲染目标的名字串 `DWM Scratch Rendertarget (capturebits)`。win32k 一段没有逐条指令核对 [推断] |
| 整屏翻转的应用被截屏 | 截屏期间系统把应用由叠加（直接扫描）退回合成，截屏结束后恢复；三种截法都截到应用的画面 | 没有专门的要求：退回合成后走窗口合成的路线 | 电脑实测（NVIDIA GeForce RTX 4070 SUPER，Windows 11 26100）：`d3d11probe -dflip` 不截屏时一段约 67 帧全是 `overlay`（`IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode`）；同一段里用 `capprobe` 截 1 秒，`dda`、`wgc`、`gdi` 三次分别是 `composed=28 overlay=38`、`composed=25 overlay=42`、`composed=26 overlay=41`，截到的 12、11、13 帧全判 `app`。退回合成这一步在 `dwmcore.dll` 里由哪个函数决定没有定位 |
| 应用独占显示源时有复制会话（`D3DKMTPresent` 带 `Flip`、源是主表面，或带 `Blt`、目的是主表面） | dxgkrnl 在应用的这次呈现里把画面交给复制会话：调 `OUTPUTDUPL_MGR::ProcessPresent`，标志取 `FullScreenPresent`，再经"内核收到输出复制的呈现"一行的路线提交位块拷贝，这一次用的是应用的上下文 | 用户态驱动把带目的资源的呈现原样交给 `pfnPresentCb`（`hDstAllocation` 取目的资源的分配），系统才看得到这次呈现；`DxgkDdiPresent` 在应用的上下文上收到带 `Blt` 的请求时完成拷贝 | `dxgkrnl!DXGCONTEXT::Present` 有三个分配引用：源、目的与"交给复制会话的那一份"。`Flip` 分支在源分配的标志字带主表面一类的位时（[推断]）把源分配记进第三个引用；带目的分配的分支把目的分配记进去（进这一支的条件是目的为主表面 [推断]，没有逐条核对）。出口处第三个引用非空、适配器有复制管理对象、呈现标志位 28 没有置位时，以标志 4 调 `ProcessPresent`；4 即 `D3DKMT_OUTPUTDUPLPRESENTFLAGS.FullScreenPresent`（`shared/d3dkmthk.h`，第三个位）。微软的示例驱动在 `Present` 里无条件调 `pfnPresentCb`，目的资源非空时填它的分配 [参考: ext-src/graphics-driver-samples/render-only-sample/rosumd/RosUmdDevice.cpp:690-743] |
| WGC 取帧 | 截屏进程打开 dwm 建的一份共享表面读回；dwm 把画面渲染进这份表面 [推断] | 用户态驱动能打开 dwm 建的共享表面 | 开发板实测：截屏进程的用户态日志 `OpenResource #1: opened 1920x1080 pitch 7680 hAllocation=0x40000a40 ... cpu_invisible=0`、`#2 ... 0x40000ac0`。WGC 在 dwm 里的渲染函数没有逐个定位，"dwm 渲染进这份表面"一句是推断 |

### 开发板实测

- 窗口合成（`-mpo` 场景）时桌面复制正常：dwm 的上下文登记位块呈现模板后，内核日志每帧一行 `ddi: Present #<n> (blt/fill gpu copy) ... flags 0x1 src 0,0-1920,1080 dst 0,0-1920,1080 ... STATUS_SUCCESS`；该上下文 12 秒内有 94 次带 `Blt`（`0x2`）的提交。上表"内核收到输出复制的呈现"一行的路线在本驱动上已经走通。
- 整屏翻转（`-dflip` 场景）的一次截屏记录里，dwm 的上下文只有 1 次 `0x2`、1 次 `0x82` 的提交，其余 242 次是 `0x0`，截到 1 帧。这一帧不是场景运行期间截的：内核日志里场景进程 7448.998 秒建设备、7455.905 秒销毁设备，截屏进程 7456.364 秒才建设备，DDA 的位块提交在 7456.62 秒。那一次截到的是场景退出之后的桌面，桌面静止时桌面复制只出一帧。场景运行期间的截屏在开发板上没有取到过。
- 同一段内核日志里的翻页都是 `context 0 (unknown) flags 0x100c`（多平面叠加翻页），限频只每 256 次记一行，看不出有没有 `RedirectedFlip`。
- `-dflip` 的交换链缓冲是 AFBC：场景进程 `CreateSharedResource #1: AFBC primary 1920x1080 dxgi fmt 87 modifier 0x800000000000051 ... hAllocation=0x40000a00`，另有 `#2 ... hAllocation=0x40000a80`、`#3 ... hAllocation=0x40000b00`。dwm 自己的交换链缓冲是线性（`afbc displayable: off ...`）。
- `-mpo` 场景的交换链缓冲同样是 AFBC：场景进程 `CreateSharedResource #1: AFBC primary 960x540 dxgi fmt 87 modifier 0x800000000000051 pitch 3840 header 32640 body 32640 size 2121600 hAllocation=0x400009c0`，另有 `#2 ... 0x40000a40`、`#3 ... 0x40000ac0`；这个场景三种截法都截到应用画面。
- 场景退出之后才截的那几次 `dflip` 截屏，帧全部判为 `stale`（`black=0 other=0`），例如 `CAPCHECK scene=dflip method=gdi arch=arm64 frames=9 app=0 black=0 stale=9 other=0`：截到的是场景退出之后的桌面。

## 整屏翻转的应用在开发板上的截屏

- 开发板上没有在整屏翻转的应用运行期间截过屏：已有的 `dflip`、`fsfront` 两个场景的截屏记录都落在场景程序退出之后，截到的是桌面，原因在测试脚本的等待方式，见[截屏与录屏的排障](../../d3d-umd/present/screen-capture/troubleshooting.md)第一行。这些记录不能说明驱动在整屏翻转时截不到，也不能说明截得到。
- 按"已判定"各行，系统对驱动的要求在窗口合成与整屏翻转两种状态下相同：dwm 采样应用的交换链缓冲，把一帧画进离屏目标，再按普通位块呈现交出。窗口合成时这条路线在开发板上已经走通；整屏翻转多出的一步是系统在截屏开始时把应用由直接扫描退回合成、结束时恢复，这一步在开发板上没有验证。
- 场景运行期间仍截不到时，能区分原因的事实：
  - 截屏期间 `dflip seg<N> mode` 的计数。电脑实测是 `composed` 与 `overlay` 都有；全是 `overlay` 说明系统没有退回合成，全是 `composed` 说明场景没有进入直接扫描。
  - dwm 的完整档用户态日志里，截屏窗口内有没有打开并采样场景缓冲的行（尺寸 1920x1080、pitch 7680 的 `OpenResource`，`modifier=0x800000000000051` 的 `QueryScanoutCaps`，随后的 `CreateShaderResourceView*` 与绘制入口行）。有这些行而截到的帧不是场景，问题在 dwm 采样这份缓冲的结果；没有这些行，问题在退回合成这一步。
  - 场景的 `hAllocation` 是场景进程的分配句柄，dwm 打开同一份资源时得到自己的句柄，两边的值不能直接对照（见[共享资源 › 资源对象里的共享字段](../../d3d-umd/resources/shared-resources/reference.md#资源对象里的共享字段)），对照按尺寸、pitch、modifier 与时刻。
  - 对照运行：场景进程设 `RK_UMD_AFBC_PRIMARY=0` 再截一次，交换链缓冲按线性建；两次运行截屏期间的合成方式相同时，关闭后截到场景说明问题在 AFBC 缓冲的采样。

## 本机参考查不到

- 截屏开始时把整屏翻转的应用退回合成，这一步由 `dwmcore.dll` 的哪个函数、按什么条件决定：没有定位，只有电脑实测的结果。dwm 另有独立翻转期间仍要通知的开关（`CGlobalCompositionSurfaceInfo::CBindInfo::SetIndependentFlipNotify`，调 `NtSetCompositionSurfaceIndependentFlipInfo`），它与截屏的关系没有查。
- WGC 在 dwm 里的渲染函数（`CCaptureRenderTarget` 一组）是否与上两种截法一样不使用叠加平面的安排：没有逐个核对，电脑实测 WGC 同样截到整屏翻转的应用。
- GDI 一路 win32k 一段只核对了符号名：`gdi32full.dll` 不在本机映像里，屏幕 DC 的 `BitBlt` 怎样走到 `NtDesktopCaptureBits` 没有核对。
- `PrepareIndependentFlipToken` 的调用条件里一个适配器标志位的含义，以及源标志字所在的结构。
