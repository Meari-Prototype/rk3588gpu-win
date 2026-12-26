# 多平面完成上报的设计

本文件写系统怎样比对完成通知、PresentId 在驱动里怎样流转、报哪种通知的判据、并发规则与设计选择。

## 系统怎样比对完成通知

系统的每个源有一个翻页队列。队首那一项执行过设扫描地址之后进入"等完成"，等驱动报垂直同步。
dxgmms2 在 DPC 里拿通知与队首比对，相等才推进队列（dxgmms2 `VidSchiIsExpectedVSyncCookie`）。

| 通知类型 | 翻页项不带多平面标志 | 翻页项带多平面标志 | 依据 |
|---|---|---|---|
| `CRTC_VSYNC`（3） | 目标号相同、`PhysicalAddress` 等于翻页项的地址时完成 | 直接判不匹配，永远不完成 | dxgmms2 `VidSchiIsExpectedVSyncCookie` |
| `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`（10） | 按 `(1 << 每源平面数) - 1` 逐层比编号 | 按翻页项的图层位图逐层比：通知里该层的 `PresentId` 等于翻页项里该层的编号才完成 | 同上 |

- 多平面标志是翻页项的多平面标志位。探查档的转储里队首两项都是 `0x10`；缺省档的转储是 0。
- 这一位跟着呈现的 `FlipWithMultiPlaneOverlay`（`0x1000`）走：适配器报告了多平面叠加时 dwm 的呈现是 `0x100c`，
  不报时是 `0xc`（开发板实测）`[推断]`。
- 两种通知都先比目标号，规则与 `CRTC_VSYNC` 相同：一条路径一帧报一张，复制时按目标位图各报一张。
- ISR 一侧，类型 10 的项数不能超过每源平面数（适配器报的 `MaxOverlayPlanes`），层号也要小于它；
  每项按层号把 `PresentId` 记进比对用的格子（dxgmms2 `VidSchiProcessIsrVSync`）。
- 队首等完成超过约 2 秒，`VidSchiCheckFlipQueueTimeout` 报超时，`VidSchiReportHwHang` 以原因 3 进入超时恢复；
  连续多次后蓝屏 `0x116`（蓝屏转储）。

## 编号的流转

生效的判据按参考的"整笔提交 + 本口 `CFG_DONE` 位自清"：参考在所有平面写完之后发一笔 `CFG_DONE`，帧起点中断里读
`REG_CFG_DONE`，本口位已自清才把这一笔提交的事件发出 `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2028-2036、
2347-2358]`。本驱动按同一个做法记账，每源两份记录："待生效的一笔"与"已生效的一笔"（`RKG_DISP_MPO_SET`，
`driver/dispout_mpo.h`）。不读窗口的 MST 与 `WIN_EN` 判生效：同一缓冲连续两次呈现时 MST 读回分不出新旧一笔，按地址比
会把后一笔提前确认。前提是同一口的 PASSIVE 写组与翻页串行（[硬件光标的设计](../../scanout/cursor/design.md)的
"写与提交"一节）。

1. 一次设扫描地址调用把它提到的每一层记进本源待生效的一笔（`RkgDispMpoPend`，`driver/dispout_mpo.c`；纯函数
   `RkgDispCalcMpoSetPut`）：
   - 层 0 开着：翻页本体在写完寄存器与本口 `CFG_DONE` 之后记它的 `PresentId`（普通翻页与第 1 版是 0）、扫描地址
     `PendingPa` 与提交号（`RkgDispFlipPend`，`driver/dispout_flip.c`）。
   - 叠加层开着：写点记编号与写表计算的窗口 MST（`RkgDispMpoFlipEmit`）。
   - 关掉叠加窗口：关窗那一处把这一层记成关掉、编号 0（`RkgDispMpoClosePort`）。
   - 第 3 版平面表里关掉的层（叠加层 `Enabled` = 0，层 0 列着而 `Enabled` = 0）：DDI 入口在本体返回成功之后把这一笔给
     它的 `PresentId` 补进同一笔（`RkgDispMpoCallRecord`）。层 0 关着时只有编号、没有地址，桌面窗口一笔不写。
   这一笔记进第一层时打上写组序号 `MpoFlipTag` = 本源发布序号 `MpoCommitSeq` + 1；设扫描地址的三个 DDI 入口把这次的
   寄存器与 `CFG_DONE` 都写完之后发布（`MpoCommitSeq` 加 1，`RkgDispMpoPublish`）。生效之前又来的调用沿用同一个序号，
   合进同一笔：WDK 允许同一个垂直同步里分两次调用各翻一个平面
   [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/multiplane-overlay-vidpn-presentation]，
   两次调用的写入由同一个帧起点生效。
