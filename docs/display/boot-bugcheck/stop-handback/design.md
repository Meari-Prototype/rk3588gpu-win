# 停机交回的设计

本文件写交回的调用条件、顺序、交回前的清理、数据来源、并发规则与设计选择。

## 调用条件

- PnP stop 时，系统只对 POST 设备调用这个 DDI [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_stop_device_and_release_post_display_ownership]。
- 当 `DisableAutoAcpiPostDeivce` 为 1 时，GPU0 不是 POST 设备，系统不会调用本 DDI。
- 系统不要求驱动先调用过 `DxgkCbAcquirePostDisplayOwnership`，仍可能调用本 DDI [网页: 同一页]。因此，本模块按接管结果决定是否交回，不检查回执结果。
- 当返回成功时，系统不再调用 `DxgkDdiStopDevice`。当返回失败时，系统调用它，设备行为与 Windows 7 相同 [网页: 同一页]。

## 顺序

1. 核对入参、显示上下文，再按[目标选择](#目标选择)选保留哪个口（`RkgDispPostStopAndRelease`，`driver/dispout_post.c`）。两个口都亮，或入参目标没有接显示器时，一笔不写，返回 `STATUS_NOT_SUPPORTED`；两个口都不能用时返回 `STATUS_UNSUCCESSFUL`。
2. 判 `FwScanPa` 可用（非 0、小于 4 GiB、页对齐）。
3. 按停止设备的顺序关掉目标 2（`RkgDispDpOutputStop`）：VP0 待机、清 `DSP_IF_EN` 的 DP0 使能位、关视频流与链路、控制器下电。目标 2 没点亮时一笔不写。
4. 调 `RkgDispStop` 写回扫描地址，并等 40 ms（不小于 2 帧）。
5. 读回第一个口的扫描地址，核对它等于 `FwScanPa`。
6. 确认硬件光标图层（ESMART3）关着，见[交回前的清理](#交回前的清理)。
7. 保留第二个口时，若它的桌面布局是 AFBC，先按线性桌面表（固件帧缓冲的宽、高、行距）把 CLUSTER1 写成线性并读回确认；再把它的桌面窗口（`DeskWin[1]`）的 MST 指向 `FwScanPa` 并读回核对。
8. 保留第二个口时，按显示器电源的关输出步骤关掉第一个口。没有关成时写出原因，返回 `STATUS_UNSUCCESSFUL`。
9. 保留第二个口时，等可见性打开成功、填写 `DisplayInfo` 之前，清掉它的三个状态位，并把 `FirstPortModeset` 清 0。清 0 之后，销毁路径不再按快照写回第一个口。这一步之前的任何失败出口都不清这三个位。
10. 核对几何与格式：宽、高非 0，行距不小于宽 × 4，格式只留 `X8R8G8B8` 与 `A8R8G8B8`。
11. 交回前的清理：把固件帧缓冲清成黑，再打开保留口的可见性。
12. 填 `DisplayInfo`。
13. 本体返回成功之后，L4 外壳（`device.c` 的 `RkgDispStopDeviceAndReleasePostDisplayOwnership`）调 `RkgDxgkStopDevice` 停设备；本体返回失败时外壳不停。走到 `RkgDispDestroy` 时先在 `RkgDispStop` 之后关掉 `vop_mmu` 的分页，见[交回时的 vop_mmu 分页](#交回时的-vop_mmu-分页)。

当返回给系统的帧缓冲地址与 VOP2 正在扫描的地址不同时，系统随后写入该帧缓冲的画面不会出现在屏幕上。因此，先写回扫描地址，再填写返回信息。停设备放在外壳返回系统之前：成功后系统不再调 `DxgkDdiStopDevice`。填信息放在停设备之前（本体填、外壳随后停）：停设备会释放 `RKG_DISP`。

关第一个口放在第二个口读回确认之后：两个口的地址都指向固件帧缓冲之后，才只留第二个口出画面。关的是 PHY0 的三个复位，VP2 与 ESMART2 不动。扫描地址已经是固件帧缓冲，VP2 没有像素时钟就不再出帧。

保留第二个口且它的桌面布局是 AFBC 时，CLUSTER1 的窗口还是 AFBC 的（格式、行距与使能位都是 AFBC 的），只写 MST 会扫错。因此先用线性桌面表把 CLUSTER1 整张写成线性（宽、高、行距取固件帧缓冲的那一组），读回确认之后再走现有的只写地址一步。线性桌面表的排法与翻页的整张线性表是同一个函数（`RkgDispVop2DeskTableWrites`，`driver/dispout_vop2.c`）。

第一个口不用单独改：`RkgDispStop` 的写回先把第一个口的桌面窗口换回 ESMART2（线性），再按快照整组写回。ESMART2 只有线性表，AFBC 桌面在交回之前已经回到线性。

停止设备的顺序里，关表那一步（`RkgDispStop` 的第 2b 步）先关掉两个口的全部叠加窗口，之后才到写回与交回。停止设备把第二个口的关输出分成两段时，这一步只关第一个口的叠加窗口与 Gamma 表；第二个口的叠加窗口、光标与桌面窗口、Gamma 事件都在第二段（`RkgDispPort1OffFinish`）里排到它自己的关链路与 VP1/PHY1 之后，与旧路径同一时刻。两种情形下叠加窗口都不会盖住交回后的固件画面。

第 3 步关目标 2 放在写回第一个口之前：VP0 先停止扫描，之后写回固件地址与随后的停设备都不必再处理它。入口与停止设备的第一步是同一个（`RkgDispDpOutputStop`），不发 AUX、不写 DPCD D3；目标 2 没点亮时一笔不写，停止设备那一步再调一次也是空操作。

第 9 步清 `FirstPortModeset` 的原因：当它为 1 时，销毁路径的 `RkgDispStop` 按快照写回第一个口，写回会重新执行 PHY0 与接口位的写入，把刚关掉的口重新点亮（`driver/dispout_calc.c`、`driver/dispout_mode.c` 的写回表）。

第 8～11 步的失败出口不改这些状态位。交回返回失败时系统随后调停设备，走的是一次普通停机：按快照重新点亮第一个口、撤回第二个口。若在关掉第一个口之后、成功之前就清掉 `FirstPortModeset` 与第二个口的两个状态位，普通停机既不写回第一个口也不撤回第二个口，两个口都会停在交还中途的状态。成功一路与清在关掉第一个口之后相同：调用 `RkgDxgkStopDevice` 时三个位已经清 0。

第 6 步（确认光标）放在关第一个口之前：硬件光标挂在第一个口的 ESMART3 上。第一个口关掉之后，这个窗口再没有提交点可等，届时既写不进影子寄存器，也读不回结果。

第 4 步的写回有一档不写快照的时序：当第一个口的显示器换过、而当前这台收不下快照那份时序时，写回保持当前生效模式：按它重走一次“关 VP → 点亮”，再把扫描地址交回固件帧缓冲，不按快照时钟重新执行 PHY0 的初始化，不写快照的任何一项。交还的规则不变：第 5 步仍然读回核对扫描地址等于 `FwScanPa`，第 11 步仍然清帧缓冲、关光标、开可见性。判据与理由见[第一个口的模式切换 › 写回前先判第一个口的显示器换过没有](../../hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-WBCHK%20写回前的显示器判定)（`RkgDispRestorePort0`，`driver/dispout_mode.c`）。

## PD_ESMART 没开时

停设备开域超时之后 `PwrPdOff` 仍为 1，而 `SYS_STATUS0`（`0x060`）的 bit15 说 `PD_ESMART` 关着时，第一个口的桌面（ESMART2）与光标（ESMART3）、第二个口的光标（ESMART1）所在的块都不能读也不能写：读关着的窗口块会使整机停止响应（与 Cluster 块同一个假设）。`esmart_pd_en` 管 Esmart1/2/3 的电源域，bit15 是它们的上电状态（TRM `part2-ch07-vop.txt` 第 5516～5518、6076～6078 行）；ESMART0 没有电源域，不受这一位管。

判定是 `RkgDispPwrEsmartDown`（`driver/dispout_pwr.c`）：`PwrPdOff` 为 0 时不读寄存器；为 1 时读一次 `SYS_STATUS0`，bit15 为 0 时照常访问，为 1 时回真并按 `RKG_DISP_PWR_SKIP_ESMART` 写一行 `E`（同一类只写第一次，之后只计数）。`RkgDispStop` 在 `RkgDispPwrStopDevice` 之后取一次结论，为真时整步跳过四步：

1. 光标一步（`RkgDispCursorStop`）：解绑第一个口的 ESMART3，并在 `HwCursor` 为 0 时关掉 ESMART3 上的池窗口。
2. 叠加收尾一步里读写 ESMART1～3 的三个调用（`RkgDispMpoPlanesReset`、`RkgDispCursorLayerUnbind(PORT1)`、`RkgDispMpoPoolDisableAll`）。关两个口的 Gamma 表（`RkgDispColorStop`）照做：它写 VP 的 `DSP_CTRL` 与查找表，不碰窗口块。停止设备把第二个口的关输出分成两段时，这一步只做第一个口（`RkgDispMpoPlanesResetPort(PORT0)`、`RkgDispMpoPoolDisable(PORT0)`、`RkgDispColorEvent(GAMMA_EV_STOP, PORT0)`）；第二个口的对应三个调用在 `RkgDispPort1OffFinish` 的末尾，排在同一段里（`RkgDispMpoPlanesResetPort(PORT1)` 与一次 `RkgDispColorStop`）。域关着时第二段的这一组同样不做，`RkgDispColorStop` 的 Gamma 部分照做。
3. 按快照写回一步（`RkgDispPort0DeskSwitchTo(ESMART2)`、`RkgDispReadBase`、`RkgDispRestorePort0`）。写回要把桌面换回 ESMART2 并按快照重写 ESMART2 与 ESMART3 的项，读回也落在这两个块上。
4. 交还一步（`RkgDispPort0DeskSwitchTo(ESMART2)`、`RkgDispStopHandover`）。交还把 ESMART2 的 MST 写成固件帧缓冲的物理地址并读回。

整步跳过而不是逐笔判：这些调用在 `dispout_vop2.c`、`dispout_mode.c` 里，逐笔判要改那两个文件；四步里要碰的窗口都在 ESMART1～3 里，整步跳不会漏。步骤表 `RkgDispCalcStopNext` 不变，跳过写在各个 `case` 里。

交还做不成：第一个口的桌面窗口停在 `PwrPdOff` 置 1 之前的地址上（域关着不出画面），没有交回固件帧缓冲，屏幕停在最后画面上。`RkgDispStop` 写一行 `E` 说明这四个步骤被跳过、第一个口没有交回。ESMART1 与 ESMART3 的窗口使能位留在最后的值：它们所在的域开起来之后才恢复，这次启动不再用它们。

`RkgDispIommuHandback` 的关窗循环对每个窗口同时问 `RkgDispPwrClusterDown` 与 `RkgDispPwrEsmartDown`：任一为真就按"窗口已关"进核对，不读它的 MST。ESMART1～3 的三个窗口因此不读；Cluster 域开着的窗口照常核，核出还在扫光圈里的地址时分页不关、页表与页按泄漏保留（与其他核对不通过的情形同一口径）。

POST 交还（`RkgDispPostStopAndRelease`）在 `RkgDispStop` 之后、读回第一个口的扫描地址之前再判一次：为真时写一行 `E`，回 `STATUS_UNSUCCESSFUL`，不读 ESMART2，也不再碰 ESMART3 与 ESMART1 的光标确认。系统随后按失败处理、调停设备，那一步的 `RkgDispStop` 再跳过一遍。

`PwrPdOff` 为 0 时判定不读任何寄存器、四步一步不跳，写入序列与没有这一条时相同。

## 交回时的 vop_mmu 分页

分页不在这条 DDI 里关：本 DDI 的写回与关第一个口之后，设备还要经 `RkgDispDestroy` 停掉；清分页排在那里（`RkgDispDestroy` 调了 `RkgDispStop` 之后调 `RkgDispIommuHandback`，`driver/dispout_core.c`）。理由：清帧缓冲与置可见性两步只写 CPU 与使能位，分页开着不影响；而两个口都换成固件地址之后再关，顺序才是"先换回地址、确认、再关分页"。

次序（`driver/vopmmu.c`、`driver/dispout_core.c`）：

1. 核对（纯函数 `RkgVopMmuCalcHandbackCheck`）：VOP2 的 8 个图层窗口（两个口的桌面 ESMART2 或 CLUSTER2、ESMART0 或 CLUSTER1；两个口的光标 ESMART3、ESMART1；叠加 CLUSTER3 与 CLUSTER1；DP 的 CLUSTER0）逐个读使能位与 MST；CLUSTER1 在 `DeskCluster` bit1 时是第二个口的桌面，两种身份都在核对范围内。只跳过"已确认不再取数"的窗口：第二个口的 VP1 按 `RkgDispPort1StandbySettle` 的结论（关之前就在待机、或等到 `DSP_HOLD_VALID`、或再关一次确认）；没确认时仍然要核，写进 standby 位但没等到回执的 VP 可能还在扫最后几行。DP 的 VP0 不等回执，按"视频流已关且控制器已下电"判。第一个口的 VP2 在停止路径仍然出帧，不跳过。核的是 MST 起点（报告第 4.5 节第 3 步的措辞），不比整面长度：第二个口的窗口长度没有可靠来源（`Port1Win` 只在提交时写）。只信"前面已经关过"不够：整组写回会把快照里的使能位重新写进寄存器。保留第二个口时它的 MST 已在本 DDI 里换到 `FwScanPa`。
2. 不通过：不关分页，置 `Dev->Leaked`，页表与缓冲都不放，写一行 `W` 说明是哪个窗口（图层窗口号，含它所处的口）、读回的地址与恒等窗口范围。分页一关，那个窗口按物理地址读，读到的不是它该读的页。
3. 通过：两组 `INT_MASK` 写 0（`RkgVopMmuIrqMask(0)`），经中断同步（`RkgDxgkSynchronize`）清认领标志，再按 `RkgVopMmuCalcStopPlan` 与 `RkgVopMmuStop`（先组 1 后组 0）关闭两组分页：两组已关（如 `0x18`）时不发命令；某组 `STATUS` 页错误位为 1（如 `0x20b`）时先发命令 5 再试进入停顿，若因肇事地址未映射立即重触发页错误而无法进入停顿，则在窗口核对已通过的前提下对该组执行命令 6 强制复位并清零 `INT_MASK`，使两组最终都处于分页关闭、无残留页错误的状态。
4. 关闭与强制复位均失败：同样置 `Dev->Leaked`，表与缓冲保留，写 `E`，需重启。
5. 就绪清 0；撤蓝屏缓冲的锁存（`BsActive`、`BsVa`），把缓冲改指哑页并还页；拆表（页表页、目录页、驱动哑页）。光标缓冲已由 `RkgDispStop` 的光标一步改指哑页并释放，3D 表缓冲随显示上下文销毁释放。
6. 关掉分页之后再读一次两组寄存器（`vopmmu: stop: …`）：`DTE_ADDR` 0、`STATUS` 分页位为 0，与固件交来时相同（接管时那一行是第一次读数）。

泄漏计数加一项 `vop_mmu paging`，进停止设备的 `stop device: disp leaks: …` 汇总行。它与其他三项一样是文件静态值、不随设备重启清零：表、页与缓冲都还不回来。

## 交回前的清理

系统规定交回之前要清帧缓冲、关硬件光标与叠加层、Gamma 回缺省、把可见性置为打开 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_stop_device_and_release_post_display_ownership]。本驱动做三件事：

1. 清帧缓冲。范围按马上报告给系统的那一组几何计算：每行写宽 × 4 字节，共高行，按行距步进，整块是行距 × 高。这块内存不归本驱动的常驻映射管，因此每次清都映射一次：`MmMapIoSpaceEx` 用 `PAGE_READWRITE | PAGE_WRITECOMBINE`，逐行写 0，`KeMemoryBarrier`，再 `MmUnmapIoSpace`（`RkgDispPostClearFw`，`driver/dispout_post.c`）。开发板实测：固件帧缓冲为 1920 × 1080、行距 7680，整块 8 294 400 字节。
2. 确认硬件光标关着。两个口的光标窗口各读一次 `REGION0_CTRL`（第一个口 ESMART3、第二个口 ESMART1）：`WIN_EN` 已是 0 时一笔不写；是 1 时清掉，按本口的 `CFG_DONE` 提交并读回核对。正常情况下 `RkgDispStop` 已经解绑第一个口的光标并写回快照、撤回第二个口的光标，这一步只做读回确认；快照里 `WIN_EN` 是 1 时它才真的写。当 `HwCursor` 为 0 时，这两个窗口不归光标，驱动一笔不写（`RkgDispPostCursorOff`，`driver/dispout_post.c`）。
3. 把保留口的可见性置为打开。写保留口当前桌面窗口 `DeskWin[口]` 的 `WIN_EN`，窗口与使能位偏移由纯函数 `RkgDispCalcPostClean`（`driver/dispout_calc.c`）给出：第一个口在 `RkgDispStop` 之后是 ESMART2（窗口 8，`REGION0_CTRL`）；第二个口是 ESMART0（窗口 2，`REGION0_CTRL`），`DeskCluster` bit1 为 1 时是 CLUSTER1（窗口 1，`WIN_CTRL0`）。按该口的 `CFG_DONE` 提交并读回核对（`RkgDispPostVisible`，`driver/dispout_post.c`）。已经开着时不写，只记一行。

Gamma 没有可复位的状态：`RkgDispStop`（停止设备把第二个口分成两段时，最后那次 `RkgDispColorStop` 在 `RkgDispPort1OffFinish` 的末尾）已经把两个口的表都关掉。等颜色模块给出“按缺省斜坡装表”的入口后，在这一步补一次保留口的缺省表；代码位置在 `dispout_post.c` 的注释处。

清帧缓冲、光标与可见性任一步做不成时返回 `STATUS_UNSUCCESSFUL`：系统会直接往这块缓冲上画，画面没有清干净或口没有亮着都不该报告成功。

## 目标选择

选择是纯函数 `RkgDispCalcPostKeep`（`driver/dispout_calc.c`）。入参是入参目标号、两个口的连接与活动状态、复制标志、两个口当前模式的宽高与固件帧缓冲的宽高。判据只看“能不能保持当前画面”，因此比较的是宽高，不比行距：32 位像素下宽高相同即行距相同。

- 两个口都亮时，不保留任何口，返回 `STATUS_NOT_SUPPORTED`。系统改调 `DxgkDdiStopDevice`，由普通停机路径收尾两个口。
- 入参目标接着显示器、在活动拓扑、当前模式的宽高等于固件帧缓冲，并且由自己的视频端口出画面时，保留它。第一个口恒由 VP2 供像素；第二个口保留它就是把 VP1 的桌面窗口（`DeskWin[1]`）指向固件帧缓冲（复制与扩展一样，两个口各由自己的 VP 出画面）。
- 入参目标接着显示器但不能原样保留时，改选第一个口。第一个口换过模式时，写回会按快照把固件时序一起写回，因此“模式不同”也能交回。
- 入参目标是目标 2（DP）时一律不能保留，按“不能保留”处理、改选第一个口。目标 2 的模式由 VP0、V0PLL 与 DP 链路决定，让它扫描固件帧缓冲要重设时钟并重训链路，而交回只有一笔写加一次提交；目标 2 点亮与否只进日志的规则名。目标 2 由停设备那一步按停止设备的顺序关掉（VP0 待机、清 `DSP_IF_EN` 的 DP0 使能位、关视频流与链路、控制器下电），交回的本体在此之前先关一次。
- 入参目标没有接显示器时，没有可交回的画面，不动硬件。目标号越界（不是 0、1 或 2）同样没有可保留的口，返回 `STATUS_NOT_SUPPORTED`。
- 入参目标是第二个口、又不能保留，而第一个口没有接显示器时，两个口都不能用，返回 `STATUS_UNSUCCESSFUL`；入参目标是目标 2 而第一个口没有接显示器时同一条。
- 第一个口的连接态取 `FwScanPa` 是否可用，不取没有写入点的 `Tgt[0].Connected`。第二个口取 `PortMask` 与 HPD 去抖后的 `Tgt[1].Connected`（`driver/dispout_post.c`、`driver/dispout_child.c`）。
- 未初始化的目标号按目标 0 处理。

保留第二个口时清掉 `Port1AppliedValid`、`Port1LayerBound`：VP1 此后扫描的是固件帧缓冲，不是本驱动的分配。停设备那一步不该按“本口点亮过”撤回它，否则要保留的画面会被关掉（`driver/dispout_post.c`、`driver/dispout_core.c`）。

成功交回时写一行 `disp.post: stop+release: target <入参> -> keep port <n> (<规则名>)`。规则名说明保留的口与选它的理由，行尾写两个口各自的去向：第一个口是 `on the firmware buffer` 或 `off (phy0 resets asserted after the hand back)`，第二个口是 `on the firmware buffer`、`off (closed by the device stop)` 或 `not lit (nothing to close)`，再写清帧缓冲、光标与可见性三步都已做完。第二个口没有点亮过时，不能写成被停设备关掉：没有可关的东西。清帧缓冲、光标与可见性三步各自在成功时另记一行 `disp.post: stop+release: …`，失败时各记一行 `E` 并写原因。关目标 2 的那一步另写一行 `disp.dp: target 2 output stopped for stop+release: …`，归 [DP 控制器与链路训练](../../../usbc-dp/output/controller/README.md)（`DPA-OUT-CTRL`）与[显示目标接入](../../../usbc-dp/output/target/README.md)（`DPA-OUT-TGT`）。

拒绝交回时写 `keep port none`。同一行写两个口的 `connected`、`active`、当前模式与 `clone`，再写拒绝原因；此时一笔寄存器都没有写。

## 第二个口的停机清理

停止设备与移除设备都经过 `RkgDispDestroy`（`driver/dispout_core.c`）。顺序：

1. 停热插拔线程并等它退出。
2. 本口点亮过、图层还绑着或复制还开着时，按 `RkgDispPort1Off` 的原次序分两段关输出，两段之间插着第一个口的写回。
   第一段——`RkgDispDestroy` 调 `RkgDispPort1Mute`——只做到 avmute 写入为止：关表事件（`RkgDispColorEvent(GAMMA_EV_PORT1_OFF)`）
   先做，随后 VSI 收尾，再写 avmute 但不等待。随后由 `RkgDispStop` 做第一个口的写回，其中第一个口链路设置的 100 ms
   扰码稳定等待盖过 avmute 要等的 50 ms。这一步的关表那一步（第 2b 步）在 `Port1OffTwoPhase` 为真时只关第一个口：
   `RkgDispMpoPlanesResetPort(PORT0)`、`RkgDispMpoPoolDisable(PORT0)`、`RkgDispColorEvent(GAMMA_EV_STOP, PORT0)`；
   第二个口的寄存器一笔不动，全部留给第二段。
   回来再调 `RkgDispPort1OffFinish`：在 avmute 那一步结算余下的等待（通常为 0），然后按旧路径的次序从 link off 继续——
   关链路 → 光标图层解绑（`RkgDispLayerUnbind` 内部先做 `RkgDispCursorLayerUnbind(PORT1)`）→ 叠加窗口（`RkgDispMpoPoolDisable(PORT1)`）
   → 桌面窗口解绑 → VP1 待机（背景、待机回执、接口位、CRU 写回）→ PHY1 复位 → TX_ON 恢复 → 关第二个口剩下的叠加窗口
   （`RkgDispMpoPlanesResetPort(PORT1)`，域关着时跳过）→ `RkgDispColorStop` 一次关两个口的 Gamma 表并写汇总行。
   第二段末尾这两步就是旧路径里排在 `RkgDispPort1Off` 之后的 `RkgDispStop` 关表步。
   每一口的写入次序与旧路径逐笔相同。开发板旧路径（`restart-on-klog.txt`）是 link off 48486.441477 → 光标解绑
   48486.473740 → 叠加窗口 48486.489520 → 桌面窗口 48486.505326；新路径同样是 link off 在前、光标与桌面解绑在后，
   两段之间的第一个口写回不改变第二个口的任何一笔。只有第一个口的 100 ms 与第二个口的 50 ms 并行，等待时长与出处
   不变（BSP 的 `msleep(50)`、厂商驱动的 100 ms）。终态（`ModePrepared`、`Port1AppliedValid`、`Tgt[1].Connected` 与
   Gamma 表的待重装位）在第二段末尾落到与旧路径相同。`Port1OffTwoPhase` 在第一段之后置 1、第二段末尾清 0；
   单测 `test_kmd_disp` 的 `SameStopWrites` 在两段之间也跑 `RkgDispStop`，按 MMIO 轨迹逐笔比较
   `RkgDispPort1Off` 与 `Mute+RkgDispStop+Finish` 的完整写入序列。
3. 关第二个口之前读一次 VP1 的 `DSP_CTRL` 的待机位与复制标志，记下“关之前已在待机”；关输出之后按三个事实判定，见[第二个口待机回执的处置](reference.md#第二个口待机回执的处置)。关之前不在待机、关之后也没有回执时，按显示器电源关输出的待机一步再关一次；仍没有确认时置 `Dev->Leaked`。
4. 交还第一个口的扫描地址（`RkgDispStop`）。
5. 屏蔽 VOP2 中断、排空已进入的 ISR 与已排队的 DPC、再等一次重写回线程、解映射 VOP2 / HDMI / PHY / GRF / CRU、放上下文。
6. `device.c` 调 `RkgDispDestroy`，随后释放光圈页表与内存池（`GpuPoolFree`）（`driver/device.c`）。当 `Dev->Leaked` 为真时，这两步都不释放。

条件与理由：

- 只在 `PortMask` 含端口 1、且 `Port1AppliedValid`、`Port1LayerBound` 至少一个非 0 时调关输出。没有点亮过的停止不额外写一行“已关”日志，也不访问第二个口的寄存器。保留第二个口的交回路径在 DDI 里先把这两个位清掉，那次停设备不撤回第二个口。
- 保留第二个口的交回路径把 `FirstPortModeset` 清 0，第 4 步的 `RkgDispStop` 因此不按快照写回第一个口。第一个口已经在 DDI 里关掉；写回会按快照重新执行 PHY0 与接口位的写入，把刚关掉的口重新点亮。
- `WaitHold = TRUE`：等待机在当前帧结束生效的 `DSP_HOLD_VALID` 回执。没有确认时只记一条 `W`，`RkgDispVpRestore` 仍然清 VP 状态位。
- 回执就是 VP1 的 `INT_RAW` bit6。`RkgDispVpStandby` 在等之前先清这一位，因此关输出之后读到 1 就是那一次等待确认过（`driver/dispout_vop2.c`）。
- 回执只对“这一次关才进待机”有意义。关输出之前读一次 VP1 的 `DSP_CTRL` 的待机位（bit31），并看复制标志。两者任一为真时，VP1 本来就在待机：复制模式下它从复制入口起就在待机，关输出时再置一次 standby 位不会产生新的帧结束。这一类的回执不会来，再关一次也不会来，因此按无需回执处理，不置 `Dev->Leaked`。
- 关之前不在待机、关之后也没有回执时再关一次：调显示器电源关输出五步（先关链路，再走撤回的硬件四步）里 VP_OFF 一步用的同一个函数 `RkgDispVpStandby`。它重写 `DSP_CTRL` 的 standby 位、发本口 `CFG_DONE`、清并再等回执（`driver/dispout_mode.c` 的关输出一步）。图层、PHY1 复位与 TX_ON 恢复刚做过，不重做；`RkgDispVpRestore` 在 VP1 的状态位已清 0 时是空操作，重写 standby 只能靠 `RkgDispVpStandby`。这一次关发生在接口位与 `CLKSEL_CON112` 已写回、PHY1 已复位之后，还能不能等到帧结束的回执未验证。
- 关之前不在待机、两次都没有回执时置 `Dev->Leaked`，光圈段的表与池不还给系统：VOP2 可能还在扫描该缓冲，宁可泄漏。关之前已在待机时不动硬件、不计数；关之前不在待机、关之后就读到回执时同样不动硬件、不计数。开发板实测：一次停止读到 `dsp_ctrl 0x8000000f`（bit31 已置上）、`int_raw 0x000002af`（bit6 没有置上），属于“关之前已在待机”，那次停止没有留下正在被扫描的已释放内存。
- 四处故意泄漏各自计数：可扫描内存段、显示上下文、`vop_mmu` 的分页、第二个口待机没有确认。计数是文件静态值，不随设备重启清零，因为遗漏的块与上下文都还不回来。停设备进入销毁路径时写一行 `stop device: disp leaks: …`；当 `Dev->Disp` 为空时，销毁直接返回，没有这一行。
- 重写回线程的收尾再等一次：`RkgDispStop` 的第 2 步已按 5 秒上限等过它，`RkgDispDestroy` 解映射之前再按同一上限等一次，线程可能正好做完手上那一次写回。仍不退出时，照旧保留上下文，计数进汇总行（`driver/dispout_core.c`、`driver/dispout_mode.c`）。
- 逆序里的“接口位与 CRU 写回”一步指 hdmi1 的接口位与 CRU 像素时钟源写回：`VOP_GRF` 的 `HDMITX1_EN`、`DSP_IF_EN` / `DSP_IF_CTRL` 的 hdmi1 字段、`CLKSEL_CON112` 的 `[10:9]`。它们在 `RkgDispVpRestore` 里紧随待机之后、PHY1 复位之前。HDMI 控制器的 avmute 与 TMDS 输出关停归[显示器电源](../../monitors/monitor-power/README.md)（`DSP-MON-MPWR`）。
- 这一段不写第一个口的寄存器；共享寄存器只按掩码改 hdmi1、VP1、ESMART0 的字段。保留第二个口时，第一个口的关输出在 DDI 里做，见[顺序](#顺序)第 7 条。
- 与关输出的通用入口用同一份顺序，停止路径不另写一套硬件序列。
- 这里的清理不重复做交回路径已经做过的事：清帧缓冲、确认光标、打开可见性都在 DDI 里做完，见[交回前的清理](#交回前的清理)；停设备只解映射与释放。

## 第一个口交还时的链路次序

停止设备经 `RkgDispStop` 的写回一步把第一个口交还固件（`RkgDispRestorePort0` → 写回本体 `RkgDispModeRestoreBody`，`driver/dispout_mode.c`）。换模式失败与 10 秒重写回走同一个写回本体。写回里扰码与显示器 SCDC 这一层（链路）的两步按步骤表 `RkgDispCalcPort0WbSteps`（`driver/dispout_calc.c`）排：

| 写回之后的时序 | 扰码状态 | 次序 |
|---|---|---|
| 固件时序，不要扰码（固件点成 1080p） | "开"；或"未知"而显示器声明 SCDC | 关链路 → 恢复视频端口与 PHY → 设链路（零写入） |
| 固件时序，不要扰码 | "关"；或"未知"而显示器不声明 SCDC | 恢复视频端口与 PHY → 设链路（零写入） |
| 固件时序，要扰码（固件点成 4K60） | 任意 | 恢复视频端口与 PHY → 设链路 |
| 保持当前生效模式（显示器收不下快照时序） | 任意 | 恢复（关 VP 再按生效模式点亮，点亮序列自带链路设置） |
| 保持固件时序、没有生效模式 | 任意 | 只清待机；链路计划可用时再设链路 |

- 关链路（`RkgDispHdmiQpLinkOff`：源端 `SCRAMB_CONFIG0` = 0、显示器的 SCDC `0x20` = 0、状态记"关"）排在重走 PHY0 与写回各项之前，此时 VP2 仍按本驱动的模式出图，控制器三路时钟全开。恢复之后 VP2 回到固件的状态，控制器的 ipi 与 vidqp 两路时钟关着（开发板实测 `cmu_status 0x25a`，接管时固件点亮的第一个口读到的也是这个值），时钟守卫不放行，那时再关会写 E 行 `cmu_status has clock off bits`，显示器留在"扰码开、1/40"，收不下固件的 1080p 信号。
- 每次写回在计算步骤表之后写一行 `I disp.mode: port 0 restore (<来由>): write-back steps <n>: [<第 1 步>] [<第 2 步>] [<第 3 步>] (write timing <0|1>, applied mode <0|1>, link plan ok <0|1> scramble <0|1>, scrambler state <状态>, scdc declared <0|1>)`：步骤名取 `RkgDispCalcPort0WbStepName`（`link off`、`restore vp2 and phy0`、`link set`），不足三步的位置写 `-`，括号里是给出这张表的入参。写回只在停止设备、换模式失败与排一次的 10 秒重写回时发生，这一行每次都写，不限次。
- 关链路之前写一行 `disp.mode: port 0 restore (<来由>): link off first: …`，随后 `disp.hdmi` 写 `link off` 的结论行（`scdc tmds_config … -> 0x00, scramb_config0 wrote 0, state off`）；恢复之后的设链路一行是 `scrambler state is already off: nothing written`。
- 不置 avmute：写回不恢复控制器的寄存器（时钟关着，hdmi0 块整块跳过），置上的 avmute 会一直留给固件。
- 时钟守卫不放宽：关链路这一步本身时钟已关时（例如换模式在第 1、2 步失败、VP2 已进待机），状态"开"仍按失败写 E 行。
- 固件时序要扰码时不先关：关了之后恢复完时钟关着，开不回来。
- 判据与关输出同一份 `RkgDispCalcLinkSteps`，见 [HDMI 2.0 高码率 › 关扰码与清显示器的 SCDC](../../hdmi/hdmi20-tmds/design.md#关扰码与清显示器的%20SCDC)。

## 启动时第二个口的遗留收尾

`RkgDispStart` 经 `RkgDispPort1Preflight` 做启动预检。当 `PortMask` 含第二个口时，纯函数 `RkgDispCalcPort1StartCleanup` 只在三个条件同时成立时选中收尾：`DSP_IF_EN` 的 hdmi1 使能位仍置上、掩码后的 HPD 为高、除 `hdmi1_free` 外没有缺项。当 `Hdmi1Port` 为 0 时保持只读（`driver/dispout_calc.c`、`driver/dispout_mode.c`）。

通用撤回在新驱动首次启动时有覆盖缺口：显示上下文里的 `Disp->Desk.VpEntry[1].Stage` 为 0（上下文分配时清零），`RkgDispPort1Off` 调用的 `RkgDispVpRestore` 直接返回，不执行 `DSP_IF_EN` 的接口恢复，旧 hdmi1 使能位因此仍在（`driver/dispout_vop2.c`）。启动专用路径在收尾后补清这一位；其它预检调用方不变。

1. 写一行启动收尾日志，包含 `dsp_if_en`、HPD 与其它缺项数。
2. 拿 `Disp->Lock`，调 `RkgDispPort1Off(Disp, TRUE)`，复用拔线关输出的步骤（VP1 在出时序时先置 avmute，再关链路，再走撤回的硬件四步）。这段只写第二个口的字段，不写第一个口。
3. 仍在这把锁里再读 `DSP_IF_EN`。`DSP_IF_EN` 的其他写者（视频端口一层的点亮与撤回、第一个口的整组写回）都持这把锁，读、算、写、读回放在锁里，与热插拔线程或提交交错时不会丢位。若 hdmi1 使能位仍置上，用 `RkgDispCalcPort1StartClearHdmi1` 计算清位后的整字，写回并再次读回。纯函数只清 bit5，包括第一个口字段在内的其它位全部保留。日志写清位是否成功、写前值、写入值与读回值；读回值等于写入值才算成功。
4. 放锁，再运行一次完整预检。成功则继续点亮；仍有缺项时用一行 `W` 写全部预检取值，不再重复收尾。

HPD 一直为高时不会有新的热插拔边沿。启动收尾因此不能只靠热插拔线程补做。热插拔、换模式与显示器电源恢复仍然经过不带启动收尾的预检入口（`driver/dispout_mode.c`）。

## 数据来源

| 字段 | 值 | 理由 |
|---|---|---|
| `PhysicAddress` | `FwScanPa`，接管读回的 ESMART2 MST | 交回的是固件帧缓冲；主表面在随后的停设备里被释放，系统不能拿它画 |
| `Width`、`Height`、`Pitch` | 接管时选定的初始模式（`AcquireInfo`） | 这组值描述 `FwScanPa` 上的画面 |
| `ColorFormat` | 初始模式的格式，只保留 `X8R8G8B8` 与 `A8R8G8B8` | 文档只允许这两种 32 位格式 |
| `TargetId` | 选择结果 `Keep.Target`，与真正保留的口一致；`D3DDDI_ID_UNINITIALIZED` 在纯函数里已按目标 0 处理 | 系统要的是还留着的那个目标 |
| `AcpiId` | 保留第一个口且回执成功时沿用回执值，否则 0 | 目标不是独立的 ACPI 设备时文档要求填 0 |
| 清黑范围 | 同一组 `Width`、`Height`、`Pitch`：整块等于行距 × 高，每行写宽 × 4 字节 | 清的就是马上要报告出去的那块缓冲，不用主表面的几何 |

不用 `Src[0].Mode`：提交的模式只记账，本阶段不改第一个口的时序，按它报告会和正在扫描的缓冲对不上。回执与读回不一致时，接管已经把模式定成回执、扫描地址定成读回；交回沿用同一组值。清黑范围也用这同一组值，清完的画面与报告出去的几何一致。

## 返回码

| 返回码 | 条件 | 系统的后续动作 |
|---|---|---|
| `STATUS_SUCCESS` | 写回确认、帧缓冲已清、光标已关、保留口可见、信息已填、设备已停 | 不再调 `DxgkDdiStopDevice` |
| `STATUS_NOT_SUPPORTED` | 两个口都亮、入参目标没有接显示器，或目标号不是本驱动的 0 与 1：不能在保留一个口的同时收尾另一个口，或没有可保留的画面 | 调 `DxgkDdiStopDevice` |
| `STATUS_UNSUCCESSFUL` | 没有显示上下文、没接管、两个口都不能用、写回未确认、第一个口没有关成、模式不可用、清黑范围不合格或映射失败、光标没有确认关掉、保留口没有点亮、停设备失败 | 调 `DxgkDdiStopDevice` |

当没接管或写回没有确认时，返回失败而不是一个没有核实的地址：系统会直接往那个地址画。清理没有做成时同样返回失败：系统会在那块缓冲上继续画。

返回码左右不了系统撤不撤基本显示适配器：

- dxgkrnl 写回退状态的那一步（`DpiFdoStopDeviceAndReleasePostDisplayOwnership`）在成功与失败两条支路汇合之后才执行，写入的值与返回码无关；拉起回退的判据在 `DpiFdoHandleStopDevice` 里，只看它自己的停设备标志、MSBDD 锚定设备与回退状态（见[适配器启动](../../../external/dxgkrnl/adapter-startup.md#撤销回退的门)）。
- 返回码只决定 POST 槽的内容：`STATUS_SUCCESS` 且宽度非 0 时保留本驱动报告的几何（这是下一次启动 `DxgkCbAcquirePostDisplayOwnership` 取得真实几何的唯一来源），宽度 0 时目标号写成 `-3`，失败时整槽清零并把目标号写成 `-1`。
- 因此交回时返回 `STATUS_NOT_SUPPORTED` 换不来撤销基本显示适配器，只会让下一次启动丢掉几何。单口那一条继续返回成功并填真实几何。
- 两个口都亮时的拒绝（`both ports are lit`）与本模块以外的装包判定互不影响：那条规则只看两个口在活动拓扑里的状态（`Active`，不是连接态 `Connected`），拒绝之后系统改调 `DxgkDdiStopDevice`，两个口各自收尾；这条规则不因[热更新流程与检查](../../../install/hot-update/procedure/README.md)新加的两条判据而改变。
- 但交回被拒不等于系统不留基本显示适配器：撤不撤只看 dxgkrnl 自己的回退状态机（上面三条），与这一次交回有没有被拒无关。开发板实测一次两个口都亮的原地升级（复制拓扑，两个口都 `active=True`）：交回按设计被拒（`keep port none (both ports are lit; accepting the hand back would leave the other port without cleanup); port 0 connected 1 active 0 mode 1920x1080, port 1 connected 1 active 1 mode 1920x1080, clone 0`），装完包拓扑里仍列出 `ROOT\BASICDISPLAY\0000`（适配器 `00000000:0000BAA1`，它那 1 条路径 `targetAvailable=False` 没有列进桌面位置），新映像的 `disp.post: acquire` 行是 `w 0`、`target 4294967295`；重启 GPU 设备一次后拓扑才只剩本驱动一台适配器。另一次两个口都亮的回归（与只接第一个口的那次升级在同一次开机里）没有见到基本显示适配器留下——两种都出现过，两个口都亮不构成“系统一定不留基本显示适配器”。以上是旧判据（`Connected`）的实测：按 `Active` 的新判据，同样这一行 `port 0 connected 1 active 0` 不再算“两个口都亮”，交回改为保留 port 1（它的 1920×1080 等于固件帧缓冲）、按关输出步骤关掉 port 0，不再由系统改调普通停设备。

## 并发、IRQL 与加锁

- 只在 PnP stop 的 PASSIVE 上下文运行 [网页: 同一页]。
- 本 DDI 本体只在关第一个口那一步借一次 `Disp->Lock`，其余步骤不获取锁，与 `RkgDispStop` 同口径：此刻 dxgkrnl 不会并发调显示 DDI，两条重写回线程也已由 `RkgDispStop` 停掉。目标选择只读 `Tgt[]`、`PortMask`、`Port0Applied*`、`Port1Applied*` 这些软件状态。
- 再关第二个口的那一次借 `Disp->Lock`，与 `RkgDispPort1Off` 同口径：它改本口寄存器并发一笔 `CFG_DONE`。
- 清帧缓冲只访问固件帧缓冲的物理内存，不访问 VOP2 映射，也不获取锁：它用自己的一次性映射（写合并），写完解映射。这段内存在 PASSIVE 下写约 8 MiB，期间没有别的写入方。
- 光标与可见性两笔各是 VOP2 寄存器 `WIN_EN` 一位的读改写（以软件缓存为底）加一笔该口的 `CFG_DONE`，经中断同步写入（`RkgDispVop2CommitSync`），与翻页串行；不获取 `Disp->Lock`。两步共用 `RkgDispPostWinEnable`：已是要的状态时不写，写了就等提交位自清再读回。
- `RkgDispDestroy` 里的第二个口清理经 `RkgDispPort1Off`，由它自己持 `Disp->Lock`。持 `Disp->Lock` 时不获取 GPU 的 `CtlLock`；这里的方向相反（调用者已持 `CtlLock`），与 `RkgDispStart` 调接管入口同一口径。
- `RkgDispStop` 幂等。停设备时 `RkgDispDestroy` 会再调一次，第二次只记一行“已经是固件地址、不写”。清帧缓冲、光标与可见性不做第二次：本 DDI 只在成功返回前做一次，返回成功之后系统不再调 `DxgkDdiStopDevice`。
- 本模块不在 DIRQL 运行，不涉及非分页内存与自旋锁。

## 前置条件与被依赖

- StartDevice 已经建好 `RKG_DISP` 并映射 VOP2；`Disp` 为 NULL 时不交回。
- [接管开机画面](../boot-takeover/README.md)（`DSP-BOOT-TAKE`）已经填好 `AcquireStatus` 与 `AcquireInfo`。
- 接管成功，`FwScanPa` 可用（非 0、小于 4 GiB、页对齐）。
- 被依赖：无。系统拿回信息后由通用显示驱动接管画面。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 回固件帧缓冲，不回主表面 | 返回之后系统直接拿这个地址画，而主表面随后会被停设备释放 | 返回 `Src[0].ScanPa` | 维护者决定 |
| 写回后读回核对 | `RkgDispStop` 不返回状态，只有读回能证明地址真的生效 | 调完就认为交还成功 | 代码：`RkgDispPostStopAndRelease`（`driver/dispout_post.c`） |
| 在 DDI 里停设备 | 当返回成功时，系统不再调 `DxgkDdiStopDevice`，设备不会停 | 只写回、等系统再停 | [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_stop_device_and_release_post_display_ownership] |
| 任一步不能确认就返回失败 | 假信息会让系统写进别人的内存 | 返回零或上一次的模式 | [网页: 同一页] |
| 交回继续返回成功并填真实几何 | 返回码不进入系统的回退状态机（成功与失败两条支路在写状态之前汇合），而这份几何是下一次启动 `DxgkCbAcquirePostDisplayOwnership` 取得真实宽高的唯一来源 | 单口时故意返回失败或宽度 0，想让系统撤销基本显示适配器 | 代码：`RkgDispPostStopAndRelease`（`driver/dispout_post.c`）；dxgkrnl 的 `DpiFdoStopDeviceAndReleasePostDisplayOwnership` 与 `DpiFdoHandleStopDevice`，见[适配器启动](../../../external/dxgkrnl/adapter-startup.md#撤销回退的门) |
| 按入参目标能不能保持画面选保留的口 | 系统传的是它想留的目标；只认目标 0 时开发板上返回失败，升级期间黑屏 | 固定只保留第一个口 | 开发板实测 |
| 两个口都亮时拒绝交回 | 交回只保留一个口，另一个口没有收尾；普通停设备能按逆序收尾两个口 | 保留一个口并让另一个口保持原状态 | 开发板实测 |
| 启动只针对 hdmi1 占用补一次收尾与单位清位 | HPD 持续为高不会产生新边沿；新驱动静态 `Stage` 为 0 时通用撤回不会清旧使能位 | 只等热插拔、所有预检失败都写硬件，或清整个 `DSP_IF_EN` | 开发板实测 |
| 保留第二个口时改它的视频端口，不改模式 | VP1 的时序按已应用的模式写，改模式要经过换模式步骤表；改 MST 是一笔写加一笔提交 | 为交回重配第二个口的时序 | 代码：`RkgDispPostStopAndRelease`（`driver/dispout_post.c`） |
| 保留第二个口且桌面是 AFBC 时先写整张线性表 | CLUSTER1 的格式、行距与 AFBC 使能位还是 AFBC 的，只写 MST 会按 AFBC 取数，固件画面显示不出来 | 只写 MST，指望下一次提交重写窗口 | 代码：`RkgDispSwitchDesk`（`driver/dispout_vop2.c`） |
| 第一个口不单独处理 | `RkgDispStop` 的写回先把桌面窗口换回 ESMART2，再整组写回；ESMART2 只有线性表 | 在交回路径里另写一套第一个口的线性表 | 代码：`RkgDispPort0DeskSwitchTo`（`driver/dispout_vop2.c`） |
| 停止设备先关叠加再交回 | 叠加窗口会盖住交回后的固件画面；关窗口排在整组写回之前，写回不会重新打开它们 | 交回之后再关叠加 | 代码：`RkgDispStop` 的关 Gamma 表一步（`driver/dispout_core.c`） |
| 保留第二个口时清掉它的三个状态位 | VP1 此后扫描固件帧缓冲，停设备的撤回会关掉要保留的画面 | 保留标志、让停设备撤回第二个口 | 代码：`RkgDispPostStopAndRelease`（`driver/dispout_post.c`） |
| 保留第二个口时关掉第一个口 | 第一个口写回后仍然出画面，不关它两台显示器显示同一张固件画面 | 只留第二个口、第一个口继续出画面 | 代码：`driver/dispout_mode.c` 的 `RkgDispPortPowerOff` |
| 关掉第一个口之后把 `FirstPortModeset` 清 0 | 销毁路径的写回会按快照重新执行 PHY0 的初始化，把刚关掉的口重新点亮 | 留着标志、让停设备再写回一次 | 代码：`driver/dispout_calc.c` 的写回表 |
| 格式白名单，其它按 `A8R8G8B8` | 文档只接受两种 32 位格式；VOP2 图层只识别 32 位 RGB | 原样回报执里的任意格式 | 代码：`RkgDispPostStopAndRelease`（`driver/dispout_post.c`） |
| 几何取接管模式，不取最近提交模式 | 本阶段没有改第一个口的时序 | 返回 `Src[0].Mode` | 代码：`RkgDispPostStopAndRelease`（`driver/dispout_post.c`） |
| 清帧缓冲每次映射一次，不常驻 | 这块内存只在交回时用一次；常驻映射要多一段生命周期与释放路径 | 接管时记下帧缓冲的 CPU 映射 | 代码：`RkgDispPostClearFw`（`driver/dispout_post.c`） |
| 写合并映射，逐行 32 位写零 | 帧缓冲是设备内存，写合并不做读改写；8 MiB 用非缓存逐字节写太慢 | `PAGE_NOCACHE` 加 `RtlZeroMemory` | 维护者决定 |
| 光标与可见性都读回核对 | 两笔都是读改写影子寄存器，提交没有被取走时读回能看出来 | 写完就算 | 代码：`RkgDispPostWinEnable`（`driver/dispout_post.c`） |
| 可见性写保留口当前的桌面窗口 | 第二个口的桌面按 `DeskCluster` bit1 可以是 CLUSTER1；固定写 ESMART0 会打开一个几何与地址都是旧值的窗口，CLUSTER1 本身仍不可见 | 第二个口固定写 ESMART0 的 `REGION0_CTRL` | 代码：`RkgDispCalcPostClean`（`driver/dispout_calc.c`） |
| 清黑范围设 256 MiB 上限 | 宽高行距来自系统，坏值下映射几百 MB 只会失败得更晚 | 不设上限 | 代码：`RkgDispCalcPostClean`（`driver/dispout_calc.c`） |
| 清黑范围写成纯函数 | 范围、上限与窗口号要能主机单测；调用方只做映射与写 | 在 `dispout_post.c` 里就地计算 | 代码：`RkgDispCalcPostClean`（`driver/dispout_calc.c`） |
| 待机没有确认时再关一次，不直接释放 | 待机没有生效时 VP1 可能还在取扫描缓冲，释放会让 VOP2 读已还给系统的内存 | 没有确认也释放 | 开发板实测 |
| 关之前已在待机时按无需回执处理 | 复制模式下 VP1 从复制入口起就在待机，再置一次 standby 位不会产生新的帧结束，回执不会来；与“要求进待机但没有回执”混在一起，每次停设备都判成泄漏 | 只看回执、不看关之前的待机位 | 开发板实测 |
| 待机回执的判定写成纯函数 | 判定表要能主机单测；改了判定，单测就直接失败 | 在 `dispout_core.c` 里就地判定，单测另写一份同样的表 | 代码：`RkgDispCalcPort1HoldAction`（`driver/dispout_calc.c`） |
| 再关一次只补待机那一步 | 图层、PHY1 复位与 TX_ON 恢复刚由关输出做过；`RkgDispVpRestore` 在状态位清 0 后是空操作，重写 standby 只有 `RkgDispVpStandby` 做 | 再调一次 `RkgDispPort1Off` | 代码：`driver/dispout_vop2.c` |
| 仍没有确认时保留块与池 | 宁可泄漏也不释放：VOP2 还在扫描的块不能还给系统 | 记一行日志后仍然释放 | 代码：`RkgDispPort1StandbySettle`（`driver/dispout_core.c`） |
| 写回那一档收不下时只把扫描地址交回固件帧缓冲，不写快照的时序 | 当前这台显示器收不下快照那份时序时，整组写回会把一台收不下的显示器逼到不识别信号；交还的规则（地址、读回核对、清帧缓冲、可见性）一律不变 | 整组写回 | 开发板实测 |
| 泄漏计数放文件静态、不清零 | 遗漏的块与上下文都不会还回来，反复热更新时要看到累计 | 每次停止清零 | 维护者决定 |
| 泄漏汇总写在 `dispout_core.c` | `RkgDiagLogCounters` 与 `RKG_DIAG_LINE` 是 `ddi.c` 的 static，本模块不改那个文件 | 加进 `ddi.c` 的 `stop device:` 汇总 | 代码：`RkgDispStopSummary`（`driver/dispout_core.c`） |
| 重写回线程收尾再等一次 | 线程可能正好做完手上那一次写回；同一取消事件、同一 5 秒上限 | 第一次没有等到就保留上下文 | 代码：`RkgDispDestroy`（`driver/dispout_core.c`） |
| 分页在 `RkgDispDestroy` 里关，不在这条 DDI 里关 | 两个口都换成固件地址之后才关；本 DDI 的清帧缓冲与置可见性只写 CPU 与使能位 | 在 DDI 里、保留第二个口换地址之前关 | 代码：`RkgDispIommuHandback`（`driver/dispout_core.c`） |
| 交回核对不通过时不关分页、留表与缓冲 | 分页一关，那个窗口按物理地址读；与光圈段"写回没确认就留着表与缓冲"同一口径 | 核对不通过也关分页 | 代码：`RkgVopMmuCalcHandbackCheck`（`driver/vopmmu_calc.c`） |
| 窗口核对通过而某组停在页错误态进不了停顿时，以强制复位完成关分页 | 未映射 IOVA 的残留读请求在收到命令 5 后立即再次触发页错误，硬件在 `PAGE_FAULT_ACTIVE` 下忽略进入停顿命令；此时使能窗口均已在恒等窗口内，强制复位可将该组清回无故障的关闭态并正常拆表，避免泄漏页表与内存池 | 进入停顿超时即放弃关分页并留表：重启设备后残留故障组与泄漏池会使设备无法恢复 | `[参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:421-445、:510-544]`；代码：`RkgVopMmuStopCb`（`driver/vopmmu_calc.c`） |
