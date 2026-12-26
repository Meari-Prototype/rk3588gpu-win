# 翻页的设计

本文件写核对的顺序、两条写路径、生效确认与并发规则。寄存器与地址约束见 [platform.md](platform.md)。

## 一次翻页做什么

1. 收起手参数：源号、段号、段内地址。
2. 按源的目标位图定要写的口（见下一节），核这些口是否就绪。
3. 核对段号：未就绪与就绪之后都是光圈段（1）。未就绪时把段地址换成物理地址，就绪时
   段地址就是 IOVA、只按光圈核对，并另核首页与末页的表项不是哑页；两者都记下用到的口径。
4. 核对该写：提交模式、地址本身，以及整面在光圈段内（未就绪或就绪），共三关。
5. 每个要写的口按本口桌面窗口的描述与这块缓冲选写法：配得上就写整张窗口表，配不上就不写这个口
   （见"桌面窗口：一份描述、一个写点"，两个口相同）。
6. 经写点写本口的桌面窗口：整张表（几何取描述，布局、格式与行距取这块缓冲）与地址同一笔 `CFG_DONE`；窗口不归
   本驱动描述时只写地址（见"AFBC 布局的判定"）。提供像素给本口的源被系统置为不可见时，整张表仍按原样写，桌面窗口的使能位写 0（`RkgDispCalcWinTableHide`）；
   这一笔带的叠加平面不写寄存器，编号直接记成已扫（规则见[VidPn 与模式枚举的设计 › 源可见性](../../topology/vidpn/design.md#源可见性)）。
7. 记待确认地址，等本口垂直同步中断读回确认；要写的口都不写时，直接记成已扫。
8. 写完地址与 `CFG_DONE` 之后，对本源接的每个目标各判一次帧长引擎：带 `FlipImmediateNoTearing` 时按当前行结束这一帧的前肩，带呈现时长时固定帧长，否则退出可变模式。第 3 版的立即执行与硬件翻转队列的回放都经过同一处，见[可变刷新率的设计](../vrr/design.md#DSP-SCAN-VRR-FLIP%20不撕裂立即翻页与退出)。

## 源的目标位图在哪几步建立

翻页写哪几个口，由下面四步决定。提交的 `PathPowerTransition` 标志（日志里的 `ptrans`）只进日志，不进任何一步。

1. 建上下文：`RkgDispCreate` 把三个目标的 `Tgt[].Feed` 记成 `RKG_DISP_FEED_NONE`，
   `Src[].TargetMask` 为 0。源号 0 是有效值，不能靠分配时的清零表示"没有"。
2. 提交：`CommitVidPn` 按路径记各源的 `TargetMask`，再由它重建 `Tgt[].Feed`；同一个源接两个目标就是复制。
3. 翻页：`RkgDispCalcFlipWriteTargets` 按 `TargetMask` 与就绪位图定口：源接几个目标就写几个口，复制时目标 1 也写，
   接目标 2 时另外写 CLUSTER0（见"目标 2（DP）的翻页"）。
   就绪的口才写：位图里有口而一个都不就绪时按"前置核对"拒绝，至少一个就绪时只写就绪的口，不拒绝（拔线到
   系统重新提交之间、点亮失败期间，另一个口仍然翻页）。位图为 0 时不写、返回成功，记一行 `flip ignored`。
   位图的 bit2 是目标 2（DP）：源 2 的目标位图只有它；源 0/1 接目标 2 时位图也含 bit2。两种情形的翻页都写
   CLUSTER0 并按 VP0 的帧起点确认，见"目标 2（DP）的翻页"。
4. 确认按口：每个口读回自己的窗口地址，需要确认的口都读回 `PendingPa` 时翻页才生效（规则见
   [复制模式 › 翻页](../../hdmi/clone-mode/design.md#翻页)）。目标 2 的确认用 VP0 的 `CFG_DONE` 位。

目标 1 的图层绑定要等源有了与最新一次提交同号的地址。以下三处各补一次，已绑时是空操作：

- 慢路径确认之后。
- PASSIVE 的每帧翻页之后。
- 源变可见时。

## 前置核对

按下面的顺序判断，先失败的先返回。前 11 条只读状态，一条都不访问寄存器。第 5～12 条的拒绝仍然报完成（见
"拒绝之后"）。

| 顺序 | 条件 | 结果 |
|---|---|---|
| 1 | 适配器或参数为空 | `STATUS_INVALID_PARAMETER`（不是翻转的拒绝：没有可读的入参） |
| 2 | 没有显示上下文，或 `GpuDisplay` 已改成 0 | `STATUS_NOT_IMPLEMENTED`（开关要求驱动不改任何记录） |
| 3 | 源号 ≥ 3 | 拒绝：`source out of range`，仍回 `STATUS_INVALID_PARAMETER`（没有源记录可写） |
| 4 | 要写的口为 0，且目标 2 也不由本源提供像素（源不在拓扑里） | 不写，返回 `STATUS_SUCCESS`，记 `flip ignored`（不登记、不报） |
| 5 | 位图里有口而一个都不就绪（端口 0 看接管读回的地址可用性，端口 1 看点亮） | 拒绝：`port 0 was not taken over` / `port 1 is not lit yet`（原因串不变）。位图里至少一个口就绪时或目标 2 由本源提供像素且已点亮时不拒绝，只写就绪的口与 CLUSTER0 |
| 6 | 段号不是光圈段（段 1） | 拒绝：`primary segment is not the aperture segment (1)` |
| 7 | 光圈段不可用（未就绪或段表未建） | 拒绝：`scanout segment is not present` |
| 8 | 按提交模式计算出的整面长度是 0 | 拒绝：模式的几何或行距不可用 |
| 9 | 提交模式不能直接扫描 | 拒绝：格式、行距或尺寸不兼容 |
| 10 | 段地址核对失败：`RkgDispCalcApCheck` 判出段内偏移口径（2）、整面越过光圈尾、地址不按页对齐，`RkgVopMmuScanCheck` 判出首页或末页是哑页，或表未建 | 拒绝：`surface is outside the aperture segment` / `segment address is the segment-offset form (2): below the aperture base` / `the first or last page table entry is a dummy page (that page is not mapped for display)` |
| 11 | 纯函数核对失败 | 拒绝：按返回的原因码 |
| 12 | 写点拒绝了两笔写 | 拒绝：`base write rejected` |
| 13 | 开关 `FlipRejectOnce` 为 1（或其它不是 2、3 的非 0 值）且是设备启动后的第一笔翻转 | 拒绝：`primary segment is not the scanout segment (2) (FlipRejectOnce)`（上板复现用） |

- 第 4 条的口按源的目标位图与就绪位图定，见上一节。
- 第 4 条的目标 2 还要已点亮（`DpAppliedValid` 非 0）：目标 2 由本源提供像素但未点亮时同样落在这里，不写窗口、不拒绝，
  记 `flip ignored`。
- 第 5 条看的是口的就绪状态，不是当前地址：端口 0 看接管时读回的 `FwScanPa`，端口 1 看点亮状态。拒绝按位图里
  第一个不就绪的口给原因（端口 0 先看），与改动前相同的两种原因串。
- 第 12 条发生在写点内部：64 位入口先核 4 GiB，再交给只认 32 位参数的写函数。
- 第 13 条在源记录建立之后、按目标位图选口之前判，比较交换保证只拒这一笔；开关不设时只多读一次字段。
- 值为 2、3 时第 13 条不命中，命中点改在写点之前：2 在每帧路径按"写点拒绝"处理，3 在慢路径按超时处理，见
  "拒绝之后"的两行。

## 地址换算与整面核对

`vop_mmu` 未就绪时按光圈段与物理地址核对：

- 换算的长度参数用整面字节数，因此光圈段内与 4 GiB 两条一起核。
- 只认含段基址的口径：段描述符的 `BaseAddress` 是光圈段的物理基址，系统给的段地址以它为基准。段内偏移的数值
  换不过、按拒绝处理（原因与光圈段的基址要求见
  [光圈段与 `vop_mmu` 映射的地址换算](../../../kmd/memory/scanout-segment/design.md#渲染页表的页表项对光圈页的换算)）。
- 换算后再按提交模式核页对齐与光圈段内。
- 两处都核光圈段内不重复：换算只认段的大小，不知道 VOP2 的地址约束 `[推断]`。
- 核对的判定顺序固定：先模式，再地址，最后光圈段内。
- 顺序固定是为了报出最该修的那一条：模式不对时地址再合法也扫描不了 `[推断]`。

`vop_mmu` 就绪之后扫描缓冲放在光圈段（第 1 段）的 IOVA 空间，段地址就是 IOVA，没有物理地址可换算，核对换成
`RkgDispCalcApCheck`（`driver/dispout_calc.c`）：

- 段号必须是 1；光圈段之外的段不参与。
- 地址必须按页对齐，且 `[地址, 地址 + 整面长度)` 落在 `[B, B + 1 GiB)` 内，`B` 是段描述符报的光圈 IOVA 基址。
  入口先按提交模式的几何做早期核对；读到分配记录之后，写硬件前的权威长度按分配记录的宽高、行距与布局重算
  （线性仍是 `(高 − 1) × 行距 + 宽 × 4`，AFBC 是头表加数据区的总长），再核一次光圈边界与首页/末页。记录读不到时
  才退回提交模式、线性。模式切换不因分配不兼容而降级，这道按分配尺寸的复核不能省。
- 地址小于光圈基址时按段内偏移口径（2）拒绝：光圈基址不小于光圈长度，两种口径的数值区间不重叠，这种数值
  只可能是段内偏移。
- 首页与末页的表项由 `RkgVopMmuScanCheck`（`driver/vopmmu.c`）核对：两个 32 位对齐的表项必须有效，且不指向
  驱动哑页或 VidMm 给的 `DummyPage`（记两个不同的值：第一个与最新的一个，见[光圈段与 `vop_mmu` 映射的设计 › VidMm 的哑页记两个](../../../kmd/memory/scanout-segment/design.md#vidmm-的哑页记两个)）。撤下之后表项指向哑页，这时写扫描地址会扫到哑页内容，
  同样拒绝。它不拿锁、不分配、不写日志，DIRQL 上也可以调；表项可能正被 MAP/UNMAP 改，读到旧值或新值都是
  撤下前的哑页或新页（报告第 4.7 节）。
- 拒绝时写对象、字段与取值（源、段号、地址、长度、光圈基址与长度），三种原因（段号不是 1、不在光圈/口径 2、
  首页或末页是哑页）各只写第一次，之后只计数。

立体主表面只按线性扫描：左视图在分配起点，右视图按 `RightOffset` 由借来的第一个叠加窗口同扫，两窗同一组影子寄存器、同一笔 `CFG_DONE`；规则见[立体 3D](../../topology/stereo/design.md)。

## AFBC 布局的判定

桌面窗口扫的缓冲可能是线性，也可能是 AFBC（16×16、SPARSE、YTR）。翻页按分配记录里的布局
（`RKG_DISP_FLIP_ALLOC.Layout`：0 = 线性、1 = AFBC）与提交模式、本口桌面窗口一起判四处：

- 整面长度：线性按 `(高 − 1) × 行距 + 宽 × 4`；AFBC 取分配的总长（头长向 128 字节对齐后的数据区偏移加
  Wb × Hb × 1 KiB，Wb = ⌈宽 ÷ 16⌉、Hb = ⌈高 ÷ 16⌉），不按行距 × 高。1920×1080 时线性是 8 294 400 字节、
  AFBC 是 8 486 400 字节；1366×768 的 AFBC 是 4 293 120 字节。`RkgDispCalcFlipSpanLayout` 按布局给这一个数。
- 行距核对：线性要求分配的行距等于提交模式的行距；AFBC 要求分配的行距等于 Wb × 64，不与提交模式的行距比
  （提交模式按 256 字节对齐，宽不是 64 的倍数时两者不同：1366 宽在 AFBC 是 5504、提交模式是 5632）。宽、高与
  格式照旧要相等。`RkgDispCalcDirectFlipAlloc` 按 `RkgDispCalcFlipAllocPitch` 取的该有行距来比。
- 只写地址的写清单：线性一笔（本口桌面的 `YRGB_MST`）；AFBC 两笔，MST 之后写本窗口的 `AFBCD_HDR_PTR`（Cluster 块
  +0x58），值与 MST 相同；本口 `CFG_DONE` 由发出的一方补在最后。`RkgDispCalcBaseWriteTableLayout` 给清单（含提交位），
  AFBC 只认 CLUSTER1/CLUSTER2 桌面（Esmart 窗口没有解码器的这两个寄存器）。只写地址只用于窗口不归本驱动描述的情形，
  见"桌面窗口：一份描述、一个写点"。
- 整张表：AFBC 是 `RkgDispCalcMpoClusterAfbcWrites` 的 20 笔，本帧地址写进 `WIN_YRGB_MST` 与 `AFBCD_HDR_PTR`；线性在
  Cluster 桌面是 `RkgDispCalcMpoClusterOpenWrites` 的 13 笔，在 Esmart 桌面是 `RkgDispCalcLayerWindowWrites` 的 11 笔。
  几何取窗口描述，行距取这块缓冲自己的行距（线性表写进 `WIN_VIR`；AFBC 表按 Wb × 16 字写），使能笔在最后，与本帧地址
  同一笔 `CFG_DONE`。整张表每帧都写，布局与格式的变化（线性进 AFBC、AFBC 退回线性、8 位与 10 位互换）随表写，
  不另作切换判定。
- 每口记"当前布局与格式"（`Disp->Desk.DeskState[Port]`，低 16 位布局、高 16 位格式）：写成之后用
  `InterlockedExchange` 写，蓝屏路径读它决定要不要退回线性，恢复写回上一次地址时按它选清单。
  记录为 0 表示未记录，按线性 ARGB8888 处理。图层绑定、第一个口换窗与按快照写回重开窗口之后，记录写成
  "线性、ARGB8888"（格式 21）。
- 每口第一次切到 AFBC、第一次切回线性各写一行（端口、格式、路径与结果），之后只计数。

## 两条写路径

| 条件 | 路径 | 上下文 | 写后行为 |
|---|---|---|---|
| `ContextCount` 非 0，或 IRQL 不是 PASSIVE | `RkgDispIssueDeskTable`（整张表）或 `RkgDispIssueBaseLayout`（只写地址） | DISPATCH 或 DIRQL | 只写、不等 |
| `ContextCount` 为 0 且 IRQL 是 PASSIVE | `RkgDispSwitchDesk`（按 `How` 写整张表或只写地址） | PASSIVE | 轮询 MST 读回；整张表超时关窗口，只写地址超时回写旧地址 |

- 两个口经过同一条路径，写法由下一节的选写法定。
- 两条路径的记账不同：慢路径成功时立即清 `PendingPa`、置 `ScanPa`。
- 每帧路径只置 `PendingPa`，`ScanPa` 等本口中断确认；两个口的 `FS_FIELD` 都在点亮后打开，因此两个口的每帧翻页都
  由本口的 ISR 确认。
- 慢路径（`RkgDispSwitchDesk`）经 `RkgDispVop2Settle` 发出：写组与本口 `CFG_DONE` 在中断同步里一起写（与 DIRQL 的翻页
  和 ISR 串行），再在 PASSIVE 上每 5 ms 读一次 MST、100 ms 预算，读到等于新地址为确认。驱动里所有慢路径的写组
  （桌面与光标绑定、撤回、图层池、换窗、停机交回的使能位）都经这一个函数写、提交、等、读回。
- 整张表超时之后关窗口（只清使能位，`RkgDispDeskClose`），不回写旧地址：新表的格式、行距与几何已进影子寄存器，
  只回写地址会让窗口按新表读旧缓冲（AFBC 表读线性缓冲、或新几何比旧缓冲长时越界读）。整张表每帧都写使能位，
  下一笔配得上描述的翻页把窗口重新打开。拒绝原因是 `port N window table timed out, the desktop window is closed`。
- 只写地址超时之后按同一布局写回写之前的地址并确认：窗口寄存器没有换过，旧地址配旧窗口。`RollbackOk` 说明回写
  是否也确认了。
- `ContextCount` 为 0 却不在 PASSIVE 时退回每帧路径，原因是 `KeDelayExecutionThread` 在 DISPATCH 会蓝屏。
- 翻页之外重写桌面窗口（休眠恢复、显示器唤醒，`RkgDispDeskRewrite`）用同一个判定与同一个慢路径写点：缓冲取这个源
  最近一次翻页记下的主表面（`RKG_DISP.Flip.MainBuf`，翻页在写硬件或只记地址之前记下，降级与配不上描述的那几笔不记），
  整张表、只写地址或不写与翻页的结论相同。写固件帧缓冲（`RkgDispSwitchScanBase`）一律按线性。
- 交回固件（`RkgDispPostStopAndRelease`）与显示器电源路径（`RkgDispPowerScan`）不带分配记录，一律按线性写；
  交回时窗口由 `RkgDispStop` 换回 ESMART2，电源路径重绑桌面时窗口按线性重开。

## 桌面窗口：一份描述、一个写点

两个口的桌面窗口各有一份描述，翻页是它唯一的写点。参考的平面更新每次按帧缓冲与平面状态写整份窗口寄存器，
再由 CRTC 的一笔 `cfg_done` 提交 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490、2014-2039]；
WDDM 的提交（`CommitVidPn`）与新主表面的翻页分两次到达：描述先记下，再由后到的翻页写。

- 第一个口的描述（`RKG_DISP` 的 `Port0Want` 一节）：窗口几何（源宽高、行距、本口有效区与缩放计划，`Port0Geom` 与
  `DeskGeom[0]` 各一份，打包的源宽高与行距在 `Port0Win`）、所属提交号 `Port0WantSeq`（0 = 不限）、是否已写成
  `Port0WantDone`、记下的时刻 `Port0WantQpc` 与最近一笔不写它的原因 `Port0WantWhy`。谁记描述（`RkgDispPort0DeskWant`，
  PASSIVE、持 `Disp->Lock`）：
  - 换模式第 6 步：先关窗口，再按新几何记描述，提交号取输出到目标 0 的源当前的提交号；
  - 时序不变、只换窗口的提交：只记描述，不写寄存器，窗口仍按旧几何扫旧缓冲；
  - 取快照与按快照写回：描述按读回的固件窗口 1:1，提交号 0，记成已写；
  - 显示器关着时的提交：描述清空（窗口不知道），唤醒按记下的模式重做换模式。
- 第二个口的描述（`RKG_DISP` 的 `Port1.Port1Win` 一节）：窗口几何（`Port1Geom` 与 `DeskGeom[1]` 各一份，打包的源宽高与行距
  在 `Port1Win`）与所属提交号 `Port1WantSeq`。提交 VidPn 时记（`dispout_vidpn.c` 的 `RkgDispPort1DeskWant`，PASSIVE、
  持 `Disp->Lock`），几何按本源的提交模式、路径缩放与本口的生效模式算，见下面"第二个口的描述与绑定"一节。翻页只在
  `Port1LayerBound` = 1 时用它。
- 每一笔翻页的写法由纯函数 `RkgDispCalcDeskFlipPlan` 定（两个口同一个判定；输入是描述与这块缓冲的布局、宽高、行距、
  长度与桌面窗口类别），驱动侧的包装是 `dispout_flip.c` 的 `RkgDispFlipDeskPlan`：

| 结论 | 条件 | 翻页做什么 |
|---|---|---|
| `TABLE` | 缓冲属于描述所属的提交或更晚；宽高等于描述的源宽高；线性时行距不小于宽 × 4 且行距 × 高不超过长度；AFBC 时有长度且桌面窗口是 Cluster | 写整张窗口表（`RkgDispIssueDeskTable` 或慢路径的 `RkgDispSwitchDesk`），与地址同一笔 `CFG_DONE`，写成后第一个口记"已写"；描述不因这一笔改动 |
| `HOLD` | 上面任一项不成立；或布局值不是线性与 AFBC | 不写本口，窗口保持原样；所有要写的口都不写时这一笔的地址记成已扫、仍然报完成，目标 2 也不写，计一次降级并写一行整笔的原因；每口每种原因第一次写一行 `port N window not written (原因)`，第一个口的原因另记进 `Port0WantWhy` |
| `ADDR` | 窗口不知道（第一个口开关 `FirstPortModeset` 为 0、窗口一直是固件的，或接管时没读到窗口；第二个口的桌面未绑定），线性缓冲 | 只写扫描地址 |

- 整张表的行距取这块缓冲自己的行距：缓冲行距与描述不同（模式切换那一次送来的分配与提交模式不同、换模式失败写回之后
  窗口是快照的行距等）时，表的 `VIR` 跟着缓冲写，画面不斜；缓冲按自己的行距装不下窗口时判 `HOLD`（原因 short），
  不越界读。
- 整张表也写使能位：换模式第 6 步关掉的窗口、慢路径超时关掉的窗口都由下一笔配得上的翻页重开。向本口提供像素的源不可见时
  表按原样写、使能位写 0（`RkgDispCalcWinTableHide`）。
- 不按 `Flags.ModeChange` 判：第 3 版设扫描地址没有模式切换字段，开发板上重启 GPU 设备之后桌面翻页全部走第 3 版；
  判据只看提交号与缓冲本身。
- 提交失败回滚记录时，提交号按提交前的值核对：`RKG_DISP_COMMIT_PREV` 另存每个源提交前的 `CommitSeq`，`RkgDispCommitPrevRestore` 用它作比较值改记三处——`ScanSeq`、`PendingSeq` 与主表面记录的 `MainBuf[].Seq`。`CommitSeq` 本身留在新号上，编号只增不减。主表面记录的 Seq 只在这一个 32 位字段上做 CAS，不改记录里的地址、长度、布局与几何，因此不需要与其余字段同一次 `MainBufGen` 一致读配对。
- 第一个口的描述记下 2 秒之后仍没写成时写一行 'W'（`port 0 window description … not written after … ms`），带最近一笔
  不写它的原因；每份描述只写一次，不改状态。这一行挂在第一个口的垂直同步上报里（`RkgDispVsyncFill`）：换模式与翻页
  都可能很久不来，垂直同步一直在来。
- 窗口关着时这个口是背景色：蓝屏画面画进源的 `ScanPa`，这段时间看不到；硬件光标是另一个窗口，仍然显示。
- DIRQL 上也能判断：描述的各项用 `Interlocked*` 读，几何按 `DeskGeomSeq` 的序号保护读，判定是纯函数，不拿锁、
  不分配，守计划的 DIRQL 规则。主机单测在 `D138 port0 flip plan`（开发板实测的 1280×720、1920×1080 AFBC 与 4K60
  线性主表面）、`D140 port1 flip plan`（开发板实测的第二个口 720×480 行距 3072、1920×1080 缩放到 3840×2160）与
  `D128 port1 window description`（第二个口描述的提交号与开机的两次提交）。

## 第二个口的描述与绑定

第二个口与第一个口同一个做法：提交时记描述，翻页消费。

- 记描述的时机：提交 VidPn 对第二个口做完硬件动作之后（时序没变；或换模式成功），目标模式没 pin、只记源的提交，
  显示器关着、只记模式的提交，以及提交失败换回提交前模式之后。几何不可行（没有生效模式、缩放不可行、整面不够）时
  写一行 `disp.mode: port 1 window description (<场合>): … ; the description is not changed`，描述保持原样：窗口仍只收
  宽高等于旧描述的缓冲，不会按旧几何扫描一块更小的新缓冲。
- 绑定（`RkgDispPort1Bind`）只在第二个口点亮之后、窗口未绑定时做：换模式与唤醒都会解绑窗口。它要描述属于本源当前的提交、
  并且有同号提交的扫描地址，然后写层序、port mux、混合器、`bg_dly` 与 pre-scan，并按描述与这个地址打开窗口，与本口
  `CFG_DONE` 一个写组（`RkgDispLayerBindGeom`）。这几项要在 PASSIVE 写、等 port mux 生效，因此不放进翻页。已绑时绑定
  什么都不写；调用点是提交、PASSIVE 的翻页（每帧路径与模式切换）、可见性与唤醒的绑定一步。
- 已绑、时序不变、只换几何的提交（例如复制切到 4K 目标、缩放方式变了）：提交只记描述，窗口仍按旧几何扫旧缓冲；
  送来这次提交、宽高等于新描述的缓冲时，翻页把整张窗口表与地址写进同一笔 `CFG_DONE`（模式切换走慢路径
  `RkgDispSwitchDesk`，每帧走 `RkgDispIssueDeskTable`），不先关窗口。
- 开发板实测的开机顺序：系统先按源 0 3840×2160（行距 15360）提交，约 6 秒后按 1920×1080（行距 7680）缩放到 3840×2160
  再提交；第二次提交之后的第一笔模式切换仍送来 3840×2160 的旧主表面。描述此时已是 1920×1080，这一笔判 `HOLD`
  （原因 size），地址记成已扫、仍然报完成；之后 1920×1080 的新主表面判 `TABLE`。更早提交的翻页判 `HOLD`（原因 seq）。
  主机单测在 `D128 port1 window description`。

## 整卡复位之后桌面窗口的重开

整卡复位（`DxgkDdiResetFromTimeout`）在返回之前关掉扫描光圈段缓冲的窗口（`driver/dispout_core.c` 的
`RkgDispTdrScanStop`，见[光圈段 › 关窗锁存先于撤下映射与 UNMAP 在扫核对](../../../kmd/memory/scanout-segment/design.md#关窗锁存先于撤下映射与-unmap-在扫核对)）。
关掉的桌面窗口由复位之后这个口的第一笔翻页重开，不依赖系统再调 `SetVidPnSourceVisibility(TRUE)`：

- WDK 写明复位时系统逐出显存里的全部分配、复位之后重画桌面：原文 "The video memory manager … purges all allocations
  from video memory. … The graphics stack takes the final actions and restores the desktop to the responsive state" 与
  "This flicker results when the OS resets some portions of the graphics stack, which causes a screen redraw"
  `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/timeout-detection-and-recovery.md:55、57]`。
  两次超时恢复 DDI 与可见性 DDI 的说明页都没有写复位之后系统会再调可见性
  `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_resetfromtimeout.md、nc-d3dkmddi-dxgkddi_restartfromtimeout.md、nc-d3dkmddi-dxgkddi_setvidpnsourcevisibility.md]`。
- 复位之后窗口地址寄存器与翻页记下的主表面（`RKG_DISP.Flip.MainBuf`）都是复位前的地址，系统已撤下它的映射。只写使能位
  就是在撤了映射的地址上扫描。系统重画桌面送来的新翻页是第一个有效地址的时刻。
- 不在 `DxgkDdiRestartFromTimeout` 里按复位前的可见状态开窗：那时地址寄存器里仍是旧地址。

规则（复位关窗标记 `RKG_DISP.Reset.TdrDeskHold` 按目标号每个目标一份：下标 0、1 是两个 HDMI 口，2 是目标 2；判定是纯函数
`RkgDispCalcDeskEnPlan`，各路径经 `RkgDispDeskEnTake` / `RkgDispDeskEnDone` 按目标号读改标记）：

- `RkgDispTdrScanStop` 越过显示 IOMMU 就绪的核对之后，把三个目标的标记都置成 `OLD`，不只是这一次关了窗口的目标：关着的
  窗口（显示器关着、源不可见、Cluster 域关着、目标 2 没点亮）与留着扫描固件画面的窗口，翻页记下的主表面同样是复位前的
  地址，唤醒、恢复与目标 2 点亮的重写会把窗口开到那里。复位之后的翻页本来就写新地址，多置标记不会多关一个窗口。
- 翻页写本口（只写地址与整张表两支、慢路径与每帧两条路）：标记置着时在写新地址的同一笔 `CFG_DONE` 里按可见状态写
  使能位（源可见写 1，不可见写 0），两个标记（复位关窗、多平面全关）都清。
  - 每帧路径的只写地址一支把使能笔写进影子寄存器，再写地址与本口 `CFG_DONE`（与多平面全关标记的写法相同）；写地址
    那一笔若被拒，使能笔改回 0 再补发 `CFG_DONE`。
  - 慢路径的只写地址一支在地址读回确认之后经中断同步开窗（`RkgDispDeskOpen`）或关窗。不先把使能笔写进影子寄存器
    再等写地址那一笔：DIRQL 的翻页或 ISR 可能在两笔之间发 `CFG_DONE`，窗口会在旧地址上打开。
  - 整张表一支的使能位本来按可见状态写（`RkgDispCalcWinTableHide`），只清标记。
  - 第二个口没绑桌面时翻页只写地址、不写使能位，标记改为 `RECORDED`，窗口由随后的绑定按这个地址打开。
- 翻页只记地址、不写本口（口关着、显示引擎复位中）：标记从 `OLD` 改为 `RECORDED`。主表面记录与待生效的地址已是这一笔的。
- 可见性打开（`dispout_vidpn.c` 的 `RkgDispVisibilityApply`）：标记置着时不写使能位，写一行
  `desktop window stays closed until the first flip after the reset writes a new address`；可见状态已记在 `SrcHidden`，
  由随后的第一笔翻页按它开窗。可见性关闭一支照旧。
- 按记录的地址写窗口的路径：标记为 `OLD` 时整条不做，为 `RECORDED` 时照做、按可见状态开窗并清标记。

| 开窗路径 | 文件与函数 | 处置 |
|---|---|---|
| 每帧翻页、模式切换（慢路径） | `dispout_flip.c` 的 `RkgDispFlipApply` | 写新地址的同一笔按可见状态写使能位，清标记 |
| 多平面叠加翻页、硬件翻转队列的回放 | 经 `RkgDispMpo3Run` 进 `RkgDispFlipApply` | 同上 |
| 可见性打开 | `dispout_vidpn.c` 的 `RkgDispVisibilityApply` | 标记置着时不写 |
| 第二个口绑定（提交、PASSIVE 的翻页、可见性、口电源开的图层一步） | `dispout_vidpn.c` 的 `RkgDispPort1Bind` | `OLD` 时不绑，`RECORDED` 时绑并清标记 |
| 口电源开的扫描一步（显示器唤醒、子设备 D0、链路重建、休眠恢复里的口点亮） | `dispout_mode.c` 的 `RkgDispPowerScan` → `RkgDispDeskRewrite` | `OLD` 时不写，`RECORDED` 时写并清标记 |
| 休眠恢复的桌面重放（含推迟到工作项的点亮） | `dispout_resume.c` 的 `RkgDispResumeDeskTable` → `RkgDispDeskRewrite` | 同上 |
| 10 秒重写回 | `dispout_mode.c` 的 `RkgDispModePort0RetryThread` | 不改：按快照写回第一个口，扫描地址是固件帧缓冲，经恒等窗口，不在光圈之内 |
| 目标 2：源 2 的翻页 | `dispout_flip.c` 的 `RkgDispFlipDp` → `RkgDispFlipDpTdrDesk` | 整张表（`FLIP_TABLE`）已按可见状态写使能位，写成之后清标记 |
| 目标 2：源 0/1 复制到目标 2 | `dispout_flip.c` 的 `RkgDispFlipDpCopy`（三处调用点）→ `RkgDispFlipDpTdrDesk` | 同上；写不成（尺寸不同、布局不认、表被拒）时标记不动 |
| 目标 2：没点亮时的翻页 | `RkgDispFlipDp` 与 `RkgDispFlipApply` 的 `target 2 is not lit yet` 两支、复制时目标 2 没点亮 | 只记地址（`FLIP_RECORD`）：`OLD` 改为 `RECORDED`；复位进行中不改 |
| 目标 2：可见性打开 | `dispout_vidpn.c` 的 `RkgDispVisDpApply` | `VIS_OPEN`：标记置着时不写使能位 |
| 目标 2：提交时点亮 VP0 | `dispout_vidpn.c` 的 `RkgDispCommitDpMode` → `dispout_dptgt.c` 的 `RkgDispDpSetMode` → `RkgDispDpLightUp` | `REPLAY`：`HOLD` 与 `OFF` 时点亮照做、不交地址（窗口保持关）、标记不动；`ON` 时按记录的地址点亮，成功后清标记 |
| 目标 2：多平面全关 | `dispout_flip.c` 的多平面全关一步（`RkgDispMpoAllOffDeskRead` 之后） | 不改：只关不开 |
| 蓝屏画面（三个目标） | `dispout_post.c` 的 `RkgDispPostBsPinIova` | `BUGCHECK`：任何标记取值都开窗，标记不动。窗口指向驱动自备的蓝屏缓冲（IOVA `0x01000000`，`vop_mmu` 自管区，不在光圈之内），不是旧地址；蓝屏之后没有翻页 |

目标 2 的几条补充：

- 多平面全关标记只有两个 HDMI 口有；目标 2 的多平面全关只关不开，开窗由每笔翻页的整张表写，`PlaneOff` 按 0 传。
  可见状态取为目标 2 提供像素的源的 `SrcHidden`（与 `RkgDispFlipDpTable` 写使能位同一个判据），没有源时按不可见。
- 复位之后的翻页先把地址记进本源的扫描记录（`RkgDispFlipPend`、`RkgDispFlipMarkAccepted` 或拒绝记账），再改标记；提交
  点亮先取处置、再读记录（`RkgDispSrcScanPa`）。这个次序下点亮读到 `RECORDED` 时，读到的地址一定是复位之后的。
- 点亮照做、窗口关着：点亮 VP0 是提交要求的换模式（时序、时钟、链路训练、视频流），不能整条不做。点亮在没有扫描地址时
  不写 CLUSTER0 的窗口与混合级（这是系统先提交模式、后送地址时的现行做法），窗口保持复位时关掉的状态；随后的第一笔翻页
  按可见状态写整张表并清标记。交不交地址、清不清标记由纯函数 `RkgDispCalcDpLitPa` 定。处置为 `OFF`（标记 `RECORDED`、
  源不可见）时同样不交地址、标记不动：窗口表没写，CLUSTER0 的地址寄存器仍是旧地址，清了标记之后可见性打开会只写使能位、
  在旧地址上开窗。

- 每个目标每段复位，由翻页、按记录重写或目标 2 的点亮第一次处置时写一行 `I`（口或目标、窗口、地址、可见与否、路径），
  见 [reference.md](reference.md#日志行)；每帧翻页在 DIRQL 时这一行由垂直同步 DPC 补写。
- 开发板实测的一次次序（第一个口开关 `FirstPortModeset` 为 1、`HwSch` 为 0）：返回之后 4 ms 系统调可见性关，2.2 s 之后
  第一笔翻页写第二个口的整张表，随后调可见性开。这是一次实测的次序，不是文档保证；三种次序（实测次序、系统不调
  可见性、先调可见性开后翻页）都由主机单测 `desk enable after tdr` 覆盖。

### 慢路径开窗与可见性关闭不交错

慢路径的只写地址一支先取处置（`RkgDispDeskEnTake` 读源的可见状态 `SrcHidden`），等地址读回确认，再按处置开窗
（`RkgDispFlipDeskEnAfter`）。取处置与开窗之间不持锁。这段时间里可见性 DDI 若把源置为不可见、关掉窗口，慢路径随后
仍会按取到的"可见"把窗口打开。这种交错不会发生，因为两者由系统互斥，驱动不另加复核：

- 慢路径只有一个入口：`DxgkDdiSetVidPnSourceAddress` 在 `ContextCount` 为 0、PASSIVE 时（`RkgDispFlipApply` 的模式切换
  一支）。`ContextCount` 为 0 就是模式切换："For display mode-switch operations, the ContextCount member is always set
  to 0" `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgkarg_setvidpnsourceaddress.md:99]`。
  三版多平面叠加翻页在中断级调用 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddresswithmultiplaneoverlay.md:25、nc-d3dkmddi-dxgkddi_setvidpnsourceaddresswithmultiplaneoverlay2.md:25、nc-d3dkmddi-dxgkddi_setvidpnsourceaddresswithmultiplaneoverlay3.md:70]`；
  第 3 版只在驱动置 `PrePresentNeeded` 时改到 PASSIVE 重调，本驱动不置这一位，它们不进慢路径。
- `DxgkDdiSetVidPnSourceAddress` 与 `DxgkDdiSetVidPnSourceVisibility` 都列在第二级同步的调用里
  `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-second-level.md:43、45]`。
  第二级保证 "Only a single thread (the calling thread) is within the display miniport driver"
  `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-second-level.md:13-15]`。
  `DxgkDdiSetVidPnSourceAddress` 的翻页在 DIRQL 调用、与中断并行 `[参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddress.md:71]`，
  不可能是第二级；WDK 没有逐种调用写明级别，第二级说的是模式切换那一次调用 [推断]。
- 驱动自己关源的路径不改变这个结论。`RkgDispSourcesHideApply`（设备启动、回到 D0，含推迟到工作项的点亮）只关仍隐藏着的
  源，不把可见的源改为隐藏；改记录的 `RkgDispSourcesHideRecord` 在设备启动与电源 IRP 里调，那时系统不并发调显示 DDI。
  源已隐藏时慢路径取到的处置本来就是不开窗。
- 中断与 DPC 不改 `SrcHidden`。

### 停止设备时清的日志计数

整卡复位关窗那几行日志用到几项文件级静态量，它们不在 `RKG_DISP` 里，不随显示上下文释放：`dispout_flip.c` 的复位之后
第一次处置那一行的待写项、地址与序号（`RkgDispFlipTdrDeskReset` 清），`dispout_vidpn.c` 的三个"被标记挡住"计数
（可见性打开目标 2、第二个口绑定、目标 2 提交时点亮，`RkgDispVidPnTdrHeldReset` 清）。`RkgDispStop` 在热插拔线程
退出之后调这两个函数。不清时，设备停止再启动之后第一段复位的那一行接着上一次设备的序号写，被挡住的第一行会因为沿用
旧计数降成 `D`，垂直同步 DPC 还可能补写上一次设备留下的待写行。

清的时候没有别的写入方：热插拔线程已退出，回 D0 推迟的点亮已由 `RkgDispPwrStopDevice` 等完，`DxgkDdiStopDevice` 属第三级，
系统不并发调别的显示 DDI `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/threading-and-synchronization-third-level.md:15、36]`。
停机交回（`DxgkDdiStopDeviceAndReleasePostDisplayOwnership`）也经 `RkgDispStop`，它的同步级别本机参考里没有。即使那时
仍有翻页进来，这几项都只用 `Interlocked*` 读写，后果最多是一行日志的序号或级别不对。垂直同步中断与 DPC 在
`RkgDispDestroy` 里才关掉，清的时候 DPC 可能还在运行；它只用 `Interlocked*` 读清待写项，最多补写一行旧行。

## 目标 2（DP）的翻页

源 2 只接目标 2。目标 2 的桌面窗口是 CLUSTER0、视频端口是 VP0，两者都不在按口号定长的表里（`DeskWin`、`DeskState`、
`PortPowerOff` 与端口表都只有两个 HDMI 口），因此源 2 的翻页在 `RkgDispFlipApply` 的入口分出另一支
（`RkgDispFlipDp`），与两个口共用同一组核对、拒绝记账与完成上报。源 0/1 接目标 2（复制）时仍走两个口的本体，
CLUSTER0 由 `RkgDispFlipDpCopy` 随后补写：

- 复制到目标 2：该源的翻页在写完两个 HDMI 口之后，按同一块分配写 CLUSTER0 的窗口与混合级并发 VP0 的 `CFG_DONE`。
  表与源 2 的翻页同一张，布局、格式、分配宽高与行距取该源的分配记录（AFBC 20 笔、线性 13 笔）；同一块缓冲的描述
  也记进点亮用的记录。目标 2 没点亮或由别的源提供像素时只写两个 HDMI 口，不拒绝这次翻页；源只接目标 2 时两个 HDMI 口
  一笔不写，只写 CLUSTER0。
- 判序与两个口相同：目标 2 就绪（`DpAppliedValid` 非 0）→ 段号 → 段存在（只在未就绪时）→ 提交模式可用 → 模式能
  直接扫 → 段地址换算或按提交模式的光圈初核 → 分配记录 → 按分配宽高、行距与布局的整面复核。任一条不成立走同一个
  拒绝路径（记成已扫、回 `STATUS_SUCCESS`，原因写日志）。就绪之后段号是 1、地址按光圈核对，写进 CLUSTER0 的扫描地址
  与两个 HDMI 口一样是 IOVA；`RkgDispFlipDpCopy` 只把它原样转写，不再换地址。
- 分配记录读不到时不核对、照原路径写（线性）；记录与提交模式不兼容，或布局既不是线性也不是 AFBC 时走拒绝路径，
  原因写出布局、格式、宽高与行距。布局是 AFBC 时按 AFBC 表写（20 笔），线性时按线性表写（13 笔），两张表与两个
  HDMI 口的桌面窗口共用（`dispout_mpo_calc.c`），只有窗口编号（CLUSTER0）、读通道号（2/3）与总线号（0）不同。
- 复制到目标 2 用本源本帧的分配描述（布局取分配的布局），不取某个 HDMI 口选的缓冲描述：那个口的布局只在本帧为该口
  写整张表时才是这一笔的布局。分配与提交模式不兼容时 CLUSTER0 一笔不写（目标 2 停在上一帧，地址记成已扫），不按
  线性退回（AFBC 缓冲按线性扫是画面错乱）；原因只在第一次写出，计数与降级同一组。两个 HDMI 口都不写时同样按这一判据；
  两个口都配不上描述时整笔不写，CLUSTER0 也不写，计数与降级同一组。
- 写点：CLUSTER0 的整张窗口表（AFBC 20 笔或线性 13 笔：格式、行距、尺寸、扫描地址、AFBC 头地址与偏移、半块模式、
  使能位与总线号）与 4 笔混合级一次写进影子寄存器，再写 VP0 的 `CFG_DONE`（`0x00018001`）。窗口每帧写整张表：点亮时
  没有扫描地址时窗口与混合级一笔都没有写（只出背景色），第一笔翻页由这里补上；之后每帧按同一份表写，与两个口的整张表
  写点同一份代价。
- 点亮写窗口之前按扫描地址取回这块缓冲的描述（布局、格式、分配宽高与行距）：接目标 2 的那个源（源 2，或复制到
  目标 2 的源 0/1）的翻页写成之后把它记进 `RkgDispFlipDpSurface`（写在 `dispout_dpsurf.c`、声明在
  `dispout_scan_k.h`），点亮（`RkgDispDpLightUp`）按同一个地址取回，AFBC 的主表面因此按 AFBC 表开窗口，不会在点亮到
  第一笔翻页之间按线性扫描。
- 记录只按地址核对。目标 2 不出帧期间（拔线、关输出）本源的翻页不写 CLUSTER0，旧分配释放之后同一个光圈地址可能分给
  布局或尺寸不同的另一块缓冲，设备重启之后光圈从头分配也会再出现同一个地址；目标 2 再点亮时命中旧记录，会把线性缓冲
  按 AFBC 表扫，或按旧的宽高扫过新分配的尾。两个口的每一笔翻页在定下这块缓冲的描述之后核一次：地址等于记录里的地址时
  按这一笔的描述重写记录（`RkgDispDpSurfRefresh`），布局既不是线性也不是 AFBC 时作废记录。同一个光圈地址同一时刻只
  属于一块分配，最近一次翻页的描述就是现值。
- 生成顺序：写完写 `RkgDispFlipPend` 记进待生效的一笔（地址与层 0 的编号），VP0 的帧起点中断在本口 `CFG_DONE` 的
  VP0 位已自清时把发布序号记进 `MpoLatchDp[源]`；要写的目标里有 bit2 时，整笔生效还要等这个序号，之后
  `RkgDispMpoLatch` 把地址搬进 `ScanPa`。DPC 按源的目标位图对目标 2 报 `CRTC_VSYNC`，`VidPnTargetId` 是 2。
- 目标 2 是唯一在出帧的源时没有别的口的 DPC 会来开 VP0 的 `FS_FIELD`：翻页写成之后按目标 2 的状态收尾一次
  （`RkgDispIrqVp0OnDemand`），复制到目标 2 的源同样收尾一次；任一在出帧的口的 DPC 里也同样收尾，两边结论相同。
- 目标 2 不是口：`RkgDispFlipSrcPort` 对源 2 回 `RKG_DISP_PORT_COUNT`，池、叠加窗口与光标都按"没有口"处理；
  多平面翻页对源 2 只放行单平面的层 0（`RkgDispCalcMpoCheck` 与 `RkgDispCalcMpo3Check`），桌面翻页因此仍经过
  `RkgDispFlipApply` 的本体。

## 生效确认

写进去不等于生效：影子寄存器要被本口的提交位取走才更新，写完读回可能仍是旧值。写与读的语义见
[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md#写与读的语义)。

- 生效按整笔写组与本口 `CFG_DONE` 位自清判 `[参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:2028-2036、
  2347-2358]`：翻页在写完寄存器与本口 `CFG_DONE` 之后把地址 `PendingPa` 与层 0 的编号记进本源"待生效的一笔"，打上写组
  序号（`RkgDispFlipPend`，PASSIVE 来的那几次经中断同步）；DDI 返回前发布这个序号。中断服务例程先读本源的发布序号，
  再读 `CFG_DONE`，本口位已自清时把读到的序号记成本口的锁存序号（`Disp->Plane.MpoLatchSeq[源][口]`）。不读 MST：同一缓冲
  连续两次呈现时 MST 读回分不出新旧一笔。
- 需要确认的口都锁存到了这一笔的序号才写 `ScanPa`、清 `PendingPa`，叠加层的编号同一刻生效（纯函数
  `RkgDispCalcFlipConfirmed`；`RkgDispMpoLatch`）。需要确认的口 = 要写的口中 `PortPowerOff` 为 0 的口。扩展与单路径
  只有本口一个需要确认；复制时两个口都要在这一笔之后自清。
- 生效之前又来的翻页合进同一笔、沿用同一个序号；硬件上后写的那一笔盖掉前一笔，生效时搬的是后一笔的地址。
- 没生效的地址不进 `ScanPa`，DPC 就不会把它上报给系统。
- 两个口的 `FS_FIELD` 都在点亮后打开（另一个口的开关由 `RkgDispIrqPort1` 管，目标 2 的 VP0 由
  `RkgDispIrqVp0OnDemand` 管），因此两个口与目标 2 的每帧翻页都由各自的中断读回。复制时两个口各用自己的时序，
  第二个口的帧开始（场）中断同样开着：翻页仍按本节逐口确认，垂直同步逐目标上报，目标 1 的垂直同步由本口的 DPC
  上报，目标对应的口关着时才由 DPC 代报
  （见[复制模式 › 垂直同步上报](../../hdmi/clone-mode/design.md#垂直同步上报)）。目标 2 的确认另用
  `MpoLatchDp[源]`（VP0 的帧起点），理由与两个口相同；源 0/1 接目标 2 时，这一笔同样要等 `MpoLatchDp[源]`。
- 中断的屏蔽、清源、`ControlInterrupt` 与 `CRTC_VSYNC` 上报见[垂直同步中断](../vsync/README.md)。

## 拒绝之后

被拒的翻转仍然要报完成：系统的翻页项已经进了该源的翻页队列，等不到完成就每帧重发，约 2 秒后按翻页队列超时进入
超时恢复，桌面停住、设备也停不下来（开发板实测，见[翻页队列超时](../../../external/dxgkrnl/tdr.md#翻页队列超时)）。因此：

- 未声明硬件翻转队列时返回 `STATUS_SUCCESS`。`STATUS_INVALID_PARAMETER` 按 SDK 只许在硬件翻页队列模型下、或单路入口的
  `Flags.SharedPrimaryTransition` 置位时返回
  [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddress]
  [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddresswithmultiplaneoverlay3]；
  `STATUS_RETRY` 用于翻页队列已满或要在 PASSIVE 重调，未声明时不用。
- 声明硬件翻转队列之后（[硬件翻转队列](../hw-flip-queue/README.md)），第 3 版入口自己只在两种情形返回 `STATUS_RETRY`：
  复杂翻页而本源某层的队列不空，输出标志写 `0x6`；简单翻页而该层已有 8 项，输出标志写 `0x2`。
  其余可降级的情形仍然回 `STATUS_SUCCESS`，把编号记成已扫、日志记已取消，不以 `STATUS_INVALID_PARAMETER` 表达拒绝、
  降级、口关着或源不可见。读不出平面表的调用（空表、空平面指针、超过 3 个平面、源号越界）交本体，按起点返回
  `STATUS_INVALID_PARAMETER`：硬件翻转队列模型允许这个返回值。
- 拒绝行、拒绝原因与 `FlipReject` 计数保留；`FlipCount` 不加（这一笔没有上屏）。
- 选哪一支、回什么返回码、已经写了什么、由谁报，都由纯函数 `RkgDispCalcFlipBranch`（`dispout_calc.c`）给：
  输入是判断表用到的各项判据（口就绪/接管、段号是否光圈段、光圈段是否可用、整面长度、能否直接扫、
  光圈地址核对结果、写点结果、慢路径超时、强制开关），输出是支号、返回码、`Wrote` 类别
  与这次翻页的记账。`RkgDispFlipApply` 的每个拒绝点只把"它那一支不成立的那一项"翻成 0 或 1（其余按基准值），
  返回码与记账都取这个结论，被接受的翻转一条判据都不变。主机单测直接把这个函数当作被测对象，逐支核支号、返回码、`Wrote`、
  由谁报与记账；把任一支出错（例如第 6 支改回 `STATUS_INVALID_PARAMETER`，或把第 5 支的 `Wrote` 改成"地址已写"）
  单测就失败。
- 把这次翻页的地址与图层 0 的 `PresentId` 记成已扫（`RkgDispFlipRefuseMarkPlan`，结论由上面的选支函数与
  `RkgDispCalcFlipRefuse` 给，落到源记录的动作由 `RkgDispCalcFlipRefuseApply` 给）：
  - 地址取换算成功的物理地址；没有换算（段号不对、光圈段簿记不可用、模式不可用、口没就绪）时取系统给的段地址——
    系统的翻页项比的正是它交给 DDI 的那个值（开发板实测 `PrimaryAddress` 是含段基址的口径，等于物理地址）。
  - 编号写 `ScanPresentId`：带多平面标志的翻页项按图层比编号，DPC 改报类型 10 就完成它。
  - 清 `PendingPa` / `PendingPresentId`：ISR 不会把上一笔待确认的记录搬回来。
  - 地址不可用（0、≥ 4 GiB、非页对齐）时置 `Src[].ScanRefused`，DPC 对这份记录照报（否则系统拿它比不中，这一笔
    永远等不到完成）；下一次被接受的翻转（写 `PendingPa`、ISR 确认、慢路径记 `ScanPa`）清掉它。带 `PresentId` 的
    通知（类型 10）只比编号，地址不参与，DPC 也不挡。
- 被接受、不等垂直同步读回确认就记成已扫的四种情形（端口 1 窗口停在旧提交而这次不写、降级、慢路径读回已确认、
  端口 0 的缓冲配不上窗口描述而这次不写）与被拒的一笔经同一个写回：计划由纯函数 `RkgDispCalcFlipAcceptPlan` 给（地址与编号是这一笔、
  不强制上报），`RkgDispFlipRefuseMarkPlan` 写回源记录。四种情形都清待确认两项、`PendingSeq` 与 `ScanSeq` 写本次
  提交号、`ScanRefused` 清 0。
- 拒绝时寄存器写到哪一步，按支不同，日志与本节都按实际情况写，不一律说"一笔没写"：

| 拒绝发生在 | 已经写进硬件的部分 |
|---|---|
| 第 5～11 条（口没就绪、段号、光圈段、模式、格式、换算、核对） | 一笔都没写：这些判据都在写点之前 |
| 第 12 条，写点核地址/行距时拒绝（每帧路径） | 这一笔的叠加窗口笔可能已进影子寄存器（没有 `CFG_DONE`）；同一次调用的前一个口若已写过，那边已发过 `CFG_DONE`；本口的地址没写 |
| 第 12 条，慢路径的写点在参数预核就拒了（地址不合格、窗口行距写不进 VIR，或整张表排不出来） | 一笔都没写；原因写成 "write point rejected (the field and its value are in the base write rejected line), nothing written"，与超时分开 |
| 慢路径超时（`mode switch timed out`、打开端口 0 图层超时；写点已核过参数） | 本口的扫描地址已经写过；超时后回写旧地址，是否确认见原因那一句 |
| 第 12 条，开关 `FlipRejectOnce` 为 2 的注入（每帧路径） | 与第 12 条相同：这一笔的叠加窗口笔可能已进影子寄存器（没有 `CFG_DONE`）；同一次调用的前一个口若已写过，那边已发过 `CFG_DONE`；本口的地址没写 |
| 慢路径超时，开关 `FlipRejectOnce` 为 3 的注入 | 本口的扫描地址已经写过并读回；随后真实回写旧地址并轮询确认，是否确认见原因那一句 |
| 第 13 条（`FlipRejectOnce` 为 1 或其它不是 2、3 的非 0 值） | 一笔都没写：命中在这一步之前 |

- 写点拒绝行（`disp.vop2: base write rejected (#N): port P pa X: <字段> = <取值>, needs <要求>`）写出第一项不满足的条件，
  翻页的拒绝行只说"字段与取值在写点拒绝行里"。条件按写点自己的判据找：
  - 只写地址一支：纯函数 `RkgDispCalcDeskWriteWhy`，与 `RkgDispCalcBaseWriteTableLayout` 同一组判据、同一个顺序——
    端口小于 2、地址不是 0、低于 4 GiB、页内偏移为 0、布局是 0 或 1、AFBC 布局的桌面是 CLUSTER1/CLUSTER2。
  - 整张表一支：`RkgDispVop2DeskTableWrites` 排不出表时，Cluster 的两张表按拒绝码与表的入参给字段（纯函数
    `RkgDispCalcMpoClWhy`，例如 `pitch = 7680, needs a non-zero multiple of 4 and at least the source width x 4 = 15360`）；
    窗口几何记录正在改写、读通道号表里没有这个窗口、Esmart 表排不出来各写各的字段。
  - 找不到字段时（调用方没给原因）写 `reason not known`，并列出地址的四项要求。
- `FlipRejectOnce` 的三处注入都经同一个测试钩子 `RkgDispFlipInjectHit`：翻页本体在入口（值 1 与其它不是 2、3 的
  非 0 值）、每帧写点（值 2）与慢路径写点（值 3）各调用它一次。命中判定是纯函数 `RkgDispCalcFlipInject`（输入开关值、
  路径、`Shadow`、`Issued` 与已命中与否）；值与"已命中一次"的记录放在上下文里的同一个 32 位字，命中时用比较交换把
  已命中位并上去，保证每次设定只命中一笔。开关在显示上下文建立时读一次，此后两条设定路径：写入 Escape 0xE0F 直接
  设定（`RkgDispFlipRejectOnceSet`，`gpudiag flipreject`，下一笔翻页立即按新值），热插拔线程每 1 s 重读注册表作后备
  （`RkgDispFlipRejectOnceRefresh`，注册表里的值变了才换，因此不会盖掉 0xE0F 设的值）。两条路径都清掉已命中位并写
  一行 `I`，改后不用重启 GPU 设备；翻页路径在任意 IRQL 运行，不读注册表。
  - 2：设备启动后第一笔走每帧路径、且本口写点之前已有叠加窗口笔进影子寄存器（`Shadow`）或前一个口已写
    （`Issued` 非 0）的翻页，在调用写点之前按"写点拒绝"处理：不调写点，`Wrote` 按已经写进硬件的部分填，原因串
    末尾加 `(FlipRejectOnce 2)`。
  - 3：设备启动后第一笔走慢路径、目标是慢路径写点、且本口写点之前的扫描地址能回写的翻页，在写点写入并读回之后
    按超时处理：只写地址的一支与第二个口真实回写旧地址并轮询确认，第一个口的整张表关窗口，`RollbackOk` 照实；`vop2 switch` 行写 `TIMEOUT (injected by
    FlipRejectOnce 3)`，翻页原因串末尾加 `(FlipRejectOnce 3)`。"能回写"按写点回写时的同一个判据：
    `RkgDispCalcBaseWriteTableLayout` 以本口桌面窗口与当前布局核写点之前读回的扫描地址（不是 0、低于 4 GiB、页对齐）。
    命中判定是纯函数 `RkgDispCalcFlipInjectSlow`；第一个口的整张表不需要旧地址，不核。旧地址不合格的那一笔正常写、不注入，写一行
    `mode switch on port <N> not injected (FlipRejectOnce 3): the scan address before the write … is not a usable
    rollback target`，留给下一笔慢路径翻页。只在开关为 3、未命中过时读本口扫描地址。
  - 2 与 3 能走到的翻页：
    - 慢路径翻页（`ContextCount` = 0、PASSIVE）只在开机时出现。开发板实测：开机有 8 笔（`flags 0x1`，即
      `ModeChange`），前两笔写第二个口，第一笔之前这个口的桌面窗口未绑定；重启 GPU 设备之后桌面的翻页全部走第 3 版
      设扫描地址（DIRQL、`ContextCount` 为 1），一笔慢路径都没有。3 因此要重启开发板才命中，命中的是开机时第一笔
      旧地址能回写的慢路径翻页。
    - 扩展的两台显示器下系统不用叠加平面（开发板实测：`d3d11probe -mpo` 两个输出 `SupportsOverlays=0`、
      `overlay=0`），`Shadow` 不会为真；扩展时一个源只输出到一个口，`Issued` 也不会非 0。复制拓扑下一个源输出到两个口，
      每帧翻页先写第一个口，写第二个口之前 `Issued` 为 1，2 在第二个口命中，`Wrote` 为"前一个口已写"。
  - 值 3 在端口 0 的整张表上同样命中（超时之后关窗口，不需要旧地址）；写点的参数预核不过时一笔都没写，也不注入。
- 完成由谁报，按目标口的垂直同步在不在：

| 目标口 | 报的时机 | 依据 |
|---|---|---|
| 第一个口（含没接管） | 下一次垂直同步的 DPC | VP2 的 FS_FIELD 在中断初始化后一直开着（`RkgDispIrqInit`），`RkgDispIsrSource` 只看 `INT_STATUS`；**端口 0 没接管时固件是否仍在扫描、FS_FIELD 是否照来，没有板上证据** `[推断]` |
| 第二个口已点亮 | 下一次垂直同步的 DPC | `RkgDispIrqPort1` 在点亮时打开 VP1 的 FS_FIELD |
| 第二个口没点亮 | 点亮之后的第一张垂直同步 | 点亮前 VP1 的 FS_FIELD 关着；这个源没有别的节拍可等 |
| 源不在拓扑里（目标位图 0） | 不报 | 系统不会给没有目标的源排翻页项，与第 4 条的现状相同 |

- 第 5 条的端口 0 那一半没有确定的依据：触发条件正是接管读回的 `FwScanPa` 不可用（可能读到 0），"固件还在扫描"
  只是推断。固件若也停了（端口在待机、没有时序），这个口就没有垂直同步：这一笔与改动前一样等不到完成，桌面在这个
  口停在最后一帧，另一个口仍然出帧；驱动没有别的节拍可依赖（不占用别的定时器，也不在设扫描地址里直接发通知）。
  端口 1 那一半依据确定：点亮前没有垂直同步，点亮后第一张报它。
- 与第 4 条（`flip ignored`）的差别：第 4 条连记录都不写——源不在拓扑里，系统不会给它排翻页项，没有要报的完成，
  两个口停在最后一帧；第 5～12 条要登记，因为源在拓扑里、翻页项在等。值 1 命中的那一笔若恰好没有目标，同样只写
  拒绝行、不报完成；值 2、3 的注入在按目标位图选口之后，总有目标。
- "报一次"的含义：DPC 每个垂直同步都报现在记下的地址与编号；同一份记录重复报的内容不变，系统拿它完成不了新的翻页。
  被拒的这一笔在第一次内容对得上时完成，之后重复报只延续同一状态（与"端口 0 扫描固件帧缓冲"、"分配不兼容降级"
  两支相同）。
- 第 1、2 条不是翻转的拒绝（见上表），保留原返回码、不登记。第 3 条（源号 ≥ 3）保留 `STATUS_INVALID_PARAMETER`：
  `Src[]` 有三项（`Src[2]` 是目标 2），没有这个源号对应的记录可写，DPC 按源号索引，这个编号没有地方报；系统不会给不存在的源呈现，出现就说明是
  缺陷。
- 第 12 条在预核之后不可达；万一到达，按上表那两行如实记账，本口的地址不写；影子寄存器里已有叠加窗口笔时补发本口 `CFG_DONE`（见下一条）。
  每帧路径的预核在写叠加窗口与关窗之前做（桌面写整张表时用 `RkgDispVop2DeskTableWrites`、只写地址时用
  `RkgDispCalcBaseWriteTableLayout`，与慢路径同一组函数），不合格时一笔都不进影子寄存器。
- `Wrote` 含"叠加窗口笔进了影子寄存器"时（只剩开关 `FlipRejectOnce` = 2 的注入会这样），已写进影子寄存器的叠加层
  不记成已生效，留在待生效的一笔里；驱动补发一笔本口 `CFG_DONE`（`RkgDispFlipShadowCommit`，桌面窗口保持上一帧），
  发布之后由中断按它自清整笔搬成已生效再报（`RkgDispMpoFlipRefusePages` 的 `KeepWritten`）。提前记成已生效会让系统
  释放硬件还在扫的上一块缓冲；不补发时本口位一直是清的，中断会在窗口笔生效之前就搬。层 0 与没写进硬件的层照上表记成
  已生效。
- 日志按拒绝序号限频：前 8 条逐条记 'W'，之后降 'D'。拒绝行原文不变，行尾补一句这笔怎样报完成（记成已扫的地址、
  编号、上报哪些目标、由谁报，`RkgDispCalcFlipRefuseName`），以及已经写进硬件的是什么（`RkgDispCalcFlipWroteName`，
  四种说法：没写、本口地址已写、叠加窗口笔进了影子寄存器、前一个口已写）。模式不可用时多记一行数值，门槛相同。
  DIRQL 上 `GpuLog` 丢弃这一行，计数仍然增加。多平面那一路（`Call` 非空）不写本体这一行，由入口经日志环写一条
  （`RkgDispMpoFlipRefuseNote`）：原因、`Wrote` 与完成说明都在那一条里；否则 PASSIVE/DISPATCH 下会出两行。
  本版本的 `MpoReject` / `Mpo3Reject` / `MpoFlipRejects` 照旧加。
- 驱动不重试：同一个地址要等系统下一次调用再核 `[推断]`。

## 并发、IRQL 与加锁

- 入口可能在 PASSIVE、DISPATCH_LEVEL 或 DIRQL 被调。
- 整条路径不拿锁、不分配、不睡眠。
- 与中断共享的量只用 `Interlocked*`：`AddrForm`、`PendingPa`、`ScanPa`、`MpoLatchSeq`、`FlipCount`、`FlipReject`、
  `Port0Win`、`Port0WantSeq`、`Port0WantDone`、`Port0WantWhy`。
- 第一个口的待写描述由 `RkgDispPort0DeskWant` 先写提交号、后写窗口记录（`Interlocked*` 是全屏障），翻页读到新的
  窗口记录时提交号已经是这一份的；几何按 `DeskGeomSeq` 的序号保护读，正赶上改写时这一帧不排表。写成之后只在
  提交号仍是进门时读到的那一个时记"已写"。
- 提交模式整份拷到本地再核，免得读到两次提交拼出的半更新值。
- 慢路径的轮询用 `KeDelayExecutionThread`，每步 5 ms、总预算 100 ms，只能在 PASSIVE 用。
- DIRQL 上 `GpuLog` 直接丢弃日志，计数仍然增加。
- 两笔写之前有内存屏障，保证帧拷贝对 VOP2 的 DMA 读可见。
- 帧长引擎的读当前行与写总行数在同一次中断同步里完成，排在地址与 `CFG_DONE` 之后；它不取锁、不分配、不写日志，规则见[可变刷新率的设计](../vrr/design.md#DSP-SCAN-VRR-ENG%20拉长前肩的引擎)。
- 拿锁会破坏锁序：PASSIVE 侧的显示锁不与 GPU 的锁嵌套。

## 数据结构与归属

`ScanPa` 与 `PendingPa` 的含义、归属和访问方式见[第一个口接管的设计](../port0-takeover/design.md#数据结构与归属)。
两者按源分开存（`Src[0]` 是第一个口、`Src[1]` 是第二个口、`Src[2]` 是目标 2），翻页按源号取。本模块只多记几项：

| 字段 | 内容 | 归属与访问 |
|---|---|---|
| `Disp->Src[].AddrForm` | 最近一次换算用的地址口径（按源） | 翻页写，诊断 Escape 读 |
| `Disp->Plane.MpoLatchSeq[][]` | 每源每口最近一次锁存的写组发布序号（本口 `CFG_DONE` 位已自清时读到的序号，逐口确认用） | ISR 写、ISR 读，`Interlocked*` 访问 |
| `Disp->Plane.MpoLatchDp[]` | 每源最近一次在 VP0 的帧起点锁存的写组发布序号（`CFG_DONE` 的 VP0 位已自清），目标 2 的确认用 | ISR 写、ISR 读，`Interlocked*` 访问 |
| `Disp->Flip.FlipCount` | 翻页成功的次数（三个目标共用一个计数） | 翻页写，诊断 Escape 读 |
| `Disp->Flip.FlipReject` | 翻页被拒的次数（三个目标共用一个计数） | 翻页写，诊断 Escape 读 |
| `Src[].ScanRefused` | 记成已扫的地址来自被拒的翻转、且地址本身不可用（0、≥ 4 GiB、非页对齐）：DPC 对这一份记录照报 | 拒绝路径写，被接受的翻转与 ISR 确认清 0 |
| `Disp->Port0.Port0Win` / `Port0WantSeq` / `Port0WantDone` / `Port0WantQpc` / `Port0WantWarn` / `Port0WantWhy` | 第一个口桌面窗口的待写描述：窗口、所属提交号、是否已写成、记下的时刻、2 秒那一行写过没有、最近一笔不写的原因 | `RkgDispPort0DeskWant` 在 `Disp->Lock` 里写；翻页与垂直同步上报用 `Interlocked*` 读写 |
| `Disp->Desk.DeskState[]` | 每口桌面窗口当前的布局（低 16 位，0 = 线性、1 = AFBC）与格式（高 16 位，`D3DDDIFMT_*`；0 = 未记录，按线性、格式与本帧相同处理；线性重开窗口记 21，即 ARGB8888） | 翻页、慢路径、图层绑定与第一个口换窗写成之后用 `InterlockedExchange` 写；蓝屏路径读 |

## 依赖

- 依赖：[第一个口接管](../port0-takeover/README.md)已接管成功（端口 0）。接管读回的地址不可用时一律拒绝。
- 依赖：端口 1 已点亮（[视频端口与图层](../../hdmi/vp-layers/README.md)的时序与接口位已写）。没点亮时，源 1 接
  目标 1 的翻页在"两个口都不就绪"时拒绝；点亮之后，源 1 接目标 1 时翻页写端口 1。写哪个口由 `Src[].TargetMask`
  经 `RkgDispCalcFlipWriteTargets` 决定，与源号无关。源 1 接目标 0 时写端口 0，不受端口 1 点亮状态影响。
- 依赖：光圈段簿记已建好，上报给 VidMm 的段大小非 0。
- 依赖：`CommitVidPn` 已记下提交模式。模式不可用时拒绝。
- 依赖：两个口的 `FS_FIELD` 中断已使能。每帧路径的生效确认要靠它；第二个口点亮时由 `RkgDispIrqPort1` 打开，
  待机或关输出时关掉。
- 被依赖：[垂直同步中断](../vsync/README.md)按确认过的扫描地址上报 `CRTC_VSYNC`。
- 被依赖：诊断 Escape 读 `ScanPa`、`FlipCount`、`FlipReject` 与 `AddrForm`。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 翻页以需要确认的口都读回了 `PendingPa` 为生效 | 上报的地址就是系统认定"已上屏"的地址；只按先换过去的口报完成，另一个口最多再扫描一帧前一块缓冲，dwm 可能已在往里画 | 每个口读回新地址就各自确认 | `[推断]` |
| 端口 0 的缓冲配不上窗口描述时不写端口 0，翻页仍报完成 | 配不上的缓冲按描述写会越界读或画面错乱；拒掉翻页会让队列每帧重发、dwm 一直等待 | 拒绝这次翻页；或按原样写缓冲 | 维护者决定 |
| 缓冲行距与窗口不同时，窗口在同一笔 `CFG_DONE` 里跟着改行距 | VIR 与缓冲行距不等时整屏斜；行距与地址同一帧生效，没有一帧按旧行距扫新缓冲 | 只写 MST，等下一次换模式再改窗口 | 维护者决定 |
| 两个口的桌面窗口各有一份描述，翻页每次写整张表 | 参考每次平面更新写整份窗口状态、一笔 `cfg_done` 提交 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1247-1490、2014-2039]；WDDM 的提交与新主表面分两次到达，描述不可省，只能合成一份；整张表随缓冲写布局、格式、行距与使能位，不再需要"在等""扫描固件帧缓冲""行距跟随""布局切换计划"各自的状态与分支，慢路径超时关掉的窗口由下一笔翻页重开 | 每帧只写地址、布局或行距变化时另写表或 VIR（另一做法：超时只能回写旧地址，关掉的窗口没有写点重开） | 参考 |
| 慢路径的写、提交、等、读回只有一个函数 | 写组要与 DIRQL 的翻页串行（中断同步里写组与 `CFG_DONE` 一起写），生效判据只有提交位自清与 MST 读回两种；各调用点自写一份时，修改预算或比对规则会漏改 | 各调用点自写写组、提交、轮询与读回比对 | 参考（`vop2_crtc_atomic_flush` 一处提交） |
| 按源的目标位图选口，源接几个目标就写几个口；位图含 bit2 时另外写 CLUSTER0 | 源与目标可任意配对，两个口各写自己的扫描地址，目标 2 由源 2 或复制源的翻页写 CLUSTER0；不按"是否复制"另判，少一处状态 | 源号与端口同号；复制时去掉目标 1（另一做法里目标 1 由 VP2 供像素）；复制到目标 2 只写两个 HDMI 口（VP0 停在点亮时的缓冲） | 维护者决定 |
| 每帧只写两笔、不等确认 | 路径可能在 DIRQL 被调，不能睡眠也不能长时间自旋 | 每帧都轮询读回 | 维护者决定 |
| 生效由中断读回确认 | 影子寄存器下写完立刻读可能还是旧值 | 写完即更新当前扫描地址 | 维护者决定 |
| 模式切换只在 PASSIVE 走慢路径 | 轮询要等 100 ms，DISPATCH 上等会蓝屏 | 在 DISPATCH 里自旋等确认 | 维护者决定 |
| 整面长度按高减一乘行距加一行 | VOP2 最后一行只读宽乘 4 字节 | 直接按高乘行距 | 维护者决定 |
| 先核对后写，写点之前的判据拒绝时零写入 | 往错地址写 MST 会让 VOP2 扫描到别的内存；判据都在写点之前，拒绝时本口一笔不写 | 先写再校验 | 维护者决定 |
| 核提交模式，不核分配 | DDI 只给段号与段内地址，看不到分配的格式与行距 | 从分配私有数据取格式 | 维护者决定 |
| 拒绝返回 `STATUS_SUCCESS` 并仍然报完成；寄存器写到哪一步按支如实记日志 | 系统的翻页项等不到完成就每帧重发，约 2 秒后超时恢复，桌面停住、设备停不下来（开发板实测）；SDK 只许在硬件翻页队列模型下、或单路入口的 `Flags.SharedPrimaryTransition` 置位时回 `STATUS_INVALID_PARAMETER`；声明硬件翻转队列后，复杂翻页而本源任一层的队列不空时回 `STATUS_RETRY` 并置 `0x6`（`HwFlipQueueDrainNeeded` 与 `HwFlipQueueDrainAllPlanes`），简单翻页而该层满 8 项时回 `STATUS_RETRY` 并置 `0x2`（`HwFlipQueueDrainNeeded`），`PrePresentNeeded` 恒 0 | 返回 `STATUS_INVALID_PARAMETER`（改动前）；返回 `STATUS_RETRY`；日志一律写"零写入" | 维护者决定；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddress]；[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_setvidpnsourceaddresswithmultiplaneoverlay3] |
| 被拒翻转记成已扫后由垂直同步报一次 | 与"端口 0 扫描固件帧缓冲""分配不兼容降级""口关着"几支同一套记账与上报路径，不另开写入点，也不在设扫描地址的入口里直接发通知 | 在拒绝路径直接调通知回调：DI 里发通知与翻页项进队列的次序没有保证 | 维护者决定 |
| 地址不可用时仍让 DPC 报这份记录 | 系统拿翻页项里记的地址比完成通知，不报就永远等不到；带编号的通知根本不比地址 | 地址不可用时不报（改动前的闸门） | `[推断]`（dxgmms2 的比对只看翻页项的地址与各层编号） |
| 成功与拒绝分开限频 | 拒绝不挤掉成功日志，两类都能看到开头几条 | 共用一个序号 | 维护者决定 |