2. 各口的帧起点中断先读本口源的发布序号，再读 `CFG_DONE`；本口位已自清时把读到的序号记成本口的锁存序号
   `MpoLatchSeq[源][口]`（这个序号及以前发布的写组都已进了硬件）。需要确认的口（按源的 `TargetMask` 与统一就绪位图
   `RkgDispReadyMask` 取的要写的口中没有关停的口；其中端口 0 的就绪位要求已接管可用固件扫描地址、`Port0LeftOff` 为 0 且
   `Port0VpStandby` 为 0，即 VP2 实际在扫描出帧）都锁存到了待生效那一笔的序号，这一笔整笔生效（`RkgDispIsrSource`，
   `driver/dispout_irq.c`；判据 `RkgDispCalcFlipConfirmed`，`driver/dispout_calc.c`）：层 0 的地址搬进 `ScanPa`，各层编号与
   地址合进已生效的一笔（`RkgDispMpoLatch`；纯函数 `RkgDispCalcMpoSetLatch`）。复制模式下若一个目标已点亮在扫描而另一个目标
   处于待机或关输出态，需要确认的口仅含正在扫描的那一个口，待机目标归入不出帧目标集合由正在扫描口的 DPC 代为上报完成。
   需要确认的口为 0（这一笔在途时显示器关了，或该源下没有任何端口在扫描）时没有本源帧起点可确认：翻页写组发布后
   （`RkgDispMpoPublish` → `RkgDispQueueNoScanVsync`）在中断同步内当场整笔搬成已生效；若整张适配器上没有任何端口在扫描出帧且
   `Dev->IrqConnected` 为真，同时置 `RKG_DISP_PEND_OFF_SYNTH` 并经 `DxgkCbQueueDpc` 排队一次合成 DPC 上报完成，重新启用
   `CRTC_VSYNC` 时按同一规则补排。
   参考同样在关掉 CRTC 之后当场发出那次提交的完成事件
   [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1058-1063]。每个口的中断都判全部已报告源（`RkgDispIsrConfirm`）。
3. 合并的规则：这一笔提到的层盖掉已生效的一笔里的同一层；上一笔里关掉、这一笔没再提的叠加层去掉；关掉而编号为 0 的
   叠加层生效即去掉。层 0 不去掉：它的编号决定报哪种通知。
4. 不写寄存器的一笔不等帧起点，直接合进已生效的一笔（`RkgDispMpoScanPut`），同时从待生效的一笔里去掉这几层：
   被拒的翻页（见"被拒翻转的完成"）、口关着与源不可见（`RkgDispMpoRecordScanned` 与 `RkgDispMpoCallRecord`，
   `driver/dispout_flip.c`；判据是纯函数 `RkgDispCalcMpoRecordDirect`，翻页本体、只换叠加平面那一路与关掉的层的记账
   三处共用。这个判据只看本源的第一个口；关掉的层的记账另按中断确认同一个判据（`RkgDispConfirmTargets`，
   `driver/dispout_irq.c`）再核一次：源可见而本源要写的目标里仍有在出帧的（复制时另一个口，或目标 2），平面全关给那些
   目标写的关窗还在等帧起点，这一笔记进待生效的一笔），以及翻页本体不等确认的几支（端口 1 窗口停在旧提交、降级、慢路径读回已确认、只扫描固件
   帧缓冲，`RkgDispFlipRefuseMarkPlan`）。
5. DPC 按序号锁 `MpoScanGen` 读一致的一份已生效的一笔（`RkgDispMpoScanRead`），用 `RkgDispCalcVsyncKind` 选类型，
   `RkgDispVsyncFill` 按平面填通知：编号非 0 的每一层一项（层号与编号；`RkgDispCalcMpoVsyncPlanes`）。各层来自同一笔，
   系统的翻页项按图层位图逐层比，位图里的层都在同一张通知里。
6. 普通的设扫描地址、第 1 版与模式切换都写编号 0：它们仅能按地址完成。
7. 仅换叠加平面的第 3 版翻页（没提层 0）不记层 0：DPC 仍然报层 0 已生效的编号（没变，完成不了新的翻页项）与叠加层的
   新编号。系统给这种翻页项的图层位图仅有叠加层，比的就是它（`RkgDispMpoOverlayFlip`，`driver/dispout_flip.c`）
   `[推断]`。类型仍按层 0 的编号判：层 0 的最近一次翻页是模式切换
   （编号 0）时报 `CRTC_VSYNC`，这之间来的仅换叠加平面的翻页要等下一次带层 0 的第 3 版翻页之后才完成。dwm 开机后每帧
   都经第 3 版换桌面，这一段仅有模式切换到第一帧之间。
8. 超时恢复两个阶段与停止设备清掉层 1、层 2 在两笔里的全部记录（`RkgDispMpoPlanesReset`，清除只有
   `RkgDispMpoRecordsClear` 一个函数），层 0 的记录不动；之后 DPC 只报层 0。撤回叠加窗口（关输出、桌面解绑、复制
   模式进出）时清用这个窗口的层的记录，同一个函数（`RkgDispMpoPoolDisable`）；层属于哪个源按翻页写下的 `MpoFlipWin`
   反查，不按当前的 `Tgt[].Feed` 推（扩展与复制互切时它可能已是新拓扑的值）。第一个口整组写回之后与恢复重放叠加池
   之前，本口按复位同一口径关窗并清记录（`RkgDispMpoPortReset`：本口的池窗口与本口上的源）。各处都经中断同步调。

