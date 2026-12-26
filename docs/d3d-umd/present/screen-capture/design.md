# 截屏与录屏的设计

本文件写截屏与录屏在本驱动上经过的入口与现行做法。系统一侧的规则（哪个组件渲染截屏画面、经哪条调用链进到驱动）见 [dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md)。

## 入口与现行做法

| 入口 | 系统交来什么 | 规则要求 | 本驱动的做法 |
|---|---|---|---|
| 用户态驱动的 `Present`，dwm 的 DDA 交换链 | dwm 渲染好的一帧，按位块呈现交给运行时；运行时见到 `PresentDDA` 改调 `D3DKMTOutputDuplPresent` | 照普通位块呈现交给 `pfnPresentCb`，标志由运行时填 | 与其它位块呈现相同，不按调用方区分 |
| `DxgkDdiPresent`，dwm 的上下文，`Flags` 带 `Blt` | dxgkrnl 的 `SubmitBltForRegions` 按脏区提交的拷贝：源是 dwm 的 DDA 表面，目的是复制会话的表面 | 完成拷贝，返回拷贝的结果 | 上下文登记过位块呈现模板时做 GPU 拷贝；空上下文走显示的位块路径；普通上下文没有登记时返回 `STATUS_NOT_SUPPORTED` 并写一行原因 |
| `DxgkDdiPresent`，不带上下文，`Flags` 带 `RedirectedFlip`（`0x2000`），另可带 `0x100`、`0x200`、`0x400` 三个立体声位与 `0x1000` `FlipWithMultiPlaneOverlay` | 准备独立翻转令牌时的通知：分配信息数组，没有 DMA 缓冲。可带的位见 [dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md#已判定) "准备独立翻转的令牌"一行，依据 `dxgkrnl!PrepareIndependentFlipToken` 的反汇编 | 返回成功 | 带 `RedirectedFlip` 的任何组合都与 `Flip`、`FlipWithNoWait`、`FlipWithMultiPlaneOverlay` 同归翻页类：返回成功，不写 DMA |
| WGC 的共享表面 | 截屏进程打开 dwm 建的共享表面读回 | 用户态驱动能打开共享表面 | 走跨进程共享资源的打开路径 |
| GDI 读屏幕 DC | win32k 向 dwm 要一份画面，dwm 现场渲染 | 没有专门的入口 | 不涉及 |
| dwm 采样应用的交换链缓冲（窗口合成时每帧如此；整屏翻转的应用被截屏时，系统先把它退回合成） | dwm 的设备打开应用的共享缓冲，建着色器资源视图后绘制 | 跨进程共享资源能打开、能采样，AFBC 缓冲按同一修饰符解码 | 走跨进程共享资源的打开路径；窗口合成时三种截法在开发板上都截到 AFBC 缓冲的画面 |
| 用户态驱动的 `Present`，`hDstResource` 不为 0（应用独占显示源时拷到主表面的呈现） | 运行时指定了目的资源的位块呈现 | 交给 `pfnPresentCb`，`hDstAllocation` 取目的资源的分配；系统在这次呈现里把画面交给复制会话 | 不符：由用户态驱动自己用 GPU 拷到目的资源，不调 `pfnPresentCb`，见下文"与系统要求不符之处" |
| `DxgkDdiPresent`，应用的上下文，`Flags` 带 `Blt`（应用独占显示源时系统为复制会话提交的拷贝） | 源是应用的主表面，目的是复制会话的表面 | 完成拷贝 | 不符：应用的上下文没有登记位块呈现模板时返回 `STATUS_NOT_SUPPORTED`，见下文 |

- 不设"截屏模式"之类的私有开关，也不按进程名分路：系统按标准接口交来的请求照规则完成。

## 与系统要求不符之处

对照 [dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md#已判定) 的各行，本驱动有三处与规则不符。三处都不在开发板实测走到的路线上：开发板上无边框全屏的 flip 模型交换链（`-dflip`）与独占全屏的 BitBlt 模型交换链（`-fsfront`）的呈现都是 `Flags=0x21`、`hDstResource` 为 0，走交给 dwm 合成的路线（用户态日志 `Present #<n>: ... hDst=0000000000000000 ... path=compose_present_cb`）。

| 入口 | 规则 | 本驱动 | 后果 |
|---|---|---|---|
| 用户态驱动 `Present`，`hDstResource` 不为 0（`DxgiFns.cpp` 的 `PresentSurface`，路线 `DST_COPY`，选路在 `UmdPolicy.h` 的 `DecidePresentRoute`） | 调 `pfnPresentCb`，目的分配填 `hDstAllocation` | 用 `CopySubresourceForPresent` 拷到目的资源后冲刷，不调 `pfnPresentCb` | 系统看不到这次呈现：应用独占显示源时，桌面复制得不到这一帧 |
| `DxgkDdiPresent`，普通上下文，`Flags` 带 `Blt`（`driver/ddi_disp.c` 的 `RkgDxgkPresentStub`） | 完成拷贝 | 上下文经登记码登记过拷贝模板时由 GPU 拷贝；没有登记时返回 `STATUS_NOT_SUPPORTED`，写 `blt/fill on a non-null context without a present blt registration` 与 `ddi: app-context blt` 两行 | 系统在应用的上下文上为复制会话提交的拷贝完不成 |
| 用户态驱动 `Present`，BitBlt 模型后备缓冲不满足 GPU 交帧条件（路线 `GDI_READBACK`） | 调 `pfnPresentCb` | 读回后备缓冲，用 GDI 画到窗口 | 画面经 GDI 进了窗口，dwm 合成与截屏都看得到；系统没有这次呈现的记录 |

## 录屏的三种组合

`capprobe -method rec` 用 Windows.Graphics.Capture 取帧，交给 Media Foundation 的 Sink Writer 编成 H.264 写进 MP4，再用 Source Reader 读回解码后的帧核对首末两帧。三种组合覆盖不同的入口：

| 组合 | 取帧 | 编码器拿到的输入 | 覆盖的范围 |
|---|---|---|---|
| `sw-cpu` | WGC，`B8G8R8A8UIntNormalized` 帧池 | 系统内存的 NV12（CPU 按 BT.709 限幅转换） | 取帧、Sink Writer、Source Reader。基线，证明取帧与写文件本身可用 |
| `sw-gpu` | 同一 WGC 会话，帧纹理拷进探针自己的纹理池 | 帧包成 DXGI 表面缓冲、RGB32，D3D11 设备管理器，由 Sink Writer 插入视频处理器换色 | 上面三项加 DXGI 表面输入：视频处理器经本驱动的 `ResourceCopyRegion`、`ResourceMap` 读回，在 CPU 上换色（软件编码器不收 GPU 表面；开发板 `30.0.1207.2222` 实测 `VideoVpBlt` 0 次） |
| `hw` | 同一 WGC 会话 | 系统内存的 NV12，D3D12 设备管理器，允许硬件变换 | 上面各项加本项目的 `Microsoft AVC DX12 Encoder HMFT`（`VID-ENC-HMFT`） |

- 取帧走 WGC 的共享表面，与 `dda` 的桌面复制不同：它看不到 dwm 合成之后的环节，因此录屏判据只能证明画面从合成表面进了编码器，不能证明扫描输出的格式。
- `sw-cpu` 先失败时归本模块的取帧或写文件；`sw-cpu` 通过、`sw-gpu` 失败时，差别在 DXGI 表面输入与视频处理器的读回（本驱动 D3D11 的拷贝与映射）；`CAPUMD` 的 `vpblt` 大于 0 时视频处理才经 `VID-D11V-VP`。
- `sw-gpu` 不开硬件变换开关，选中硬件编码器即判 `FAIL`，结果不随开发板的视频编码开关变化。`capture-check.ps1` 的 `CAPUMD … vpblt=<次数>` 记用户态驱动详细日志里 `VideoVpBlt` 入口的次数：配软件编码器时为 0，后接本项目 HMFT（硬件编码配 D3D11 设备管理器）时才大于 0，只记录。
- `hw` 在缺省开关下选不到本项目的 MFT（D3D12 视频编码缺省关），程序报 `SKIP reason=no hardware H.264 encoder`；`VideoEnable`、`VideoEnc`、`VideoEncodeH264` 打开（`HwSch` 是否打开不影响编码单元上电）之后才应选到 `Microsoft AVC DX12 Encoder HMFT`，选到别的编码器时判 `FAIL`。
- 程序不建窗口、不绘制。录 10 秒、每 16 毫秒取一帧；读回样本数等于写入帧数且不少于 `-minframes`（缺省 10）。首末帧与写出时的同一帧对照：方块外接框中心的 x、y 各不超过 2 像素（按半像素判；压缩把方块一侧边缘压糊时外接框少掉几列，比中心不受左上角挪动影响），方块中心与两处底色的 8x8 中位数每通道不超过 8（容差出处见 `mesa/tests/capprobe/cap_rec.h` 的文件头）。

## 呈现入参的首见表

用途：排查截屏时，要从日志里读出系统交来了哪几种 `DxgkDdiPresent`。`DxgkDdiPresent` 现有的逐次日志与其它种类共用一个限频计数：前 16 次逐条，之后每 256 次一条，少见的组合（不带上下文的 `RedirectedFlip`、输出复制的位块拷贝）会被淹没。

- 分组的键：上下文种类与 `DXGK_PRESENTFLAGS` 原值。种类有四个：`no context`（`hContext` 为空，不带上下文的呈现）、`null context`（空上下文）、`app context`（普通上下文）、`unknown handle`（句柄不能识别）。
- 表有 16 组。每组第一次写一行 `I ddi: Present combo #<组> first seen: <种类> ...`，写出标志、`FlipInterval`、DMA 与私有数据长度、源与目的分配个数、源与目的矩形、子矩形个数、填充色；之后只计数，每满 4096 次写一行 `seen <n> times`。
- 不带上下文、带 `RedirectedFlip`、不带 `FlipWithMultiPlaneOverlay` 时（可另带立体声位），`pAllocationInfo` 是 `DXGK_PRESENTALLOCATIONINFO` 数组，同一行另写第一项的分配句柄、GPU 虚拟地址与段号。带 `FlipWithMultiPlaneOverlay`（`0x1000`）时，按 WDK 头文件这个联合可能是 `DXGK_PRESENTMULTIPLANEOVERLAYINFO`，不读；其它组合的这个联合同样按别的类型解释，不读。
- 表满时写一次 `W ddi: Present combo table full ...`，之后新组合不再记录。
- `DXGKARG_PRESENT` 没有显示源号字段，行里不写显示源。
- 只加日志：不改返回码与分路。占槽用 `InterlockedCompareExchange64`，不加锁。

## AFBC 交换链缓冲在整屏翻转场景里进直接扫描

第二个口的第一层叠加窗口是 CLUSTER0，内核对“应用的 AFBC 缓冲能不能直接扫描”的回答因此是可以：`qai: afbc overlay scanout 1: port 0 first overlay CLUSTER3, port 1 first overlay CLUSTER0`，适配器私有信息里的 `hw.flags` 由开发板实测的 `0x25f` 变成 `0x3f`（带 `AFBC_OVL_SCANOUT`）。`-dflip` 的交换链缓冲与 `-mpo` 的 960×540 叠加交换链缓冲按 AFBC 建：层 1 是 CLUSTER0，层 2 是 ESMART0（线性 YUV 才进 Esmart）。

- CLUSTER0 那一格由图层池给出：目标 2 不在已提交拓扑时 CLUSTER0 归第二个口，作它槽 0 的 Cluster 叠加窗口（`OVL_LAYER_SEL` `0x74563102`、`OVL_PORT_SEL` `0xA5A57738`），见[图层池 › 槽位表：按 CLUSTER0 的归属分两组](../../../display/mpo/layer-pool/design.md#槽位表：按%20CLUSTER0%20的归属分两组)。
- 用户态按内核的回答把应用的可显示缓冲与 dwm 的交换链缓冲都按 AFBC 建（[AFBC 主表面 › 按资源种类分两位](../afbc-primary/README.md#按资源种类分两位)）。资源种类与分配私有标志的分类不变：不共享、带非间接主表面描述的才是主表面类（dwm 主表面），其余可显示资源按叠加窗口一件判；两类如今都按 AFBC 建，分类只决定这个缓冲按哪个窗口判。
- 内核一侧：布局 1（AFBC）的层 1 要 Cluster 窗口，分派给出 CLUSTER0（`RkgDispCalcMpoAssign`），核对放行，内核日志没有 `an afbc plane needs a cluster window`；`-dflip` 第 2、3 段与 `-mpo` 的呈现方式里有 `overlay`。
- 开发板上的判据是切片 `D3D-PRES-CAPT:dflip-overlay`（[testing.md](testing.md)“开发板判据”）：探针进程的用户态日志有 `OpenAdapter: afbc scanout read: … hw flags 0x3f`，没有 `afbc displayable: off`，有 `CreateSharedResource #n: AFBC primary` 行；两步期间的内核日志没有层 1、2 上布局 1 的 `kind displayable allocation` 拒绝取证行。
- 目标 2 进入已提交拓扑之后 CLUSTER0 还给 VP0，第二个口的第一层叠加窗口回到 ESMART0，回答改为不能扫描（`qai: afbc overlay scanout 0: port 1 overlay window ESMART0 (2) is not a cluster window …`），应用缓冲按线性建，叠加核对以 `an afbc plane needs a cluster window` 拒绝它、由 dwm 合成。这一步的判据在[图层池的测试](../../../display/mpo/layer-pool/testing.md)第 5 步，不在本模块的切片里。

### 改之前的做法与读数

上一版按线性建：内核的回答是不能扫描（第二个口的第一层叠加窗口是 ESMART0，开发板实测 `hw.flags` `0x25f`），应用的翻页模型交换链缓冲建成线性、叠加核对放行。当时的读数保留作历史：

- 规则原先没有落到翻页模型交换链上：`-dflip` 的全屏交换链与 `-mpo` 的 960×540 叠加交换链都是 `FLIP_DISCARD`，建资源请求带主表面描述（开发板实测 `MiscFlags` 0x20002、`BindFlags` 0xa8、描述 `Flags` 0x1），用户态只按“有没有主表面描述”挑判定，把它们当成 dwm 主表面，按桌面窗口一件判成 AFBC。开发板实测：内核已经回答线性（`qai: afbc overlay scanout 0: port 1 overlay window ESMART0 (2) is not a cluster window; user mode creates application displayable buffers linear`），`-mpo` 的叠加交换链缓冲仍是 AFBC（分配长度 0x205f80，是 960×540 的 AFBC 总长，线性只要 0x1fa400），叠加核对以 `an afbc plane needs a cluster window` 拒绝层 1，取证行写 `pid <探针>, kind displayable allocation`。
- 分类当时改成：不共享、带非间接主表面描述的才是主表面类（dwm 主表面），其余可显示资源都按叠加窗口一件判；应用的翻页模型交换链缓冲共享，归可显示资源，按线性建。
- 当时的判据同样是切片 `D3D-PRES-CAPT:dflip-overlay`：探针进程的用户态日志有 `afbc displayable: off (… port 1 overlay window ESMART0 …)`，内核日志没有 AFBC 可显示分配被拒，`-dflip` 第 2、3 段与 `-mpo` 的呈现方式里有 `overlay`。
- 开发板实测（只接第二个口一台显示器，桌面窗口 CLUSTER1；同一包先后各运行一次）：
  - dwm 两次都把这个缓冲当成候选：事件 289 `DISPLAYSURFACE_SWAPCHAINCANDIDATE IsDirectFlipCompatible=1 IsAdvancedDirectFlipCompatible=1 IsOverlayCompatible=1`。用户态驱动没有拒绝。
  - dwm 随后调 `DxgkDdiCheckMultiPlaneOverlaySupport3`，请求是单平面、层 1、源与目标都是 0,0,1920,1080、`Blend=Opaque`：把应用的缓冲放到叠加层上，而不是层 0。
  - AFBC 那一次：`CheckMultiPlaneOverlayFail` 4 次、`CheckMultiPlaneOverlaySuccess` 1 次（成功的那次只有层 0）；内核日志 `W disp.mpo: check source 0 rejected (Mpo 1): plane 0 layer 1 window ESMART0, field window for the layer, value 2 (0x00000002); ... alloc 1920x1080 layout 1`。之后没有 `IndependentFlip`、没有 `Pinning_*`，三段 `dflip seg<N> mode composed=56/64/64 overlay=0`。
  - 线性那一次：同样的请求放行（`check source 0 pass 3 ... plane 0 layer 1 format 21 window ESMART0`），`IndependentFlip` 159 次、`Pinning_Stop hr=0x0`，`dflip seg1 mode composed=39 overlay=17`、第 2、3 段 `overlay=64`。
- 当时的拒绝依据：第二个口以 CLUSTER1 作桌面时，图层池里只有一个叠加窗口 ESMART0；AFBC 解码器只在 Cluster 窗口里，Esmart 窗口扫不了 AFBC（[能力与配置核对 › 平台事实](../../../display/mpo/caps-check/platform.md)、[图层池 › 槽位表：按 CLUSTER0 的归属分两组](../../../display/mpo/layer-pool/design.md#槽位表：按%20CLUSTER0%20的归属分两组)）。分派按规则拒绝，原因 `an afbc plane needs a cluster window`。
- 别的桌面布局下同一请求放行：第一个口 CLUSTER2 桌面时层 1 分到 CLUSTER3，第二个口缺省 ESMART0 桌面时层 1 分到 CLUSTER1，两者都能扫 AFBC（`test\hosttest_mpo.c` 的 `M32 assign`）。
- 两台显示器复制时，两种缓冲三段都是 `composed`，dwm 只发层 0 的核对请求，不尝试把应用缓冲放上叠加层；另外截屏期间系统也把应用退回合成（[dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md)）。这种条件下的读数不能用来比较 AFBC 与线性。
- 拒绝行的行尾原因串现场拼出（带层号与窗口名），保存在核对结果的定长缓冲里，写法见[能力与配置核对的设计](../../../display/mpo/caps-check/design.md)第 12 条。

## 独占全屏场景里的过渡帧

`-fsfront` 交第一帧之后会退出全屏、换一条 `FLIP_DISCARD` 交换链再进全屏，最后退出。这些过渡不是稳定的全屏画面：

- 桌面复制：按文档，模式切换、全屏应用的切换会让复制接口失效，`AcquireNextFrame` 返回 `DXGI_ERROR_ACCESS_LOST`，调用方要重建复制接口 [参考: ext-src/ms-sdk-api-capture-dswap/nf-dxgi1_2-idxgioutputduplication-acquirenextframe.md:77-80、ext-src/ms-sdk-api-capture-dswap/nn-dxgi1_2-idxgioutputduplication.md:83-92]。开发板上 `dda` 三次：一次 0 帧；一次 2 帧后 `capprobe dda AcquireNextFrame hr=0x887a0001`（`DXGI_ERROR_INVALID_CALL`，文档只把它写给"上一帧没有释放"，`capprobe` 每帧都释放，原因未查明）；一次 1 帧后场景退出。三次都没有截在稳定的全屏画面上。
- 桌面复制失效之后的重建，`capprobe` 照微软桌面复制样例做 [参考: ext-src/ms-samples-dda-main/dda-DesktopDuplication.cpp:34-40、ext-src/ms-samples-dda-main/dda-DesktopDuplication.cpp:98-102]：样例把 `DuplicateOutput` 返回的 `E_ACCESSDENIED`、`DXGI_ERROR_UNSUPPORTED` 与 `DXGI_ERROR_SESSION_DISCONNECTED` 列为"系统切换中的预期错误"，遇到时等 250 ms 再试，每次重建整条 DXGI 链。`capprobe` 保留设备，每次用新的 DXGI 工厂按适配器 LUID 与原输出的设备名重新找输出，再建复制；预期错误最多重试 20 次，一次运行最多重建 8 次。`-track` 重建之后重新取输出的桌面坐标与窗口客户区，客户区大小变了或不再整个落在输出里时停止判读。每次尝试写一行 `capprobe dda recreate after ACCESS_LOST try <n>/20 hr=0x<值>`。开发板实测：Pixio 换 4K 并打开 HDR 之后，`-track` 建出复制随即收到 `ACCESS_LOST`，只试一次就重建时 `DuplicateOutput1` 回 `0x80070005`（`E_ACCESSDENIED`），一帧也没有取到。
- 屏幕 DC 的 `BitBlt`：帧由 dwm 现场渲染（见上文入口表），驱动不读主表面。开发板实测三次 `gdi` 各 8 帧，全黑的帧分别有 1、2、1 帧（截屏开始后约 1.03 秒；约 0.27 与 0.65 秒；约 0.21 秒），其余帧整屏是底色（`bg=100.0`）。这一秒里程序做的是读回、退出全屏、换 `FLIP_DISCARD` 交换链进全屏再退出，全黑的帧落在这些过渡上 [推断]：时刻每次不同，与固定的某一步对不上号，只能说明不在稳定的全屏画面里。场景这次的呈现是 `Flags=0x21`、`hDstResource` 为 0 的合成路线（见上文"与系统要求不符之处"），没有经驱动拷到主表面。
- 因此截屏判据只在保持段里截：`-fsfront -hold H` 交第一帧之后在独占全屏里保持 H 秒，每 100 ms 清成同一底色再交一帧，画面不变、不闪。保持段里截到黑帧仍判失败，不放宽。

## 合成方式的计数

`d3d11probe -dflip` 每次 `Present` 成功后取一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode`，按段计数，每段结束打一行 `dflip seg<N> mode composed=… overlay=… none=… failure=… other=…`。截屏期间应用处在合成还是直接扫描，看这一行。行的含义见[图形测试程序 › -dflip](../../../testing/board/graphics-probes/README.md#-dflip)。

## 会话 1 的运行身份

`capture-check.ps1` 经 ssh 在会话 0 被调用时，建一次性交互计划任务，把自己以 `-Session1` 在控制台会话里再运行一遍。这个计划任务以 `RunLevel Highest` 运行：子进程拿控制台用户的管理员令牌，与开发板的其它控制台步骤相同。

- 原因：子进程每个截法都读内核日志的增量（先记下 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` 与 `rk3588disp-kernel.log` 的长度，截完读其后的行）。内核日志目录只给 SYSTEM 与 Administrators（[内核日志 › 日志文件](../../../kmd/diagnostics/kernel-log/reference.md#日志文件)），受限令牌连 `Test-Path` 都被拒绝访问。PowerShell 7 的 `Test-Path` 遇到拒绝访问时写一条错误，不返回假；脚本设了 `$ErrorActionPreference = 'Stop'`，这条错误成为终止错误。
- 开发板实测（从驱动包根运行的三个截屏切片，计划任务没有指定 `RunLevel`，按缺省以受限令牌运行）：会话 1 的输出都停在 `CAPMON selected monitor[1] 1920x1080 at (0,0)`，没有 `CAPFG` 行，会话 0 打 `session 1 exit ?`。这一行之后、`CAPFG` 之前只有取祖先进程、记内核与用户态日志的位置、取前台窗口几步，其中读文件的只有记内核日志位置一步。
- 电脑实测：受限令牌（Administrators 组只作拒绝用）下，把脚本的内核日志路径换成一份只给 SYSTEM 与 Administrators 的文件，以 `-Session1` 运行没有补救的脚本：输出文件同样停在 `CAPMON selected`，进程以 1 退出，标准错误是 `Test-Path` 的 `Access to the path '...' is denied.`。现行脚本在同样条件下写出 `ERROR: capture-check stopped on an unhandled error (System.UnauthorizedAccessException): ...`、出错位置 `Get-FileMark` 的 `Test-Path` 一行与调用链，再写 `RESULT pass=0 fail=0 skip=0 exit=2` 与 `CAPCHECK_EXIT_2`。
- 与脚本放在驱动包根还是 `C:\rock5t\tmp\` 无关：这几步不读写脚本所在目录与 `-ProbeDir`；包根路径写进会话 1 命令行的结果与开发板打出的 `command` 一行逐字相同（自测 `session1-task`）。内核日志目录收紧访问控制之前，受限令牌读得到日志，放在哪里都能运行。
- 补救：脚本里任何没有被就地处理的终止错误由脚本作用域的 `trap` 接住，写出异常类型与错误文本、出错位置（`InvocationInfo.PositionMessage`）与调用链（`ScriptStackTrace`），再写 `RESULT … exit=2`，`-Session1` 那次另补 `CAPCHECK_EXIT_2`。没有这一层时，计划任务里子进程的错误只进隐藏窗口的标准错误，`-OutFile` 里看不到。子进程崩溃、在脚本开始运行之前失败或被停掉时仍没有退出码行，会话 0 写两行原因：输出文件的位置与行数、任务最后的状态与用时、任务计划程序记下的结果码。判读见 [troubleshooting.md](troubleshooting.md) 第一行。
- 错误文本按英文资源取（脚本把界面语言设为 `en-US`），非 ASCII 字符写成 `?`：这些行经 ssh 传回，中文会成为乱码。
