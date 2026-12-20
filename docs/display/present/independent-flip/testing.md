# 直接翻转的测试

本文件写主机单测、开发板测试与验证记录。

## 主机单测

| 组 | 运行方法 | 覆盖什么 |
|---|---|---|
| 用户态询问与分类 | `pwsh -File mesa\build.ps1 -Arch x64 -Test`（`d3d10umd_umd_policy`） | `CheckDirectFlipSupportFor` 的各项条件逐项输入（同尺寸、格式、修饰符、行距与能否扫描）；共享与主表面分配的分类 `SharedAllocPlanFor`：开发板实测的应用翻页交换链缓冲、dwm 缓冲与主表面原样输入，私有标志、`Primary`、源号换算与 `NO_SCANOUT` 逐项核对 | 全部通过 |
| 内核门槛与段选择 | `pwsh -NoProfile -File test\run-core.ps1`（H22） | 段大小门槛 `RkgDispCalcDirectFlipSegOk`、可显示分配的段选择 `RkgDispCalcAllocSegPlan` 的边界值与开发板原值（光圈段 1、集合 0x1、`CpuVisible` 1；不可扫描的可显示候选记 `Demoted` 1）；可显示候选按换算格式分档（`A8R8G8B8`、`X8R8G8B8`、`A8B8G8R8` 保持原选段，`A2B10G10R10`、`A16B16G16R16F` 与没有描述的 0 降回普通共享、`Demoted` 1，修正档同样分档，主表面不看格式，显示关时降回不发生）；能力位 `RkgDispCalcDisplayableCaps` 三个输入的 8 种组合 |
| 内核翻页核对 | `pwsh -NoProfile -File test\run-core.ps1`（DSP-PRES-IFLIP） | 按分配的分类与核对：同尺寸同格式兼容，行距、格式、尺寸、旋转不兼容各判一次，记录不可用时不判；输入开发板上的三组原值，另加 0x21 与 0x8 两组分类输入 |
| 翻页诊断 | `pwsh -NoProfile -File test\run-core.ps1`（DSP-PRES-IFLIP） | 记录填充 `RkgDispCalcFlipTraceFill`（含拒绝路径与 0x21 缓冲逐字段，40 字节布局、层号与窗口）；类别转变判定 `RkgDispCalcFlipTransRecord`（NONE、主表面、可显示三类的组合）；按（源、层）分开判转变（`RkgDispCalcFlipOvLastPrev`、`RkgDispCalcFlipOvLastStore`）与转变行的上一个分类名 `RkgDispCalcFlipTransPrevName`；转储分类名（含 rejected）；停设备 `disp flip counts` 行的取值与格名 `RkgDispCalcFlipCountsLine`、`RkgDispCalcFlipCountKey`。退役前板上输入：叠加层 1、窗口 CLUSTER3、扫描段块内、`priv 0x21` 的应用缓冲；层 0、`priv 0x8` 的 dwm 主表面；没有 Present 调用、叠加层可显示 324 次 |

- 单测输入按原样带开发板上的值：应用的可显示缓冲 `MiscFlags=0x20002`、`BindFlags=0xa8`、`pPrimaryDesc` 非空、1920×1080、行距 7680；dwm 的交换链缓冲 `MiscFlags=0x0`、`BindFlags=0xa8`、`pPrimaryDesc` 为空；dwm 的主表面 `MiscFlags=0x20000`（不共享）、`pPrimaryDesc` 非空。
- 判据：mesa 单测全过且条数不少于 49；`run-core` 全过（H22 61、DSP-PRES-IFLIP 45、DSP-PRES-IFLIP 24 条）。

## 开发板测试

`GpuDisplay` 为 1 且 `vop_mmu` 就绪时，光圈段长 1 GiB，达到 200 MB 门槛，系统保留 `SupportDirectFlip`，类型 19 返回 1。