同一层在一笔生效之前被提了两次时，后一次的编号盖掉前一次，前一次不单独报。依据：WDK 写明同一个垂直同步里可以分两次
调用各翻一个不同的平面 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/multiplane-overlay-vidpn-presentation.md:16]；
同一平面在下一个垂直同步之前有多个未完成的覆盖翻页，要驱动以 `DXGK_DRIVERCAPS.MaxQueuedMultiPlaneOverlayFlipVSync`
声明 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:17]。本驱动报这一项 0；
声明硬件翻转队列时由 `MaxHwQueuedFlips` 报 8，系统可以交来带目标时刻的翻页。出现覆盖时，记账处（`RkgDispMpoPendSync`，
判据是纯函数 `RkgDispCalcMpoSetOverwrite`）写一行 W：
`disp.mpo: source <S> layer <L> was submitted twice before one commit took effect (#<n>): present id <旧> is replaced
by present id <新> in the pending commit (write group tag <T>); only the later id is reported`。这一行在中断同步里记进
日志环、由 DPC 写出；第一次与之后每 256 次写，次数在 `Disp->Plane.MpoPendOverwrite`。被盖掉的编号没有写进硬件、也没有显示：
声明之后它在翻页日志里记成已取消（`RkgDispHwfqRetire`），系统因此不会为它等完成；未声明时没有翻页日志，只有这一行。

### 翻页调用之后不到 1 毫秒就报出

开发板实测（Chrome 播放 30 fps 视频，叠加层 806 次翻页）：从翻页调用到第一次报出的间隔中位数约 12 ms，有 3 次在 1 ms
之内（最短 210 us）。按生效规则核对，这几次不是提前一帧报出，是翻页恰好在帧起点之前写完、在紧接着的那个帧起点生效：

1. 一笔的寄存器与本口 `CFG_DONE` 都写完之后才发布写组序号（`RkgDispMpoPublish`）。帧起点中断先读发布序号、再读
   `CFG_DONE`；本口位已自清，说明硬件在这个帧起点取走了 `CFG_DONE` 之前写进影子寄存器的全部配置，这一帧扫的就是新的一笔。
2. 写在帧起点取配置之后的一笔，`CFG_DONE` 本口位在中断读它时仍置着，不确认，等下一个帧起点。中断先于发布读到旧序号时
   也不确认这一笔（下一个帧起点再确认，晚一帧，不会早）。
3. 参考做法相同：Linux 在帧起点中断（`VP_INT_FS_FIELD`）里读 `REG_CFG_DONE`，本口位已清就发出这次提交的完成事件，提交写在
   帧起点之前不远处时，完成同样在提交之后不到 1 ms 发出
   [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2028-2036、2347-2358]。

因此规则不会早报一帧，完成上报不用改。翻页到报出的间隔取决于翻页落在帧内的位置，在 0～16.7 ms 之间（开发板实测 p10 约
10 ms、p90 约 13 ms，没有超过一帧的）。

## 被拒翻转的完成

设扫描地址被拒的那一笔也要报完成：翻页项已经在队列里，等不到完成就每帧重发、约 2 秒后超时恢复。驱动的做法与
"分配不兼容降级""端口 0 扫描固件帧缓冲""口关着"几支相同——这一笔不等帧起点，直接记成已生效，让下一张垂直同步
报出去：

- 层 0：`Src[].ScanPa` 记这次翻页的地址（换算成功取物理地址，没换算取系统给的段地址），`ScanPresentId` 记它的
  `PresentId`，`PendingPa` 清 0，层 0 从待生效的一笔里去掉（`RkgDispFlipRefuseMark`）。地址不可用（0、≥ 4 GiB、非页对齐）
  时另置 `Src[].ScanRefused`，DPC 对这份记录照报：系统拿翻页项里记的地址比通知，不报就永远等不到；类型 10 的通知
  只比编号，地址不参与，也不受这个闸门限制。下一次被接受的翻转清掉这个标记。
- 叠加层与关着的层 0：平面表里每一层（开着的与关掉的）的 `PresentId` 合成一笔，直接合进已生效的一笔
  （`RkgDispMpoScanPut`），叠加层的地址记 0（这一层没写，没有可报的地址），并从待生效的一笔里去掉这几层
  （`RkgDispMpoFlipRefusePages`；开着的层 0 的段与地址由 `RkgDispCalcMpoRefusePlan` 从平面表计算）。
- 改报哪种通知仍按"报哪种通知"一节判：层 0 的编号非 0 时是类型 10，图层 0 报这个编号，其他层各报自己的编号；
  普通翻页（编号 0）仍是类型 3，按地址完成。
- 报"一次"：DPC 每个垂直同步都报现在记下的地址与编号，同一份记录重复报的内容不变，系统完成不了新的翻页。被拒的
  这一笔在第一次内容对得上时完成（开发板那次 `present id 1` 在下一张类型 10 的通知里就完成），之后重复报只延续
  同一状态。
- 目标口没有垂直同步时（第二个口没点亮）只记账：点亮之后的第一张报它。第一个口没接管时按"固件还在扫描、VP2 的
  FS_FIELD 照来"算就绪 `[推断]`：代码只支撑中断被使能，第 5 条触发时接管读回的地址恰好不可用；固件若也停了，
  这一笔与改动前一样等不到完成。源不在拓扑里时没有可报的目标（与"flip ignored"相同）。
- 平面表读不出来的拒绝（空表、空平面指针、超过 3 个平面、源号越界）没有编号可记，保留 `STATUS_INVALID_PARAMETER`，
  这一笔留在队列里等重发；这类输入由系统与用户态保证，出现就说明是缺陷。

## 报哪种通知

| 适配器报告了多平面叠加 | 等确认的翻页 | 现在扫的一帧 | 报 |
|---|---|---|---|
| 否（接口 3.0 档开关 `Mpo` 为 0，或池不足两个平面） | 任意 | 任意 | `CRTC_VSYNC` |
| 是 | 普通翻页（地址非 0、编号 0） | 任意 | `CRTC_VSYNC`：仅有地址能完成它 |
| 是 | 没有，或是第 3 版的翻页 | 编号非 0（含被拒翻转记下的编号） | `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`，已生效的一笔里编号非 0 的每一层一项（层号与编号）；图层 0 报现在扫的编号 |
| 是 | 同上 | 编号 0（模式切换或普通翻页之后） | `CRTC_VSYNC` |
| 是 | 同上 | 编号非 0，已声明硬件翻转队列且本源至少一层有日志缓冲 | `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3`，有缓冲的每层一项 `{层号, 下一条要写的日志下标}`；完成按日志下标比对 |

- 类型 18 那一行在类型 10 那一行之前判：已声明硬件翻转队列且本源至少一层有日志缓冲时，即使有编号也不再报类型 10。
- 项数与层号都不越过 `RKG_DISP_MPO_MAX_PLANES`（常量 3，与适配器报的 `MaxOverlayPlanes` 同口径）：已生效的一笔里编号
  为 0 的层（没开过，或已被后一笔去掉）不占一项（`RkgDispCalcMpoVsyncPlanes`）。最近生效的一笔关掉、带了编号的层
  占一项，直到下一笔生效（见"关掉的平面的编号"一节）。
- 判类型仅看图层 0 的编号，不看别的平面：各层的编号来自同一笔，图层 0 有编号时叠加层要么也在，要么这一层没有
  （没开或已去掉）。
- 每次垂直同步都报现在扫的这一帧。编号没变的通知不会完成新的翻页，和按地址报时重复报同一地址一样。
- 被拒的翻转也在这一套里：它的编号直接记成已生效，下一张通知就把它报出去；地址不可用不影响类型 10 的比对。
- 下一张第 3 版翻页未整笔生效（本口 `CFG_DONE` 没在它之后自清）时，仍报上一帧的编号，不会提前完成它。
- 关着的口由还在出帧的口代报：地址与各层编号都取已生效的一笔（`RkgDispCalcOffTargetPa` 只核地址与提交号），再按上表
  判类型（`driver/dispout_calc.c`、`driver/dispout_irq.c`）。关着的口上待生效的一笔按上面第 2 步由中断整笔搬成已生效，
  层 0 与叠加层不会拼自两份记录。
- `GpuFrequency` 与 `GpuClockCounter` 填 0。系统仅把后者记作统计，不参与比对。

## 翻页被拒与超时恢复

开发板实测：核对放行两个平面之后约 3 秒 `CollectDbgInfo reason 0x117`、
`ResetFromTimeout: engine 1, HwState FW_RUNNING, fence submitted 2233 completed 2233`，8 个组都无辜、没有未完成；第 3 版翻页
同一段里被拒 48 次。结论：超时恢复与 48 次拒绝是同一个原因——被拒的翻页留在翻页队列里，队首等不到完成，系统按翻页
队列超时进入超时恢复。依据：

| 事实 | 依据 |
|---|---|
| 驱动对设扫描地址返回失败时，系统不按成功继续：这次翻页留在该源的翻页队列里，每次垂直同步重发一次，完成仍按原来的方式比 | [dxgkrnl 的翻页与垂直同步](../../../external/dxgkrnl/flip-vsync.md)的"第 3 版"一节 |
| 队首等完成超过约 2 秒，`VidSchiCheckFlipQueueTimeout` 报超时，`VidSchiReportHwHang` 以原因 3 进入超时恢复；`CollectDbgInfo` 的原因 0x117 是 `VIDEO_TDR_TIMEOUT_DETECTED`；这一种超时恢复里 GPU 的栅栏全部完成 | 蓝屏转储；[dxgkrnl 的 TDR](../../../external/dxgkrnl/tdr.md)的"翻页队列超时" |
| WDK：`STATUS_INVALID_PARAMETER` 用于硬件翻页队列模型里驱动处理不了的翻页；`STATUS_RETRY` 用于驱动因有未完成的翻页排不进硬件、或要在 PASSIVE 重调（同时置 `PrePresentNeeded`） | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddresswithmultiplaneoverlay3] |
| WDK：送来的平面数据已由用户态可信的一方核过；数据不对时驱动可以返回 `STATUS_INVALID_PARAMETER`，但"这种失败可能处理不好，说明操作系统或用户态驱动有缺陷"。因此核对放行的组合，翻页不能再拒 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/multiplane-overlay-vidpn-presentation] |
| WDK：一次翻页可以仅提要换的平面，没提的平面照旧显示；同一个垂直同步里可以分两次调用各翻一个平面 | [网页: 同上] |
| 48 次拒绝仅能来自第 3 版入口的单平面核对分支：它仅加 `Mpo3Reject`、不加 `MpoFlipRejects`（`mpo: rejects 0`），日志在 DIRQL 被丢弃；那一支能出现的原因是"层号不是 0"（仅提叠加层，或平面表第 0 项不是层 0）与"层 0 没有上下文" | 开发板实测的计数与日志；按代码排除 `[推断]` |