`ScanSegMB`（预留段大小的注册表开关）已随扫描段退役删除；它在时设到 128（或小于 200 MB 的值）会清掉 `SupportDirectFlip`，可用来验证这条门槛。用户态没有关闭开关：共享可显示缓冲的 `Primary` 位是 dxgkrnl 建分配的要求，不置时建分配被拒。段长门槛口径见 [README 的“段长为什么够 200 MiB 门槛”](README.md#段长为什么够%20200%20MiB%20门槛)。

### 诊断开关与采集

| 开关 | 怎么用 | 判据 |
|---|---|---|
| `Parameters\FlipTrace`（DWORD，缺省 0 关） | 设 1 并重启 GPU 设备后运行 `d3d11probe -dflip`；停设备后看内核日志 | 开机多一行 `disp: flip trace on`。停设备时依次有：`disp flip counts` 一行（九格 `layer0_*`、`layer1_*`、`layer2_*`，每层 `dwm_primary`、`displayable`、`other`；不要求有 Present 调用）；`disp.flip: trace dump` 一行总数；转变表逐条 `disp.flip: trace trans #n: flip <seq> source <s> layer <l> window <窗口>: <上一个分类> -> <分类>, ...`（`I`）；环形尾部 `disp.flip: trace #seq: source <s> layer <l> window <窗口> class ...`（`D`，最多 128 条）。直接翻转发生有两种形态：层 0 的 `dwm primary surface -> displayable allocation`；叠加层的 `layer 1 ...: none -> displayable allocation`（层 2 同理），这时 `layer1_displayable` 随帧增长。转变表只有层 0 的 `other -> dwm primary surface` 一条表示 dwm 一直合成。每帧翻页在 DIRQL，现场日志到不了环，必须看停设备转储 |
| `tools\board\dflip-trace.ps1` | 管理员 pwsh 7：`pwsh -NoProfile -File C:\rock5t\gpu\tools\board\dflip-trace.ps1 -ProbePath <d3d11probe.exe>`（同目录带 `dflip.wprp`）。探针要放进桌面会话时，不传 `-ProbePath`，传入 `-Seconds 28`，探针由别的命令起 | 一次录两个会话：wpr 录 Dwm-Core、Dwm-Redir、Dwm-Compositor，logman 另开会话录 DxgKrnl（全部关键字、级别 5）。出 `.etl`、合并的 `.csv`、`-events.txt` 与摘要 `.txt`。摘要按提供者计数，Dwm-Core 或 DxgKrnl 任一为 0 就判 `RESULT: FAIL` |
| `tools\board\dflip-decode.ps1` | 电脑上：`pwsh -NoProfile -File tools\board\dflip-decode.ps1 -Csv <csv>[,<csv>] [-Out <txt>]` | 按本机 `Get-WinEvent -ListProvider` 的清单把事件号换成任务名与字段名，输出三段：按事件计数、直接翻转相关事件的小计（`fDirectFlip`、`Function` 等按取值分开）、从第一条转变或固定事件起的时间线 |

- 可以同开：FlipTrace 看内核侧到了哪一步，ETW 看 dwm 侧的决定和固定的返回值，一次分辨。

### 共享可显示缓冲的建法

共享可显示缓冲（`MISC_SHARED | MISC_DISPLAYABLE_SURFACE`，带不带 `pPrimaryDesc` 一样）格式能扫描时打私有标志 0x21，没有开关：

| 用户态私有标志 | 内核日志（`created` 行） | 预期 |
|---|---|---|
| 0x21 | `seg 1 sets r/w 1 e 0 flags2 0 (cpuvis 1) priv flags 21` | 交换链建得出来，两条系统拒绝都不命中 |

用户态侧的判据：失败时两行 `pfnAllocateCb failed …` 与 `alloc2 Flags=0x… VidPnSourceId=… priv flags 0x… class …; pPrimaryDesc present Flags=0x… VidPnSourceId=… DriverFlags=0x…`。

### 其余判据

| 查什么 | 命令或位置 | 判据 |
|---|---|---|
| 类型 19、28 | `d3d11probe -presentcaps` | `qai_dflip`、`qai_iflip` 都 `Supported=1`；内核 `DRIVERCAPS` 行 `flip caps 0x00000012` |
| 翻页交换链建得出来 | `d3d11probe -dflip` | `RESULT pass=3 fail=0`；三段各有帧；`CreateSwapChain` 不再返回 `0x8007000e`，用户态日志没有 `pfnAllocateCb failed` |
| 应用缓冲的可显示分配 | `d3d11probe -dflip` 时的用户态日志 | `CreateSharedResource #n: displayable surface, flags 0x21 1920x1080 pitch 7680` 行出现（前 8 次全写）；内核日志 `surf alloc` 行的同一分配 `seg 1 sets r/w 1 … cpuvis 1 priv flags 21` |
| dwm 的询问 | dwm 的用户态日志 | `CheckDirectFlipSupport11_1 #n: pSupported=TRUE (compatible)` 行 |
| 翻页分类 | 停 GPU 设备时的 `disp present counts` 行（有 Present 调用时才有）；`FlipTrace` 开着时另看 `disp flip counts` 行 | `flip_displayable`（或 `disp flip counts` 的 `layer0_displayable`、`layer1_displayable`）随 `-dflip` 增长；`flip_downgraded` 与 `downgrade_*` 为 0；盖小窗时 `flip_dwm_primary` 增长。dwm 的帧走第 3 版多平面翻页时没有 Present 调用，`disp present counts` 行不出现，这时只能看 `disp flip counts` |
| 回归 | `run-stage2-t4b.ps1 -Session1 -GlExpect pass` | 没有 `swapchain fallback`；合成交换链与直接翻转两项通过 |

- 画面的判据：Linkr 截图底色固定、48 像素方块在动（探针 `-dflip` 的画面符合防闪烁规则）。
- 若 0x21 仍被拒或建出来后锁定失败，取回 `pfnAllocateCb failed` 的两行与内核日志的 `surf alloc` 行。
- 退役前的 `Parameters\ScanSegMB` 注册表开关已随扫描段退役删除；直接翻转只在 `GpuDisplay` 为 1 且 `vop_mmu` 就绪时上报能力。

## 验证记录

2026-10 的几行是扫描段退役前的读数，当时的 `ScanSegMB` 开关已删除，只作历史对照。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | `0.0.1027.1558` | `dflip-trace.ps1` 一次采到 DxgKrnl 22 万条与 Dwm-Core、Dwm-Compositor 的事件，`dflip-decode.ps1` 在电脑上解出事件名。缺省：`Pinning_Stop` 213 次 `hr=0x80070057`，`fDirectFlip` 1 与 0 各 213 次，`flip_displayable=0`。开 `RK_UMD_DISPLAYABLE_PRIMARY=1`：`Pinning_Stop hr=0x0`，`fDirectFlip` 1 与 0 各 4 次，`IndependentFlip` 60 次，盖小窗那段走高级直接翻转，`flip_displayable=191`，转储有 `dwm primary surface -> displayable allocation`；Linkr 连拍 34 张没有黑帧与撕裂；1080p 窗口开关两种都 7/7 |
| 2026-10-27 | `0.0.1027.1400` | 缺省、`RK_UMD_DISPLAYABLE_VIDPN=1`、只用第一个口三轮 `-dflip` 都 `RESULT pass=3 fail=0`，停设备转储都只有 `disp.flip: trace trans #1: ... other -> dwm primary surface`，`flip_displayable=0`。dwm 查询三次 `CheckDirectFlipSupport11_1` 并得到兼容。Dwm-Core 的 ETW：每帧 `DISPLAYSURFACE_SWAPCHAINCANDIDATE` 报 `IsDirectFlipCompatible 1`，随后 `ETWGUID_DIRECTFLIP_TRANSITIONEVENT` 的 `fDirectFlip` 先 1 后 0（相隔 0.06～0.2 ms，第一帧 184 ms），这一帧仍然合成。退出发生在 dwm 进程内，期间不调用户态驱动，DxgKrnl 也没有独立翻转事件；复制模式与 `VidPnSourceId` 都不是原因 |
| 2026-10-27 | `0.0.1027.0125` | 缺省与 plain、seg2 档 `-dflip` 都 `RESULT pass=3 fail=0`（三段各 63～65 帧），交换链建得出来，0x21 建法过了两条系统拒绝。dwm 查询 `CheckDirectFlipSupport11_1`、用户态答 `pSupported=TRUE (compatible)`，停设备 `flip_displayable=0`、`flip_other` 与 `flip_no_record` 都为 0、`flip_dwm_primary` 为 1527：dwm 判兼容后仍全部翻自己的主表面，应用缓冲没上屏。计数归类核对无误（`flip` 按 Present DDI、`flip_*` 按翻页 DDI 分配分类，差值是模式切换一类）。`displayable` 档 `CreateSwapChain` 返回 `0x8007000e`（对照档） |
| 2026-10-26 | `0.0.1026.2316` | 类型 19、28 都返回 1。共享可显示缓冲打 `F_DISPLAYABLE`（内核 `seg 1 sets r/w 3 … flags2 1 priv flags 20`、无 `scanout primary` 行），系统仍回滚分配，`pfnAllocateCb` 返回 `0x80070057`；`-dflip`、窗口翻页与合成交换链都无法创建。反汇编查明第二条拒绝规则（Shareable 加 CpuVisible 的段集合必须全为光圈段） |
| 2026-10-26 | `0.0.1026.2337` | 缺省段 256 MiB：`d3d11probe -window 60 5 -winsize 1920x1080` 的两项翻页窗口失败，`CreateSwapChain` 返回 `0x8007000e`、`pfnAllocateCb failed hr=0x80070057`，`RESULT pass=5 fail=2`。同一个包设 `ScanSegMB` 为 128 后 7/7，10 位色深后备缓冲也是 7/7 |
| 2026-10-25 | `0.0.1025.1635` | 显式设 `ScanSegMB` 为 256 后类型 19 由 0 变 1，类型 28 仍为 0（驱动未报 `FlipIndependent`） |
| 2026-10-26 | `0.0.1026.2102` | `DRIVERCAPS` 报 `flip caps 0x00000012`，类型 19、28 都 `Supported=1`；`-dflip` 的翻页交换链无法创建（`pfnAllocateCb failed hr=0x80070057`），内核建好分配后系统自己关掉并销毁 |
| 2026-10-26 | `0.0.1026.2042` | 同一内核配不含共享置 Primary 位的用户态驱动：回归的合成交换链通过，共享分配不带 Primary 位系统就接受 |
| 2026-10-21 | `0.0.1021.2025` | dwm 的主表面（不共享，`MiscFlags=0x20000`）带 `pPrimaryDesc` 走 Primary 路径成功（`SetDisplayMode ok`），非共享的 Primary 位不受影响 |