修法见[多平面翻页的设计](../plane-flip/design.md#DSP-MPO-FLIP-TABLE%20一次翻页提哪些平面)：层号按核对与翻页共用的函数归位、
仅换叠加平面的翻页不访问桌面地址，每次拒绝经日志环写原因。48 次与约 3 秒对不上"每帧重发一次"（60 Hz 下约 180 次），
系统重发的节拍未确认。

此后的改法把拒绝的应答也改了：两个入口的每一次拒绝都回 `STATUS_SUCCESS`、把各层编号直接记成已生效（入口自己的拒绝
一笔不写；本体的慢路径超时与写点拒绝可能已经写过，完成记账不变），
由垂直同步报完成（见"被拒翻转的完成"与[翻页 › 拒绝之后](../../scanout/flip/design.md#拒绝之后)）。开发板那次
`flip3 … status 0xc000000d` 的 `present id 1` 由这条路径在下一个垂直同步完成。只剩"平面表读不出来"与源号越界
两支仍回 `STATUS_INVALID_PARAMETER`。

## 叠加平面的完成按平面报

- 带多平面标志的翻页项按图层位图逐层比 `PresentId`，叠加层要在通知里有自己的一项（层号与编号）。本驱动已经按层报：
  已生效的一笔里每个编号非 0 的层一项（见上面"编号的流转"），这一条不缺报。
- 类型 18（`DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY3`）的每项是 `DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO3`，仅有层号与
  `FirstFreeFlipQueueLogEntryIndex`，没有 `PresentId`：它配硬件翻转队列与翻页日志（接口 2.9 起）。声明硬件翻转队列且本源至少一层
  有日志缓冲时报这一型，完成按日志下标比对；未声明时仍报类型 10，每项是 `DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2`（层号、`PresentId`、标志），
  见[硬件翻转队列的完成上报](../../scanout/hw-flip-queue/design.md#DSP-SCAN-HWFQ-RPT%20完成上报与中断目标)
  [SDK: d3dkmddi.h:726、:780-785、:920-924、:1082-1090、:1155-1167]。
- `gpudiag disp` 的 `mpo port0: … scanned pa 0x0 (present id 0x0)` 读的是查询那一刻层 1 的 `MpoScanId`/`MpoScanPa`。
  板上那一份是超时恢复之后取的：叠加窗口已关（`win_en 0`），复位清掉了这一层的记录，因此 0 仅说明那一刻
  层 1 不在扫，不说明没报过。被拒的 48 次从没写进窗口，没有编号可报。收下的 4 次两平面提交有没有按层报完成，未确认：
  DPC 的 `plane flip done` 行仅写开机后层 0 编号变化的前 8 次，探针之前就用完了。
- 第 3 版把一层提出来而 `Enabled` = 0（关掉这一层）的那一次，平面上也带 `PresentId`，这个编号要报，见下一节。

## 关掉的平面的编号

第 3 版把一层提出来而 `InputFlags.Enabled` = 0（关掉这一层）时，系统也给这个平面一个 `PresentId`。驱动要在
`CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2` 里把这个编号报出来，而且要与同一笔里其余各层的编号出现在同一张通知里；不报，
这次翻页就一直等不到完成，约 2 秒后按翻页队列超时进入超时恢复。

开发板实测（两屏扩展、`DeskCluster` = 3、`Mpo` = 1，两次）：

- 源 0（接端口 1）关层那一笔两个平面：层 0 `present id 625`，层 1 `enabled 0`、`present id 20013`。层 1 最后交出并报完成的
  是 20012；20013 没报，约 3 秒后 `ResetFromTimeout`，GPU 的提交全部完成。
- 源 1（接端口 0）同样：层 0 808，层 1 关掉、`present id 1334`（之前最后报的是 1333），约 2.2 秒后超时恢复。
- 两次的集合变化行都没有等待行：关层之前的翻页都报过了，系统等的是关层那一笔自己的编号。

| 事实 | 依据 |
|---|---|
| 第 3 版每个平面的 `PresentId` 是驱动用来报告这个平面的这条叠加命令完成的编号，开着与关着的平面一样 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_plane3]；[SDK: d3dkmddi.h:6497-6512] |
| 类型 10 的每一项报一个平面的翻页完成；通知列的是这次垂直同步更新了的每个平面，每个平面报它最近完成的那个 `PresentId` | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_vsync_info2]；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkargcb_notify_interrupt_data]；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] 的 "VSync interrupt structure updates" |
| 一次调用带多个平面与编号时，这些平面要在同一个垂直同步上屏，不允许一部分这一帧、其余下一帧 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/hardware-flip-queue] 的 "Cancelling interlocked flips on multiple planes" |
| dxgmms2 每收到一张类型 10 的通知，先把 10 个层的比对格子清 0，再按每项的层号写进编号；通知里没有的层，格子是 0 | dxgmms2 `VidSchiProcessIsrVSync` 的反汇编 |
| 带多平面标志的翻页项：图层位图取平面信息第一个 32 位量的低 10 位与第 10～19 位之并；位图里的每一层，翻页项记的编号非 0 时必须等于格子里的编号，编号为 0 的层跳过。一张通知要让位图里每一层都相等，这一项才完成 | dxgmms2 `VidSchiIsExpectedVSyncCookie` 的反汇编 |
| 关掉的这一层在关层那一笔的图层位图里（两段位图里的一段很可能就是"这一笔关掉的层"） | `[推断]`：位图在 dxgkrnl 建翻页项时填，没有反汇编；与上面两次开发板实测一致 |

驱动的做法（"编号的流转"第 1～3 步）：关掉的层与开着的层一样进待生效的一笔，与同一笔的层 0 一起生效、一起报出，
不另设记录。生效后这一笔一直是已生效的一笔，DPC 每张通知都报它，直到下一笔生效；下一笔没再提这一层时这一层去掉，
之后不再报。报到下一笔生效为止而不是只报一次：同一笔里合进了同一帧的两次调用时，系统的翻页队列里有两项等这一笔，
一张通知仅能完成队首一项，第二项要靠下一张通知。层一直关着、又没有新的一笔时，每张通知多一项这一层的编号；系统只比
翻页项位图里的层，多一项不影响比对。

层 0 提了而关着的那一笔采用同一个做法：层 0 没有地址可写，编号照样进这一笔，与开着的叠加层一起生效。开发板实测这种调用
出现在 `d3d11probe -dflip` 与全屏游戏里：层 0 关、`present id 984`，层 1 开、`present id 19970`。这一笔一个寄存器都没写
（叠加层也没开）时，本口 `CFG_DONE` 早已自清，下一个帧起点就生效。

限制：口关着（显示器关）时这个源没有帧起点可等，关掉的层的编号直接记成已生效，由还在出帧的口代报。

## 探针退出时的超时恢复

开发板实测（三次）：两屏扩展，叠加探针退出、叠加层被关之后约 2～3 秒一次 `CollectDbgInfo reason 0x117`、
`ResetFromTimeout: engine 1, … fence submitted N completed N`，GPU 的提交全部完成。静止时每帧仅提层 1
（`1 plane(s) in the call`，`InputFlags 0x15`，应用独立翻叠加层）；通过行按次数限频，退出前后那几次翻页没有行。
三次都是换拓扑之后同一个源上第二次关层；每个源第一次关层（短探针与单屏，共六次）都没有超时恢复，那几次的关层行
没有取回。

原因：关层那一笔给关掉的层带的编号没报（见上一节"关掉的平面的编号"）。后两次有集合变化行与 `gpudiag disp` 的
`mpo vsync` 行：编号 20013、1334 没交出也没报出，没有等待行（等待行当时不盯关掉的层）。第一次没有这些行，按同一现象
归为同一原因 `[推断]`。现在关掉的层的编号与同一笔的其余各层一起生效、一起报出。

第一次关层为什么不超时恢复，没有证据 `[推断]`：可能那一笔不是"层 0 加关掉的层 1"、系统不等层 1 的编号（例如平面数 0 的
关平面翻页）。集合变化行写平面数与每个平面的编号，下次上板能直接比。上板判据见 [testing.md](testing.md)。

## 诊断：集合变化行、等待行与 gpudiag 记录

通过行按次数限频（每源前 16 次、之后每 256 次），叠加层开与关的那一次通常没有行。下面三样只在适配器报告了多平面叠加时
记，没报时一样都没有（`RkgDispSetVidPnSourceAddressWithMultiPlaneOverlay3` 与 `RkgDispMpoVsyncWatch`，
`driver/dispout_flip.c`；`RkgDispMpoSetNote` 与 `RkgDispMpoDdiStateFill`，`driver/dispout_mpo.c`）。
关层之后 `gpudiag disp` 的 `mpo vsync` 行里，这一层 `handed over` 的是关层那一笔给它的编号，报出后写 `reported`。

1. 集合变化行（`I`，每次都写、不限频）：第 3 版翻页收下之后，本源驱动记录里开着的叠加层变了（开或关）就写一条。
   开着的判据是 `RkgDispCalcMpoSetOpen`：待生效的一笔提了这一层时按它开没开，没提时按已生效的一笔（编号或地址非 0
   且没关掉）。DIRQL 记进日志环，
   由 DPC 写出：

   ```text
   disp.mpo: flip3 source <N> set #<n> (Mpo <K>): overlay layers 0x<调用前> -> 0x<调用后>, <P> plane(s) in the call,
   port <口>, status 0x00000000; layer <L> closed, <编号>
   ```

   关掉的每一层一段。`<编号>` 是 `close present id <id> pending (reported with the same commit once it takes effect)`
   （这一笔给关掉的平面带的编号），没有时是 `no close present id (dropped once the close takes effect)`。之后每个平面一行，格式同通过行，`set #<n>` 代替 `pass #<n>`，带层号、是否开着与 `present id`。
   位 0 = 层 1、位 1 = 层 2。
2. 等待行（`W`）：第 3 版翻页收下时按（源，层号）记下开着的平面的编号与时刻（`MpoAccId`、`MpoAccT`，每次覆盖成最新
   一次），关掉的层（叠加层与层 0）同样记它这一笔的编号；DPC 每填一张通知，记下各层报出过的最近一个非 0 编号（`MpoDoneId`）。收下的编号
   不等于报出的编号、已过 500 ms，就写一行，判据是 `RkgDispCalcMpoWaitLate`。同一个编号仅写一次，同一源两行至少隔 1 秒：

   ```text
   disp.mpo: source <N> layer <L> present id <id> was handed over <ms> ms ago and is not reported yet; last reported on
   this layer <id>, last report <类型> (layer 0 <id>, layer 1 <id>, layer 2 <id>); driver record pending <id|-> (commit
   tag <n>, published <n>) scanned <id> (wait line #<n>)
   ```

   `driver record` 是这一层驱动的记录：待生效的一笔里这一层的编号（没提这一层时是 `-`，关掉的层后面加 `closed`）、
   待生效那一笔的写组序号与本源已发布的序号（写组序号大于已发布的序号时 DDI 正在执行；不大于而一直不生效时，需要确认的
   口的 `CFG_DONE` 没有在这一笔之后自清），以及已生效的一笔里这一层的编号。
   系统约 2 秒等不到完成就进超时恢复，这一行比超时恢复早约 1.5 秒。
3. `gpudiag disp` 的 `mpo vsync source <N>` 行：0xE03 末尾 `RKG_DISP_MPO_DDI_STATE` 第 2 版追加的每源记录（`Now` 与
   `Vsync[2]`，整块从 104 字节变成 352 字节，出参共 888 字节）。一行写最近一张通知的类型、时刻与各层编号，编号上一次
   变的时刻，各层收下的最新编号与时刻、报没报出，以及本源写过的等待行数。时刻与内核日志行首同一个钟，工具按日志的写法
   打秒，再按填这一块的时刻计算"多久以前"。第 1 版驱动仅写到 640 字节，工具打 `not reported`。

- 收下的一侧在中断同步里先写时刻再写编号；DPC 先读编号、再读时刻、再读一次编号，两次相同才用。读到的时刻只会比编号
  那一次晚，最坏晚一帧写等待行，不会早写。`MpoDoneId`、`MpoWarnedId`、`MpoWaitLogT` 仅 DPC 读写。
- 仅给 640 字节缓冲的老 `gpudiag` 无法获得第 2 版这一块（驱动按 `sizeof` 判缓冲，出参报 536），`mpo check` 与 `mpo caps`
  两行也跟着不打；随驱动包发的 `gpudiag` 给 888 字节。

## 并发与 IRQL

- 两份记录只在中断同步里写：设扫描地址的 DDI 在 DIRQL 的中断同步里进来，ISR 本身在里面；设扫描地址在 PASSIVE 来的那几次
  （模式切换）与 PASSIVE 的关窗经 `RkgDispMpoRecSync` 用 `RkgDxgkSynchronize` 进中断同步，撤回与复位同样经中断同步。
  ISR 读到的待生效的一笔因此是完整的，不会读到一次调用写了一半的组合。中断没有连上时没有并发的 ISR，直接写。
- 写组序号先于寄存器之外的一切：一笔的第一层打上 `MpoCommitSeq` + 1，DDI 返回前才发布；ISR 先读发布序号、再读
  `CFG_DONE`，本口位已清时，读到的序号及以前的写组（寄存器与 `CFG_DONE` 都在发布之前写完）都已进了硬件。
- 生效之后待生效的一笔清空、写组序号清 0；下一次调用重新打标。
- DPC 不在中断同步里：已生效的一笔按序号锁 `MpoScanGen` 读（写方前后各加 1，奇数 = 正在写），前后两次读到同一个偶数
  才用；ISR 一直在改时最多读四遍，读不到就用最后一遍，最坏这一张通知比不上，下一个垂直同步再报，翻页晚完成一帧。
- 64 位的编号一律用 `Interlocked*64` 访问。ISR 不拿锁、不分配、不写日志（`RkgDispIsrSource`，`driver/dispout_irq.c`）。
- `RkgDispVsyncFill` 在 DPC（DISPATCH）里调用，可以写日志。日志用的两项仅 DPC 读写，DPC 万一并发，
  最多多写或少写一行。
- 调用方给 `RkgDispVsyncFill` 的通知缓冲按 `RKG_DISP_MPO_MAX_PLANES` 项开（`dispout_irq.c` 两处都是数组）：
  填几项由纯函数按常量 `RKG_DISP_MPO_MAX_PLANES`（3）定，最多三项。`RkgDispVsyncFill` 的 `In.MaxPlanes` 也给
  这个常量，不取适配器报的 `MaxOverlayPlanes`：`qai.c` 报的 `MpoMax` 与它同值（池的平面数只有 1～3，且仅在
  开关非 0 且不低于 2 时上报）（`driver/qai.c`；`RkgDispMpoPoolPlanes`，`driver/dispout_mpo.c`）。

## 依赖

- 依赖[多平面翻页](../plane-flip/design.md)（`DSP-MPO-FLIP`）：它的写点把各层的编号与 MST 记进待生效的一笔。
- 依赖[垂直同步](../../scanout/vsync/design.md)（`DSP-SCAN-VSYNC`）：各口的帧起点中断与 `CRTC_VSYNC` 的目标号规则。
- 依赖[能力与配置核对](../caps-check/design.md)（`DSP-MPO-CHECK`）：`MpoCapsOn` 决定能不能改报带 PresentId 的通知。
- 被依赖：系统的翻页队列。通知报错类型或报错编号时，带多平面标志的翻页永远不完成。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 未声明硬件翻转队列时报类型 10（`…_OVERLAY2`）；声明后本源至少一层有日志缓冲时报类型 18（`…_OVERLAY3`），并受中断目标控制 | 第 3 版设扫描地址给的就是 `PresentId`，类型 10 仅比编号；类型 18 的每层只比日志下标 | 类型 7 要逐层比地址与平面属性，驱动要另存一份属性；声明后仍只报类型 10：系统要按日志下标完成这一笔 | [SDK: d3dkmddi.h:738-785、:920-924、:1082-1090]；dxgmms2 `VidSchiIsExpectedVSyncCookie` |
| 按"适配器报告了多平面叠加"决定能否改报 | 仅这时系统才给翻页项带多平面标志；开关 `Mpo` 为 0 时上报与改动前逐位相同 | 仅看开关 `Mpo`：开关非 0 而池不足两个平面时不报能力，系统发的是普通翻页 | `driver/qai.c` |
| 等确认的是普通翻页时按地址报 | 普通翻页项不带多平面标志，类型 10 会按全部图层比编号，可能拿上一帧的编号把它提前完成 | 一律按编号报 | dxgmms2 `VidSchiIsExpectedVSyncCookie` 的反汇编 `[推断]` |
| 各层编号与层 0 地址按一笔提交记账、整笔生效 | 编号代表"这一帧已上屏"，写进寄存器不等于已生效；系统按图层位图逐层比，一张通知里位图各层要同时相等 | 翻页本体一写就记成已扫：新一帧在下一个帧起点才生效，提前完成会让 dwm 改写还在扫的缓冲；各层各自确认：关掉的层、层 0 关着、同一帧两次调用各要一种特例，且各层可能在不同的帧报出 | `RkgDispMpoLatch`；`RkgDispCalcMpoSetLatch` |
| 已生效的一笔里编号非 0 的层各报一项 | 两平面的翻页项按两张图层比编号，少报一层就有一层永远等不到；关掉的层在关层那一笔的位图里 | 仅报图层 0：两平面的翻页永远完不成；按每源平面数报满两项：没开过的层没有编号，报 0 没有意义 | dxgmms2 `VidSchiProcessIsrVSync` 的反汇编；`RkgDispCalcMpoVsyncPlanes` |
| 生效按"整笔写组 + 本口 `CFG_DONE` 位自清"判，复制时两个口都要自清 | 同一缓冲连续两次呈现时 MST 读回分不出新旧一笔；参考就按 `CFG_DONE` 位判 | 读窗口的 MST 与 `WIN_EN` 与待确认的值比；层 0 按读回地址逐口比（复制时另一个口留着上一次的读回地址，同一缓冲再呈现时提前确认） | `RkgDispIsrSource`、`RkgDispCalcFlipConfirmed`、`RkgDispMpoPend`、`RkgDispMpoPublish` |
| 关掉的层的编号随同一笔报，直到下一笔生效 | 同一笔里合进了同一帧的两次调用时，系统队列里有两项等这一笔，一张通知只能完成队首一项；系统只比位图里的层，多报一项不影响比对 | 只报一次：第二项等不到；关层之后一直报：与"更新了的平面"不符，且层再开时要另清；关层那一笔不记编号：开发板实测两次超时恢复 | 本文件"关掉的平面的编号"一节 |
| 类型判据仍看图层 0 的编号 | 各层的编号来自同一笔，图层 0 有编号时叠加层要么也在、要么这一层没有 | 把每层的编号都放进判据：判据要多三个入参，而结论与现在相同 | `RkgDispCalcVsyncKind` |
