# 显示器电源的设计

本文件写关停与恢复的步骤表、执行顺序、恢复的细节、失败处置、并发规则、关闭期间的事件表与开关门槛。

## 概述

两个入口先按端口、方向与标志从 `RkgDispCalcPowerSteps` 取一张步骤表，再逐步执行；某一步失败时按 `RkgDispCalcPowerFail` 处置。关闭期间其余路径先查询 `RkgDispCalcPowerEvent`，再按返回值决定硬件动作做不做。

系统关开显示器的请求有两个来源：子设备电源请求（D3 与 D0），与时序提交里每条路径的 `Active` 位。两个来源都经共用入口 `RkgDispPortPowerRequest` 调上面两个入口，见[调用方的流程](#调用方的流程)。

## DSP-MON-MPWR-STEPS 步骤表与扫描地址

### 触发条件

当显示器电源请求经共用入口转到 `RkgDispPortPowerOff` 或 `RkgDispPortPowerOn` 时，入口按端口与当前状态取表。

### 流程

| 端口与方向 | 条件 | 步骤 |
|---|---|---|
| 端口 0 关停 | — | 核对、置 avmute、关链路、关叠加窗口、光标窗口与桌面窗口、VP 关、PHY 关 |
| 端口 0 恢复 | — | 核对、点亮（请求模式 → 1080p60 回落）、扫描地址 |
| 端口 1 关停 | — | 置 avmute、关链路、关图层、VP 关、PHY 关、TX_ON 关 |
| 端口 1 恢复 | — | 核对、点亮（请求模式 → 1080p60 回落）、绑图层、扫描地址 |
| 端口 1 恢复 | VP1 仍由本驱动点着（`RKG_DISP_PWR_F_LIT`） | 先执行端口 1 关停的六步，再接上面那一行 |

- 标志 `RKG_DISP_PWR_F_OFF` 取 `PortPowerOff[Port]`。请求方向与它相同时（已关再关、已开再开），表为空，一笔不写。
- 端口 0 与端口 1 的恢复都不再区分“有没有生效模式”的步骤表分支：没有生效模式或未连接时由恢复核对一步返回 `DONE`（不点亮、算成功）。端口 0 不看 `F_LIT`，端口 1 关停也不看 `F_LIT`。两个口各有自己的 VP 与像素时钟，端口 1 的恢复不等端口 0。
- `F_LIT` 取 `RkgDispVpLit(1)`：VP1 的点亮记录还在。显示器电源关停执行过“VP 关”，这一格是假；恢复路径只把 `PortPowerOff[1]` 记成 1、没有执行关停时，这一格是真。
- 一张表最多 10 步（`RKG_DISP_PWR_STEP_MAX`，`F_LIT` 的端口 1 恢复：关停六步加恢复四步）。

恢复的最后一步重写桌面窗口（`RkgDispPowerScan` → `RkgDispDeskRewrite`，`driver/dispout_flip.c`）：缓冲取传入本口的源（`Tgt[Port].Feed`）最近一次翻页记下的主表面（`RKG_DISP.Flip.MainBuf`：地址、所属提交号、分配的宽高、行距、长度、布局与格式；口关着时收到的翻页同样记下），写法与翻页同一个判定（`RkgDispCalcDeskFlipPlan`）：配得上描述写整张表，窗口不归本驱动描述时只写地址，配不上（例如 Commit 换过模式、缓冲属于更早的提交）时不写本口。换模式第 6 步关着的窗口在这一步按新几何打开，不等下一次翻页；第二个口没有绑桌面时不写。

端口 0 恢复时的图层几何由 `RkgDispCalcPowerPort0Geom`（`driver/dispout_calc.c`）按三级次序求解：

1. 优先采用已记录的完整窗口几何 `Port0Geom`（要求 `Port0GeomValid` 非 0、`Port0Geom` 经 `RkgDispCalcPowerPort0Record` 核对目标有效区与生效模式 `Port0Applied` 一致、缩放计划有效且源尺寸与行距满足窗口寄存器约束），来源记为 `recorded geometry`。
2. 无有效 `Port0Geom`、而传入本口的源（`Tgt[0].Feed`）存在有效提交模式（`Src[Feed].Mode` 的宽高与行距均非 0）时，以源宽高与行距为源、以生效模式有效区为目标，经 `RkgDispCalcPort0Geom` 计算完整几何与缩放因子（源与目标尺寸不同且记下的 `Port0Scaling` 为 0 或 `IDENTITY` 时按未指定解析，由缩放计划计算拉伸或缩小因子），来源记为 `source mode fallback`。若源提交模式存在但自身不满足行距或窗口类倍率上限，返回失败而不回退到陈旧窗口记录。
3. 既无有效 `Port0Geom` 也无源提交模式时，经既有 `RkgDispCalcPowerPort0Layer`（`Port0Win` 优先，未知时取生效模式与 `Port0AppliedPitch`）与 `RkgDispCalcPort0Geom` 计算，来源记为 `window fallback`。`RkgDispCalcPort0WinPack` 本身的行距校验规则保持不变。

### 失败处置

`RkgDispCalcPowerFail` 定某一步失败之后怎么办：

| 端口 | 失败的步骤 | 处置 |
|---|---|---|
| 0 | 核对 | 停止。关停一笔未写或未写成，端口仍然出图，`PortPowerOff` 不置；上电核对失败（如 `FirstPortModeset` 为 0 或 VOP2 未映射）一笔不写 |
| 0 | PHY 关（停止出图已做成） | 停止，`PortPowerOff` 置 1：口已不再扫描，下一次唤醒按关着的口重新点亮。PHY 与接口位可能仍是关停中途的状态，唤醒的重做点亮会覆盖它们 |
| 0 | 点亮 | 停止，按关输出收口（执行端口 0 关停硬件步骤，与热插拔拔掉共用 `RkgDispPort0ClearCacheAndModesLocked` 清空目标 0 的 EDID 缓存与模式表并置 `Port0EdidTried` = 1，清 `Port0AppliedValid`、`Port0GeomValid`、`Tgt[0].Connected` 并置 `Port0LeftOff` = 1），登记在离开时序提交与子设备电源 DDI 后由热插拔线程（或工作项）上报断开；不在运行中写回固件快照，不排 10 秒重写回 |
| 0 | 扫描地址 | 记下，继续执行 |
| 1 | 核对、点亮 | 停止，按关输出收口（`Tgt[1].Connected` = 0），由调用方在锁外报告断开 |
| 1 | 绑图层、扫描地址 | 记下，继续执行 |

- 端口 1 关停的六步没有失败：各自可重复调、失败时自己写日志。
- 关停结束时 `PortPowerOff` 记不记，不只看有没有失败：纯函数 `RkgDispCalcPowerOffAfter(Failed, VpOffDone)` 在“没有失败”或“停止出图（`RKG_DISP_PWR_STEP_VP_OFF`）那一步回了 `RKG_DISP_PWR_RES_OK`”时回 1，否则回 0。停止出图做成之后口不再扫描，后面一步（例如 PHY 关）失败也记成关着：`dispout_core.c` 的 IOMMU 交还据此判“不在扫描”，下一次唤醒的步骤表按关着的口排、会重新点亮；停止出图没做成时口可能仍在扫光圈地址，记成开着。
- 留下的缺口：停止出图这一步本身失败时，口仍记为开着，下一次唤醒的步骤表为空、不做事。这一步现在的实现不回失败（写不进去时只写日志），真实硬件状态要上板才能看到，本设计不处理。
- 恢复不管成败都清 `PortPowerOff` 与 `PortResumeRetry`：失败时两个口都已按关输出收口（端口 0 同时置 `Port0LeftOff` = 1）。恢复接管入口在自己这一次失败时把 `PortPowerOff` 与 `PortResumeRetry` 重新置 1，见[恢复接管留下的待重试](#恢复接管留下的待重试)。
- 两个入口返回 TRUE 而 `Why` 非空，表示恢复走了 1080p60 回落（端口 0 或端口 1 均适用），`Why` 是首次尝试失败的原因。

### 并发与加锁

- IRQL：任意。
- 纯函数不取锁、不分配内存。

## DSP-MON-MPWR-EXEC 关停与恢复的执行

### 触发条件

当显示器电源请求经 `RkgDispPortPowerRequest` 分派进来时执行。

### 流程

每步执行的函数：

| 步骤 | 端口 1 | 端口 0 |
|---|---|---|
| 核对 | 恢复时：`Tgt[1].Connected`、有没有要恢复的输出、`RkgDispPort1PreflightEx(Disp, FALSE)` | 开关、VOP2 主窗；恢复时另核 `RkgDispPort0Connected` 与 `Port0AppliedValid`（任一为 0 时回 `DONE` 不点亮）；关停时另核快照与重走时钟（停止设备交还固件用） |
| 置 avmute | `RkgDispHdmiQpAvmuteSetBegin(1)`、`RkgDispHdmiQpAvmuteSetSettle(1)`（VP1 在出时序时）：`PKTSCHED_PKT_CONTROL0` = 1、`GCP_TX_EN`，等 50 ms；置不上不判失败 | `RkgDispHdmiQpAvmuteSetBegin(0)`、`RkgDispHdmiQpAvmuteSetSettle(0)`，同左 |
| 关链路 | `RkgDispModeLinkOff(1)`：关闭扰码、清除显示器 `0x20` | `RkgDispModeLinkOff(0)`，同左（经 hdmi0 访问白名单与一次性准备只读核对） |
| 关图层 | `RkgDispLayerUnbind(ESMART0, 1)`，`Port1LayerBound` 清 0 | 关闭叠加窗口、光标窗口与当前桌面窗口 |
| VP 关 | `RkgDispModeVpOff(1, WaitHold = TRUE)`：撤回 VP1 | `RkgDispModeVpOff(0, WaitHold = TRUE)`：VP2 进待机并等 `DSP_HOLD_VALID`，接口位与 dclk 源保持 |
| PHY 关 | `RkgDispHdptxStopCleanup(1)` | `RkgDispHdptxPhyPowerOff(0)`，`Port0PhyTouched` 置 1 |
| TX_ON 关 | `RkgDispHdmiQpTxOnRestore(1)`，一次性准备标记清掉 | — |
| 点亮 | 换模式的尝试循环 `RkgDispPort1TryLocked(Port1Applied, 没有提交前的模式)`：失败按 1080p60 再试 | 按 `RkgDispCalcPort0PowerOnNextTry` 循环（请求模式 → 1080p60 回落），经内部纯尝试函数 `RkgDispPort0TryModeLocked` 点亮（共用 `RkgDispModeProgram(0, …)`，不写回快照、不排 10 秒重写回） |
| 绑图层 | `RkgDispPort1Bind(Tgt[1].Feed)` | — |
| 扫描地址 | 源最新的地址，已在扫就不写 | 同左，与翻页共用桌面窗口重写判定 |

- 每步写一行 `disp.power:` 日志。失败行写出对象、字段与取值；同一原因只写第一次 `W`，之后降为 `D`，计数照加。
- 两个口的关停都以置 avmute 开头（端口 0 在核对之后）：BSP 在关 PHY 之前写 `PKTSCHED_PKT_CONTROL0` = 1 再等 50 ms，显示器先收到静音的 GCP 再失去信号 [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:3234-3238、4103-4105]。换模式同样先置 avmute（BSP 换模式路径的 `set avmute`），点亮序列末尾清 avmute。
- 两个口的关停都将关链路（`RkgDispModeLinkOff`）排在置 avmute 之后、关图层与停 VP（撤回 VP1 或使 VP2 进入待机）之前。端口 1 关停的六步与拔线入口 `RkgDispModeOffLocked` 的硬件部分顺序相同。当 VP 停止出时序时，本口控制器的 `ipi` 与 `vidqp` 两路时钟关闭，时钟守卫不再放行控制器寄存器写入，源端扰码无法关闭，显示器的 SCDC `0x20` 会停留在“扰码开、1/40”，随后切入不扰码的低速率模式时显示器无法解码。因此，两个口都在停止 VP 之前关闭链路，使源端扰码与显示器 `0x20` 在时钟保持打开期间清零。Linux 同样先关闭桥接器再停止视频端口 [推断]。
- 两个口的关链路共用同一份写入决定（`RkgDispCalcLinkSteps`）与时钟守卫判定（`RkgDispCalcLinkOffCmuPlan`）。当扰码状态为“关”，或状态为“未知”且显示器未声明 SCDC 时，驱动不写入任何寄存器；当状态为“未知”且本口时钟已关闭时，驱动不写入任何寄存器且不判为失败，状态保持“未知”；当状态为“开”且显示器声明 SCDC、真实 HPD 为高且三路时钟均打开时，驱动将源端 `SCRAMB_CONFIG0`（`0x960`）写入 0，并将显示器 SCDC `0x20` 写入 `0x00`。端口 0 的每次控制器与 I2CM 访问均经过 `RkgDispCalcHdmi0Access` 白名单与一次性准备只读核对，且当 `FirstPortModeset` 为 0 时不访问 hdmi0。唤醒时端口 0 从“关”或“未知”状态起步，点亮路径按既有规则重写显示器 `0x20`（`0x00 -> 0x03`）。
- 端口 0 关停在关链路之后依次执行关窗口（叠加窗口、光标窗口与桌面窗口 `RkgDispModePort0DeskOff`）、VP2 进入待机并等待 `DSP_HOLD_VALID` 回执、置位 PHY0 三个复位，与切换显示模式遵循相同的“先停止出图、再停止像素时钟”顺序，在停用 CRTC 之前先停用其上的平面 [参考: ext-src/linux-mainline-vop2/rockchip_drm_vop2.c:1011-1050]。窗口关闭失败时不判为步骤失败，因为随后的 VP2 待机使 VP2 停止取数，失败原因写入该步日志细节。关停在第 4 步关闭窗口、第 5 步使 VP2 进入待机，唤醒经切换显示模式点亮时，第 1 步在进入待机前关闭窗口读到“VP2 在待机、窗口已关”（`RkgDispCalcPort0CloseWait` 的 `SKIP`），不写入寄存器也不等待；第 6 步重新记录窗口描述，由翻页按新描述重新打开窗口，见[第一个口的模式切换 › 进待机之前关桌面窗口的三种情形](../../hdmi/port0-mode-switch/design.md#进待机之前关桌面窗口的三种情形)。
- 单独关 TMDS 输出没有参考依据，不用。

### 关停不清什么

- 端口 1 关停不改 `Tgt[1].Connected`、`Port1Applied`、`Port1AppliedValid` 与源的地址记录。拔线入口 `RkgDispModeOffLocked` 会把它们清掉；关停不能清，因为恢复按它们重做，系统也不应看到断开。
- 端口 1 关停只清两样：`Port1LayerBound`（ESMART0 确实关了，恢复时重新绑）与一次性准备标记 `RKG_DISP.LightUp.ModePrepared`（TX_ON 已恢复，恢复时点亮要重做 GRF 复用与 TX_ON）。
- 端口 0 关停把 `Port0PhyTouched` 置 1：PHY0 已不是快照里的样子，之后的写回先按快照时钟重新锁定 PHY0。
- 关停期间 `RkgDispVpLit(1)` 是 FALSE（VP1 已撤回）。端口 0 不出帧，`VsyncCount` 不涨。

### 恢复的细节

端口 1：

- 核对先看要不要点亮：`Tgt[1].Connected` 为 0，或 `Port1AppliedValid` 为 0 时，回“没有要恢复的输出”，不点亮，算成功。
- 再做接上路径的完整前提核对（`hdmi1_free` 参与判定）。关停时 VP1 已撤回，`DSP_IF_EN` 的 hdmi1 位写回了进入前值，因此核对能过。
- 恢复路径只把 `PortPowerOff[1]` 记成 1、没有执行关停时，VP1 的点亮记录还在，`DSP_IF_EN` 的 hdmi1 位是本驱动自己置的。这时表里含 `F_LIT`，核对之前先执行一遍关停六步，撤回 VP1 把那一位写回进入前值。不撤回时，完整核对会把这一位读成“固件在用 hdmi1”；就算放过核对，`RkgDispVpLightUp` 也会因 VP1 已点亮而拒绝。
- 关停六步里的关链路在恢复路径上多半遇到本口时钟已关：扰码状态由恢复入口重置成“未知”，`RkgDispHdmiQpLinkOff` 对“未知加时钟关着”一笔不写、不算失败，留给接着的点亮按“未知”写源端与显示器。
- 点亮按 `Port1Applied`，与换模式是同一个尝试循环（`RkgDispPort1TryLocked`，先后由 `RkgDispCalcPort1NextTry` 定，没有提交前的模式），失败处置也相同：请求的模式失败按 1080p60 再试一次，都没点亮时步骤表停下、按关输出收口并报断开。1080p60 点亮了就把 `Port1Applied` 改成它；之后绑图层的核对会因提交模式对不上而不绑，等下一次 Commit。复制与扩展用同一张表：第二个口由 VP1 按自己的时序出图。
- 核对或点亮失败：按关输出收口，`Tgt[1].Connected` = 0，调用方报告断开。

端口 0：

- 核对（`RkgDispPowerCheck`）：先核 `FirstPortModeset` 非 0 且 `Vop2` 已映射（不满足返回失败、一笔不写）；再核连接态（`RkgDispPort0Connected`）与 `Port0AppliedValid`，任一为 0 时返回“没有要恢复的输出”（`DONE`），不点亮、记 `Port0AppliedValid = 0` 并置 `Port0LeftOff = 1`，算成功，留待下一次 Commit 重新点亮。
- 点亮（`RkgDispPowerProgram`）按纯函数 `RkgDispCalcPort0PowerOnNextTry` 驱动尝试循环（规则对齐端口 1，但不改动端口 1 的 `RkgDispCalcPort1NextTry`）：
  1. 先试请求模式 `Port0Applied`，窗口几何由 `RkgDispCalcPowerPort0Geom` 按 `recorded geometry`、`source mode fallback`、`window fallback` 三级次序求解，窗口类取自当前桌面窗口 `DeskWin[0]`（`CLUSTER2` 或 `ESMART2`）。
  2. 首次尝试失败且请求模式与 1080p60（CTA VIC 16：148 500 kHz、1920/2008/2052/2200、1080/1084/1089/1125）不同时，回落尝试 1080p60；若请求模式本身已是 1080p60，不重复试，直接进入收口。若前一次尝试在第 3 步控制器/链路之后失败（如 4K60 第 4 步 PHY lane 失败），回落前趁 VP2 时钟仍打开先执行一次 `RkgDispModeLinkOff`，清掉源端扰码与显示器 SCDC `0x20`。
  3. 1080p60 回落保持当前桌面窗口 `DeskWin[0]` 不退回 `ESMART2`：以原源宽高与行距（优先取有效 `Port0Geom`，其次取传入本口的 `Src[Feed].Mode`）经 `RkgDispCalcPowerPort0Geom`（`RecordedValid = 0`、`Scaling = 0`）计算整屏缩放到 `1920×1080` 的完整几何（例如 3840×2160 主表面映射到 1920×1080 时，横向取双线性缩小因子 `0x2002`，纵向因达到 2 倍下采样门槛由 VOP2 硬件启用 GT2 隔行抽取 `Skip = 2`、垂直因子为 `0x0000`）；若原源尺寸超出窗口类缩放上限或无有效源尺寸，则退回 `1920×1080` 1:1 几何并记 `W`，避免几何报错阻塞 1080p60 回落点亮。
  4. 每次尝试经 `RkgDispModeUsable` 校验后调用内部纯尝试函数 `RkgDispPort0TryModeLocked`（调用方已持 `Disp->Lock`）：跳过仅给 Commit 快照写回准备的 `Port0RelockKhz` 检查，执行第 0 步（几何与一次性准备只读核对）与第 1～6 步（停平面、VP2 待机、`RkgDispModeProgram`、记桌面窗口待写描述、重开光标、重装颜色表），成功时更新 `Port0Applied` / `Port0AppliedValid` / `Port0AppliedPitch`，点亮前 `Port0PwrDisc` 为 1 时把它清 0，清 `Port0LeftOff = 0` 恢复出图态；`Tgt[0].Connected` 不改，连接态只由真实 HPD 翻转、`HdmiTestMask` 边沿与重启 GPU 设备恢复（见下文“第一个口唤醒失败之后的状态”第 3 条）。该函数绝不调用 `RkgDispModeRestoreBody`，绝不调用 `RkgDispPort0RetryArm`，也绝不在锁内调用 `RkgDispPort0RetryStop`。
  5. 上电路径共用读取测试开关 `DispTestCommitFail`（`RkgDispReadTestCommitFail`），由纯函数 `RkgDispCalcTestPowerOnFail` 判定：bit4（`0x10`）仅令第一个口上电的请求模式在第 4 步 PHY0 lane 按失败处理（1080p60 回落不受影响）；bit5（`0x20`）令每一次尝试都按失败处理；Commit 位 bit0～bit3（`0x1`～`0x8`）不影响上电。
- 每次尝试均写入一行日志（模式、类别、结果、失败步号与原因）；回落成功另写入一行汇总并将首次失败原因交回 `*Why`；全部尝试失败时步骤表停止（不再进入扫描地址，也不写回固件快照），由 `RkgDispPortPower` 在锁内调用 `RkgDispModeOffLocked(Disp, PORT0, TRUE)` 执行端口 0 关停的五步硬件序列（置 avmute → 关链路 → 关叠加、光标与桌面窗口 → VP2 待机 → PHY0 三个复位置位），同时调用 `RkgDispPort0ClearCacheAndModesLocked` 清空 `Tgt[0]` 的 EDID 缓存与目标 0 模式表并置 `Port0EdidTried = 1`，清 `Port0AppliedValid`、`Port0GeomValid`，按先置 `Port0PwrDisc = 1`、再清 `Tgt[0].Connected = 0` 与置 `Port0LeftOff = 1` 的原子写序收口（与重新点亮和热插拔接上写序相反，配合 `RkgDispPort0Connected` 的三项一致性复核消除无锁观察撕裂）；释放锁后由调用方 `RkgDispPortPowerRequest` 经 `RkgDispHpdQueuePort0PowerDisc` 登记待报断开请求，在离开时序提交与电源 DDI 调用栈后由热插拔线程（或工作项）经统一入口上报子设备 0 断开。
- 端口 0 上电路径的任何一步都不调用 `RkgDispModeRestoreBody`，也不排 `RkgDispPort0RetryArm`。固件快照写回仅保留给 Commit 换模式失败与停止设备交还固件两条路径。

颜色表（两个口相同）：

- 唤醒的步骤自己会发颜色事件：端口 0 的点亮成功、端口 1 的点亮成功。事件里 Gamma 表与 3D 表各按当时的状态重装。
- 步骤做完之后按“本次唤醒有没有真的装过”分别补做，判定是纯函数 `RkgDispCalcPowerOnColor`：比较唤醒前后 Gamma 表的装表次数（`GammaPortCount`）与 3D 表的写表次数（装表次数与事件重装次数之和），没变的那一样补一次。Gamma 表补做调 `RkgDispColorEventGamma`（电源恢复事件的 Gamma 部分），3D 表补做调 `RkgDispCtmReinstall`。点不亮或留在关输出态时 VP2 在待机，颜色事件记为待装，不写硬件。
- 两样分开判的原因：Gamma 表不在用时它的装表次数不变，而 3D 表可能已经在换模式成功的事件里重装过。合在一起判会把整张 3D 表再写一遍，画面多一次短暂的关表再开表。
- 3D 表没有缓存的矩阵时重装入口一笔不写，补做一次没有代价。

扫描地址：

- 由 `RkgDispPowerScan` 调用 `RkgDispDeskRewrite`（`driver/dispout_flip.c`），读取传入本口的源（`Tgt[Port].Feed`）最近一次翻页记录的主表面 `MainBuf`（包括端口关闭期间收到的翻页记录）。
- 与翻页共用同一判定函数 `RkgDispCalcDeskFlipPlan`：端口 0 在换模式第 6 步（`RkgDispModePort0Layer` → `RkgDispPort0DeskWant`）已将最新几何写入 `Port0Geom`、`DeskGeom[0]`、`Port0Win` 与 `Port0WantSeq`；当主表面的提交号、尺寸、布局与当前桌面窗口类型（`CLUSTER2` 或 `ESMART2`）匹配描述时，经慢路径 `RkgDispSwitchDesk` 在一笔 `CFG_DONE` 内写入整张窗口表与扫描地址，读回确认后置位 `Port0WantDone`。
- 当窗口不归本驱动描述时仅写入扫描地址（已在扫描该地址时不写）；当主表面与当前描述不匹配（例如属于更早的提交）时不写本口，保持窗口关闭以等待下一次匹配的翻页，不改为扫描固件帧缓冲。
- 源的地址记录不修改：本口恢复出帧后，中断读回 MST 等于 `PendingPa` 时仍将其迁入 `ScanPa`。
- 端口 1 的桌面窗口未绑定时不写；没有源传入本口时不写。

### 并发与加锁

- IRQL：PASSIVE：点亮与关输出要睡眠轮询、要映射页。
- 锁：调用方持 `Disp->Lock`；端口 0 点亮调用内部函数 `RkgDispPort0TryModeLocked`（不再重入 `RkgDispPort0SetMode`），端口 1 的 `RkgDispPort1Bind` 自己重入 KMUTEX。
- 持 `Disp->Lock` 时不拿 GPU 的 `CtlLock`。子设备电源的分派也不拿，免得显示器关闭等 GPU 的拆除锁。
- 端口 0 关停与上电之前，调用方都在 `Disp->Lock` 外先调 `RkgDispPort0RetryStop` 收掉可能仍在运行的 Commit 失败 10 秒重写回线程（上电仅在端口当前记着关 `WasOff != 0` 时收，避免幂等 D0 误取消正在等待的重写回）。收不掉就拒绝本次关停或上电，不读写硬件并写一行 `W`。向系统报告断开（`RkgDispChildReportConnection` → `RkgDispHpdIndicate`）也在放掉 `Disp->Lock` 之后执行，全路径无持锁等线程或持锁回调的例外。
- 一次请求从头到尾持 `Disp->Mon.PowerReqLock`，含锁外收重写回线程与锁外报断开的那两段。两个来源同时到达同一个口或不同的口时，一个做完另一个才开始。锁序严格为先 `PowerReqLock`、后 `Disp->Lock`、最内 `DdcLock`；持 `Disp->Lock` 时不拿 `PowerReqLock`。休眠恢复接管入口不经共用入口，在拿 `Disp->Lock` 之前同样先在锁外收重写回线程。
- 关闭期间或端口 0 处于不出帧态（`RkgDispPort0NotScanning`，经纯函数 `RkgDispCalcPort0NotScanning` 判定：`PortPowerOff[0]`、`Port0LeftOff` 或 `Port0VpStandby` 任一非 0）时，翻页不拿锁、可在 DIRQL：它读 `PortPowerOff` 与原子标志 `Port0LeftOff`、`Port0VpStandby`，关停或不出帧的口不写硬件（`PortPowerOff` 时只记地址，其余不出帧态不计入 `RkgDispReadyMask` 并由其他扫描口代报或经合成 DPC 上报，避免向无像素时钟的 VP2 写入等待自清）。
- 光标在端口 0 处于不出帧态期间均不写寄存器；启动接管若遇端口 0 不出帧则仅预留并清零 `CursorPa` 缓冲、延后硬件绑定（不计为绑定拒绝），待端口 0 点亮或唤醒真正恢复扫描（`RkgDispPort0NotScanning` 为 `FALSE`）之后在锁内补绑一次并补写光标窗口。
- `PowerFails`、`PowerLastWhy` 只在两个入口里改。`PortPowerOff` 与 `PortResumeRetry` 另由恢复接管入口在持 `Disp->Lock` 时改：判定为丢失时把 `PortPowerOff` 置 1，重做失败时把两者置 1。

## DSP-MON-MPWR-EVENT 关闭期间的事件与门槛

### 触发条件

显示器关着的时候，翻页、热插拔、Commit、10 秒重写回、停止设备与光标都还会到来。除热插拔接上之外，各路径先查询 `RkgDispCalcPowerEvent`；接上与关没关无关，不查询这张表。

### 流程

| 事件 | 两个口都开 | 第一个口关 | 第二个口关 | 都关 | 处置 |
|---|---|---|---|---|---|
| 翻页（设扫描地址） | 仍然 | 第一个口只记地址 | 第二个口只记地址 | 两个口都只记地址 | 地址记进源的 `PendingPa`（与本次提交同号），不写硬件、不拒绝 |
| 热插拔接上（第二个口） | 读 EDID 后记连接态 | 读 EDID 后记连接态 | 读 EDID 后记连接态 | 读 EDID 后记连接态 | 一律不点亮：口亮着直接读，口关着只让 PHY1 锁相读一次 EDID 并撤回；点亮由提交做 |
| 热插拔拔掉 | 仍然 | 仍然 | 仍然 | 仍然 | 报告断开、放缓冲，与关没关无关 |
| Commit 换模式 | 仍然 | 第一个口仅记模式与几何 | 第二个口仅记模式 | 都仅记模式 | 端口 0 记 `Port0Applied`、`Port0AppliedPitch` 与完整几何 `Port0Geom`（置 `Port0GeomValid`，不调用 `RkgDispPort0DeskWant`、不清 `Port0Win` 也不修改 `Port0WantDone`），端口 1 记 `Port1Applied`，唤醒时按记录点亮 |
| 10 秒重写回（第一个口） | 仍然 | 取消、不重设 | 仍然 | 取消 | 线程会按快照写回，把关着的第一个口重新点亮 |
| 停止设备 | 仍然 | 仍然 | 仍然 | 仍然 | 已撤回的口那几步是空操作；第一个口按 `Port0PhyTouched` 先重新锁定 PHY0 |
| 光标（第一个口） | 仍然 | 跳过 | 仍然 | 跳过 | 每笔 `CFG_DONE` 都要等提交位自清，关着的口不会自清；唤醒之后按当前形状与位置补写一次 |

- 关掉的口没有垂直同步（VP1 在待机，VP2 没有像素时钟），因此它的翻页完成要另外报。系统等不到完成会超时恢复。
- 代报由任一还在出帧的口的本次 DPC 做，目标取 `PortPowerOff` 非 0 的那些。代报不看这个口自己的目标位图：扩展模式下第二个口关停后源 1 不再来中断，源 0 的位图里也没有目标 1。
- 地址逐目标取传入这个目标的源已生效的一笔：`ScanPa`，要与这个源的 `CommitSeq` 同号（`RkgDispCalcOffTargetPa`）。关闭时已写进这个口、未等到帧起点的一笔与关闭期间收到的翻页，由还在出帧的口的中断在写组发布之后整笔搬成已生效；代报的地址与多平面各层编号出自同一笔。地址为 0、不小于 `RKG_DISP_PA_MAX`（4 GiB）或没有按页对齐时不报告这个目标。
- 每报一次，对应目标的 `OffReports` 加 1。
- 整张适配器没有任何端口在扫描出帧（例如两个口都关停，或活动目标均落在待机及关输出的口上）时，若系统在关闭前已提交 0 条路径则关闭期间无翻页到达；若仍有源收到翻页，写组发布后（`RkgDispMpoPublish` → `RkgDispQueueNoScanVsync`）在中断同步内立即锁存待生效记录，并在 `Dev->IrqConnected` 为真且 `CRTC_VSYNC` 已启用时置 `RKG_DISP_PEND_OFF_SYNTH`、经 `DxgkCbQueueDpc` 排队一次合成 DPC 上报完成（重新启用 `CRTC_VSYNC` 时按同一规则补排），防止翻页队列因缺少硬件帧起点中断而超时复位。唤醒后恢复硬件帧起点上报。
- 复制与扩展没有区别：第二台由本口（VP1）供像素，第一个口关停不影响第二台的画面。两个口的“开”请求各自唤醒本口（`RkgDispPortPowerRequest`），第二个口的唤醒不等第一个口。
- 第一个口唤醒之后第二个口仍记为关着、而它最后一次请求是“开”（`PowerWant[1]` 为 1）时，紧接着补唤醒第二个口。第二个口自己的请求一到就唤醒，因此这种状态只在恢复接管重做第二个口失败、把它记回关着时出现。按最后一次请求的方向判，不按子设备的电源态判：时序提交让第二个口关着、只唤醒第一个口时，第二个口不跟着唤醒。
- 恢复时按当前状态点亮，用的是关停期间记下的最新模式、连接态与地址。

关闭期间系统送来颜色表（`DxgkDdiSetTargetGamma`）：

- 第一个口关着时 VP2 不在待机，但没有像素时钟，`CFG_DONE` 不会自清。仍然装表会在持 `Disp->Lock` 时等满每笔 100 ms 的轮询预算，Gamma 表还会向系统返回失败；3D 表开着时关表那一步超时返回，新矩阵不留下，唤醒后重装的是旧矩阵。
- 判定是纯函数 `RkgDispCalcColorPortState`，输入本口 `DSP_CTRL` 的待机位与无时钟标志（对端口 0 一并并入 `RkgDispPort0NotScanning`，覆盖 `PortPowerOff[0]`、`Port0LeftOff` 与 `Port0VpStandby`）：在出帧、在待机、没有像素时钟三种。待机优先：第二个口关停时 VP1 已进待机，沿用待机的既有处置。
- 没有像素时钟时只缓存、记为待装，不写硬件，向系统返回成功：
  - Gamma 表：按目标的处置把这种状态与待机归为同一格“只存不装”，表放进这个口的重装缓存并置重装请求。缺省或恒等斜坡而这个口按有限范围输出时，压缩用的恒等表同样只进缓存。
  - 3D 表：装表与关表的执行层按 `RkgDispColorPortState` 判口不在出帧，转给 `RkgDispCtmStore`，矩阵进缓存并置待装；系统要求关表（恒等矩阵，或送来 1D 斜坡）时缓存的是关表请求。表开着时使能位留在寄存器里，缓冲不写。
- 唤醒后的颜色事件按缓存重装：Gamma 表按重装请求装；3D 表先关使能再写缓冲、再开，缓存的是关表请求时把表关掉。
- 日志：Gamma 表是 `disp.color: SetTargetGamma target 0 …: the display is powered off and the port has no pixel clock, the ramp is stored until the port wakes; …`；3D 表是 `disp.ctm: matrix on port 0 stored, no register written: …`。同一原因只写第一次。

### 关闭期间的蓝屏

显示器被显式关闭、第一个口停止输出期间发生蓝屏时，第一个口没有画面：

- 蓝屏的两个入口不看 `PortPowerOff`，仍然把画面写进扫描缓冲（见[蓝屏画面](../../boot-bugcheck/bugcheck-screen/README.md)，`DSP-BOOT-BUGC`）。PHY0 在复位里，VP2 没有像素时钟，显示器收不到信号。
- 蓝屏路径不能重新点亮第一个口。点亮只有两条现成的路径：换模式六步（`RkgDispPort0SetMode`）与按快照写回（`RkgDispModeRestoreBody` 加 `RkgDispHdptxPhyRelock`）。两条都要获取 `Disp->Lock`、映射 PHY0、GRF 与 CRU 的寄存器页、分配 PHY 的写入计划、睡眠轮询 `CFG_DONE` 并写日志。蓝屏入口在任意 IRQL 运行，实际多半是 HIGH_LEVEL，不能等待、不能获取锁、不能映射、不能分配。PHY0 的寄存器页没有常驻映射，驱动里也没有不等待、不取锁的 PHY0 点亮序列。
- 第二个口随显示器关停时已撤回输出，同样没有画面。只有第一个口关着、第二个口仍在出图时，第二个口显示蓝屏画面。
- 要在关显示器期间看到蓝屏画面时，把 `Port0PowerOff` 写 0 并重启 GPU 设备：第一个口不再随显示器关停，保持输出。系统关显示器时已提交 0 条路径，第一个口这时扫描固件帧缓冲；蓝屏入口按软件记录的扫描地址锁存，这种状态下蓝屏画面能否出现没有在开发板上验证。

### 第一个口的开关门槛

第一个口只在 `Port0PowerOff` 与 `FirstPortModeset` 都非 0 时跟着显示器关，四种组合由 `RkgDispCalcPowerPort0Gate` 判：

| `Port0PowerOff` | `FirstPortModeset` | 第一个口 | 原因（日志原文） |
|---|---|---|---|
| 0 | 0 | 不停 | `Port0PowerOff is 0: the first port keeps its output` |
| 0 | 1 | 不停 | 同上 |
| 1 | 0 | 不停 | `FirstPortModeset is 0: Port0PowerOff is ignored, the first port keeps the firmware timing` |
| 1 | 1 | 跟着关 | `port 0 stops with the display` |

- 两个开关的缺省值都是 1（`driver/dispout_regs.h` 的 `RKG_DISP_DEF_PORT0_POWER_OFF`、`RKG_DISP_DEF_FIRST_PORT_MODESET`），注册表没写时是表中最后一行：第一个口跟着显示器关。注册表写非 0 值与没写相同。
- `Port0PowerOff` 写 0 时第一个口不停：两个来源的请求都只记录，一笔寄存器都不写，信号不断。系统走 `DxgkDdiCommitVidPn` 时，关显示器之前已提交 0 条路径，第一个口这时扫描固件帧缓冲，画面黑。系统走 `DxgkDdiSetTimingsFromVidPn` 时路径仍在拓扑里，第一个口接着扫描关显示器之前的桌面缓冲。
- `Port0PowerOff` 由 `RkgDispCreate` 读一次，`FirstPortModeset` 由接管时的快照读一次，因此门槛在 `RkgDispStart` 之后判，并在那时写一行 `disp: Port0PowerOff …, FirstPortModeset …: 原因`。四种组合都写这一行，原因是上表的日志原文。显示开关 `GpuDisplay` 为 0 时两个开关不读注册表，子设备电源请求也不到本模块，这一行不写。
- 系统只在显式关显示器时发请求（子设备电源请求，或 `Active` 为 0 的时序提交）。开发板实测交流电源的 `VIDEOIDLE` 为 0，系统不因空闲自动关显示器。
- `FirstPortModeset` 为 0 时第一个口归固件管：换模式与快照都没做过，关停与恢复都没有可信的时序可依，因此不动硬件。

### 调用方的流程

系统关开显示器的请求有两个来源，用哪一个由系统定：

| 来源 | 系统什么时候用 | 驱动的入口 | 日志行的开头 |
|---|---|---|---|
| 子设备电源请求（D3 与 D0；D1、D2 按 D3） | 没挂 `DxgkDdiSetTimingsFromVidPn`（开关 `SetTimings` 写 0） | `RkgDxgkSetPowerState` 转给 `RkgDispChildPower`：记 `Tgt[uid].PowerState`，再调共用入口 | `disp.child: power: uid N -> D3` |
| 时序提交里这条路径的 `Active` 位 | 已挂 `DxgkDdiSetTimingsFromVidPn`（缺省）。开发板实测这时关开显示器不送子设备电源请求 | `RkgDispSetTimingsFromVidPn` 在提交本体之后按路径查询 `RkgDispCalcSetTimingPower`，要提请求时调共用入口。规则见[时序提交的设计](../../topology/set-timings/design.md)的“路径的 Active 位与显示器电源” | `disp.mode: set timings: power: target N active A -> B` |

两个来源都调共用入口 `RkgDispPortPowerRequest(Dev, Port, On, Source, Who, OutWakeFailedDisc)`，门槛、步骤表与失败处置只有这一份：

1. 入口将可选出参 `*OutWakeFailedDisc` 清零为 `FALSE`，拿 `Disp->Mon.PowerReqLock`，整次请求做完才放。`Disp` 为 NULL 时一行都不执行。
2. 记这个口最后一次请求的方向与来源（`PowerWant[口]`、`PowerWantSrc[口]`），`PowerRequests[口]` 加 1。
3. 按门槛（第一个口；第二个口恒为 1）、方向与 `PortResumeRetry[口]` 查询 `RkgDispCalcChildPowerAction`。门槛为 1 时做硬件动作；门槛为 0 时写一行原因返回，一笔寄存器都不写，只有“开且有恢复接管留下的待重试”时重做一次唤醒步骤，见[恢复接管留下的待重试](#恢复接管留下的待重试)。
4. 关：第一个口先在 `Disp->Lock` 外调 `RkgDispPort0RetryStop`，返回 FALSE 就不关，写一行 `NOT stopped` 与原因；然后拿 `Disp->Lock` 调 `RkgDispPortPowerOff`。
5. 开：第一个口当前记着关（`WasOff != 0`）时，先在 `Disp->Lock` 外调用 `RkgDispPort0RetryStop`，返回 FALSE 则不唤醒，写入一行 `NOT woken` 与原因；然后获取 `Disp->Lock` 调用 `RkgDispPortPowerOn`，并在放锁前于同一把锁内采样本次是否确因端口 0 上电失败而关输出收口断开（`!Ok && FirstPortModeset != 0 && Port0LeftOff != 0 && Port0PwrDisc != 0 && Tgt[0].Connected == 0`）。释放锁后，若端口 1 失败，经 `RkgDispChildReportConnection` 向系统报告端口 1 断开；若端口 0 确因本次上电失败关输出收口，经 `RkgDispHpdQueuePort0PowerDisc` 登记待报断开并将 `*OutWakeFailedDisc` 置 `TRUE`，在 `DxgkDdiSetTimingsFromVidPn` 或 `DxgkDdiSetPowerState` 返回后由 `RkgDispHpdKickPort0PowerDisc` 唤醒热插拔线程（或排队 PASSIVE 工作项）上报子设备 0 断开。`RkgDispSetTimingsFromVidPn` 仅凭 `OutWakeFailedDisc == TRUE` 将该路径的 `TargetState.ConnectionStatus` 更新为 `0xD`（`LinkConfigurationFailed`），避免把息屏期间正常拔线后核对返回 `DONE`（`Ok == TRUE`）误判为唤醒失败。上电路径不排 10 秒重写回。
6. 第一个口唤醒成功后，仅当确实点亮（`Port0LeftOff == 0`）时在锁里补写关闭期间跳过的光标窗口；第二个口仍记为关着而它最后一次请求是“开”时（恢复接管重做第二个口失败留下的状态），接着补唤醒第二个口，日志写明这一口是不是待重试。

两个来源先后或同时到达同一个口：

- 口的关开状态只有 `PortPowerOff[口]` 一份，步骤表按它取。口已经在请求的状态时表为空，一笔不写，日志是 `disp.power: port P already off|on (…), no register written`。同一个请求重复到达、两个来源先后送来同一方向，都只走一遍序列。
- 方向相反时后到的那一个生效。时序提交按口的状态对账：子设备电源请求把口改成与 `Active` 不符之后，下一次时序提交把它对回来。
- `Tgt[].PowerState`（子设备请求的最后取值）与 `PowerTimingActive[]`（时序提交的最后取值）各记自己来源的请求，不代表口的状态。

时序提交唤醒第一个口时的次序：

- 提交本体先运行。口记着关，模式与窗口几何未变时本体一笔不写（`disp.mode: port 0 commit: … both unchanged …: no register written`）；模式或窗口几何变化时仅保存新目标模式 `Port0Applied`、行距 `Port0AppliedPitch` 与完整窗口几何 `Port0Geom`（置 `Port0GeomValid`，不调用 `RkgDispPort0DeskWant`，不清空 `Port0Win` 也不修改 `Port0WantDone`），不向翻页发布且不写寄存器。
- 随后是唤醒的三步：核对、点亮（内部六步尝试，失败可回落 1080p60）、扫描地址。点亮按 `Port0Applied` 与 `RkgDispCalcPowerPort0Geom` 求解的完整窗口几何（优先使用已记录的 `Port0Geom`，缺失时回退至传入本口的源提交模式计算缩放计划）重写 PHY0、VP2 时序、hdmi0 与桌面窗口，每试一行 `disp.power: port 0 on try (…)`。口关着时步骤表一定含点亮这一步，与生效时序是否变化无关。
- 桌面布局是 AFBC 时，换模式第 6 步将完整几何写入待写描述并将窗口保持关闭，唤醒第 3 步或下一帧翻页按 AFBC 表或线性表打开图层；换模式成功时作废更早记下的待写几何（见[第一个口的模式切换](../../hdmi/port0-mode-switch/design.md)）。唤醒到第一帧写入之间第一个口显示背景色。

端口 0 关闭期间与关输出态下的其他提交与可见性处理：

- 端口 0 关闭期间收到带缩放的提交（源宽高与目标有效区不同，例如复制模式下源 1920×1080 缩放至 3840×2160）时，`RkgDispCommitPort0Mode` 保存完整几何 `Port0Geom`（置 `Port0GeomValid = 1`），唤醒时 `RkgDispPowerProgram` 直接使用该几何完成六步编程与缩放因子配置。
- 端口 0 处于不出帧态（`RkgDispPort0NotScanning` 为真：`PortPowerOff[0]`、`Port0LeftOff` 或 `Port0VpStandby` 非 0）下目标 0 离开拓扑时，`RkgDispCommitPort0Left` 不调用 `RkgDispPort0ScanToFw`（避免对无像素时钟的 VP2 等待 100 ms `CFG_DONE` 超时），并在持 `Disp->Lock` 下清零 `Port0AppliedValid` 与 `Port0GeomValid`，防止后续唤醒恢复已离开拓扑的旧配置。
- 端口 0 处于不出帧态下到达的源可见性变化（`RkgDispVisibilityApply`）仅更新软件记录 `SrcHidden`，不写入端口 0 桌面窗口使能寄存器。

第一个口唤醒失败之后的状态：

- 当在 `DxgkDdiSetTimingsFromVidPn` 调用栈内同步调用 `DxgkCbIndicateChildStatus` 上报子设备 0 断开、同次返回仍填写 `TargetState.ConnectionStatus = 0xE`（`LinkConfigurationSucceeded`）且保留目标 0 的 EDID 缓存与模式表时，开发板实测系统虽然在后续枚举与三次被拒提交（`0xC01E0300`）之后切换为仅目标 1 活动，但 `QDC_ALL_PATHS` 中目标 0 仍保持 `available=True` 与原监视器名称。因此，上电失败收口与热插拔模拟拔掉采用同一套状态清理与异步上报路径：
  1. 在 `Disp->Lock` 内执行 `RkgDispModeOffLocked` 关停端口 0 输出后，调用与 `RkgDispPort0Hotplug` 共用的 `RkgDispPort0ClearCacheAndModesLocked` 清空 `Tgt[0]` 的 EDID 缓存与目标 0 模式表，并将 `Port0EdidTried` 置 1、`Port0AppliedValid` 与 `Port0GeomValid` 清 0、`Tgt[0].Connected` 清 0、`Port0PwrDisc` 与 `Port0LeftOff` 置 1。`Port0EdidTried = 1` 使后续 `DxgkDdiQueryDeviceDescriptor` 与模式表重建不因物理显示器仍插在口上（硬件 HPD 为 1）而重新经 DDC 读取 EDID。
  2. `DxgkDdiSetTimingsFromVidPn` 在 `PASSIVE_LEVEL` 调用，当驱动无法按请求设置路径时仍返回成功并通过输出字段说明结果 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_settimingsfromvidpn.md:67,74]；当 `IgnoreConnectivity` 为 0 且路径的目标状态变化时，通过 `TargetState` 输出更新后的状态 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_set_timing_path_info.md:98-99,138-145]。驱动将该失败路径的 `TargetState.ConnectionStatus` 写为 `0xD`（`LinkConfigurationFailed` [SDK: d3dkmddi.h:8973]），不再报告扫描已恢复的 `0xE`。
  3. `DxgkCbIndicateChildStatus` 要求 `IRQL <= DISPATCH_LEVEL`，文档仅规定由中断 DPC 或 `DxgkDdiNotifyAcpiEvent` 对 `HpdAwarenessInterruptible` 子设备调用 [参考: ext-src/ms-learn-display-hotplug/windows-driver-docs-ddi/wdk-ddi-src/content/dispmprt/nc-dispmprt-dxgkcb_indicate_child_status.md:26,68-95]，在时序提交回调内同步调用无文档规定 [推断]。因此，驱动不在 `DxgkDdiSetTimingsFromVidPn`、`DxgkDdiSetPowerState` 或休眠恢复接管调用栈内调用 `DxgkCbIndicateChildStatus`，而是由 `PowerDdiInFlight` 计数守卫：仅当 `PowerDdiInFlight` 归零并留出 10 ms 窗口后（等待满 500 ms 时若 DDI 仍未返回则保留 `Port0PwrDiscPending` 直接返回，待 DDI 结束递减 `PowerDdiInFlight` 后由 `RkgDispHpdKickPort0PowerDisc` 再次唤醒排空），由热插拔线程（线程未启动时按次动态分配并经 `IoInitializeWorkItem(RkgDispDriverObject(), Work)` 绑定本驱动对象的 PASSIVE 系统工作项，回调入口先自释放、退出时在叶级自旋锁 `Port0DiscLock` 内清 `Port0DiscWorkActive` 并置 `Port0DiscIdleEvent`，停止路径等空闲事件后再经 `Port0DiscLock` 加放锁屏障，消除工作项复用、上下文释放与驱动卸载竞态）在不持锁的上下文中调用统一入口 `RkgDispHpdReportPort0Disconnect`，发送音频未连接状态并上报子设备 0 断开；上报经上报汇口 `RkgDispHpdIndicate`——连接变化接口挂着时入队一条 `MonitorStatusDisconnected` 并通知系统，没挂时才调 `DxgkCbIndicateChildStatus`（见[连接变化](../connector-change/design.md)的“上报汇口”）。`Port0DiscLock`、`Port0DiscEvent`、`Port0DiscIdleEvent` 在 `RkgDispCreate` 一次性初始化，`RkgDispHpdStart` 在任何无线程或失败早退分支之前清除 `HpdStopEvent`。10 ms 窗口与 500 ms 上限是本驱动选定的取值，文档没有规定 DDI 返回之后多久上报 [推断]。概念页写明系统按需对 `HpdAwarenessPolled` 子设备调用 `DxgkDdiQueryChildStatus`，`HpdAwarenessInterruptible` 子设备的插拔由驱动经 `DxgkCbIndicateChildStatus` 通知 [参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/monitor-hot-plug-detection.md:43-45,59-67]；系统收到通知之后是否再调用 `DxgkDdiQueryChildStatus`，文档没有写。开发板实测模拟拔掉与上电失败两路日志都没有 `QueryChildStatus` 的日志行（`disp.child: status: uid 0 connection = …`）；若系统在其他时刻调用 `RkgDispQueryChildStatus`，子设备 0 与上报共用 `RkgDispPort0Connected`（`RkgDispCalcPort0Connected`），在 `Port0PwrDisc` 非 0 且 `Tgt[0].Connected` 为 0 期间即使 `Port0Hotplug` 为 0 或采用工作项路径（`HpdPorts` 不含端口 0）也返回 0（`0xE03` 诊断查询亦经 `RkgDispCalcPort0QueryConn` 同口径报 0），直至真实 HPD 翻转、`HdmiTestMask` bit0 边沿或重启 GPU 设备。之后经 Commit 点亮第一个口成功（`RkgDispPort0TryModeLocked`）不改 `Tgt[0].Connected`，只在点亮前 `Port0PwrDisc` 为 1 时把它清 0：点亮成功只说明输出恢复，不说明显示器重新接上。热插拔线程在采端口 0 时子设备 0 仍报 0；线程不采端口 0 时没有插拔依据，上报回到恒连接的 1。`RkgDispQueryChildStatus` 在采端口 0 且这个 0 来自失败处置时，日志写 `connected 0 (power-on failure, Port0PwrDisc 1, Tgt[0].Connected 0)`，不写 `debounced hpd`。
  4. 模拟拔掉一路与失败处置一路的系统行为对照（开发板实测，失败处置一路取自上报改到 DDI 之外、清缓存之前的驱动）：
     - 模拟拔掉（`HdmiTestMask` bit0 由 0 写 1）：热插拔线程清缓存与模式表、上报子设备 0 断开（309.828997 s）之后约 150 ms，系统提交了移除目标 0 的时序（309.981347 s，`set timings: 2 path(s); [0] target 1 update 0 active 1 …; [1] target 0 update 3 active 0 … -> status 0x00000000 (commit 0x00000000)`）。此后到插回之前，日志中没有目标 0 的模式枚举，也没有带目标 0 的提交。插回时重读 384 字节 EDID（`disp.mode: port 0 connected: edid re-read …`），系统再从新读到的 EDID 枚举 12 条模式，并提交 `target 0 update 1 active 1`。
     - 失败处置（在 `DxgkDdiSetTimingsFromVidPn` 内上报、不清缓存）：上报（`disp.child: child 0 reported connected 0 after the power request …`）之后，系统仍从缓存的 EDID 枚举目标 0 的 12 条模式（`D disp.vidpn: target 0 mode list: 12 mode(s) from edid …`）；随后三次提交仍带路径 0→0，都被拒（`W disp.vidpn: commit: path 0->0 invalid (status 0xc01e0300)`），只含目标 1 的第四次提交成功。
     - 两路的主要差别有两项：上报在不在 DDI 调用之内，上报之前清不清 EDID 缓存与模式表。本节第 1、3 条按模拟拔掉一路的做法改了这两项。
     - 尚未实测的参照：模拟拔掉一路取的拓扑查询落在插回之后（查询结果里目标 0 为 `active=True`、源 0；而拔掉期间目标 0 已被移出拓扑，插回后系统才重新提交 `target 0 update 1 active 1`）。因此，模拟拔掉期间 `QDC_ALL_PATHS` 中目标 0 是否为 `available=False`，尚未在开发板上实测。
- 本模块以外文件的配套改动及理由：
  - `driver/dispout_resume.c` 的 `RkgDispResumePort0Standby` 与 `RkgDispAdapterPowerUpBody`：休眠恢复或电源循环接管判定第一个口待机状态时，在 VP2 `DSP_CTRL` 未置待机位的情况下进一步经 `HDPTX0_GRF CON0`（`I_PLL_EN`）及 PHY0 的 `0x020` 与 12 项锁相环寄存器调用 `RkgDispCalcPort0PhyLive` / `RkgDispCalcResumePort0Standby` 核实 PHY0 是否在输出 TMDS 像素时钟，避免 `DSP_CTRL` 未置待机位而无像素时钟时误将 `Port0VpStandby` 清 0；重做第一个口时，若请求模式与 1080p60 两次点亮都失败、已经关输出并清连接态（`RkgDispCalcResumePort0FailAction` 判为 `DISCONNECT`），不再记成待重试等下一次子设备 D0，而是保持关输出，在放锁并重设热插拔检测之后上报子设备 0 断开。理由：这时 `Tgt[0].Connected` 已为 0，下一次唤醒的核对按"未连接"直接返回 `DONE`，待重试不会再执行；系统又没有收到断开通知，仍把桌面放在目标 0 上，画面停在黑屏。本函数入口另把 `PowerDdiInFlight` 加一、出口减一，使恢复期间登记的断开与时序提交一样在 DDI 返回之后才上报。
  - `driver/dispout_core.c`：`RkgDispCreate` 一次性初始化延迟断开上报用的 `Port0DiscLock`、`Port0DiscEvent` 与 `Port0DiscIdleEvent`（空闲事件初值为置位），理由是这三个对象在热插拔线程、系统工作项与停止路径之间共用，在上下文建立时一次初始化，避免按需初始化的竞态与各处判空；新增 `RkgDispDriverObject` 返回 `DriverEntry` 登记的驱动对象，理由是线程未启动时的系统工作项用 `IoInitializeWorkItem` 绑定本驱动对象，系统在工作项例程返回之前保持驱动映像加载，做法与 [ELD 通知](../../audio/eld/README.md) 的工作项相同。
- 失败的每一次尝试、步号、原因与取值分别写入 `disp.power: port 0 on try (…): … FAILED at step S (…)`、`disp.power: port 0 on step 2/3 program: FAILED: …`、`disp.power: port 0 on failed (…): shutting port 0 output off…`、`disp.mode: port 0 off: …`、`disp.mode: port 0 disconnected (power-on failure): edid cache cleared …`、`disp.power: port 0 on FAILED: … (PortPowerOff 0, failures F)`、`<请求的说明> NOT woken: …` 与 `disp.child: child 0 disconnect queued after the power request …`，DDI 返回后输出 `disp.hpd: child 0 reported disconnected (source: power-on failure, context: hpd thread|work item, connected 0; …)`。
- 在 `PortPowerOff[0]`、`Port0LeftOff` 或 `Port0VpStandby` 非 0（统一由 `RkgDispPort0NotScanning` / `RkgDispCalcPort0NotScanning` 判定）期间，统一就绪掩码（`RkgDispReadyMask`，经纯函数 `RkgDispCalcReadyMask` 计算）、翻页、中断确认、垂直同步代报、可见性、光标、颜色端口状态与休眠恢复图层重放均将端口 0 视为未扫描出帧，不向无像素时钟的 VP2 轮询等待 `CFG_DONE` 超时；点亮中途失败（`RkgDispPort0TryModeLocked` 第 2 步起失败返回前仅置回软件原子标志 `Port0VpStandby = 1` 而不关硬件 VP2，保留上电回落趁时钟运行期间清除显示器 SCDC `0x20` 的次序）与 `RkgDispHdptxDisable` 置位 PHY0 复位的全部路径同步将 `Port0VpStandby` 置 1；下一次 Commit 或唤醒点亮端口 0 成功时清零 `Port0LeftOff` 与 `Port0VpStandby`，并按 `RkgDispCalcPort0CursorLateBind` 为待机启动延后的端口 0 补绑一次硬件光标图层。上电失败不排 10 秒重写回线程。
- 上电失败关输出清空 `Tgt[0]` 的 EDID 缓存之后重启 GPU 设备时的恢复链路：
  1. 停止设备阶段（`RkgDispStop`）：排在 `RkgDispRestorePort0("stop")` 之前的光标图层解绑（`RkgDispCursorLayerUnbind`）与反向桌面换窗（`RkgDispPort0DeskSwitchTo` 切回 `ESMART2`）在端口 0 不出帧时仅将写组写入影子寄存器与软件缓存并更新记录（反向换窗直接以可用的 `FwScanPa` 填入 `ESMART2` 的 `MST`，不写入光圈段内的 `CLUSTER2` 地址，随其后写回本体的 `CFG_DONE` 一并生效），不轮询等待 `CFG_DONE` 自清；接着当 `FirstPortModeset` 非 0、快照有效且 `Tgt[0].EdidValid` 为 0（`RkgDispCalcRestoreStopReadEdid` 返回 1）时，`RkgDispRestorePort0` 先经统一入口 `RkgDispPort0EdidRead` 补读一次 EDID（关断态下对 PHY0 按 1080p60 8 位临时锁相打开 `LINKQP` 链路时钟读取，读完按 15 项关断计划将 PHY0 恢复至复位态）。物理显示器仍插在口上时补读取得真实链路上限与 SCDC 声明，随后 `RkgDispModeRestoreBody` 完整恢复固件快照时序并唤醒 VP2 出图（停止设备写回即使落入保持当前模式档也经 `RkgDispCalcWbKeptCursorLateBind` 禁止重绑已解绑的光标）；物理显示器已拔下时跳过高码率快照写回并将端口 0 保持关断（记 `W`），紧随其后的 `RkgDispStopHandover` 见端口 0 不出帧时同时检查 `ESMART2` 的 `MST` 活动读回与软件缓存，任一不等于 `FwScanPa` 即写入 `FwScanPa` 影子寄存器与软件缓存并同步源 0 记录，不轮询等待、不置 `Dev->Leaked` 保留光圈段表与缓冲。
  2. 启动设备与子设备枚举阶段：启动接管（`RkgDispStart`）按 `RkgDispCalcPort0TakeoverStandby` 记录 `Port0VpStandby`（VP2 待机或 PHY0 未输出像素时钟时置 1），正向桌面换窗与光标图层绑定在端口 0 不出帧时安全跳过硬件等待（光标图层保留 `Failed = 0` 待点亮后补绑）；子设备 0 描述符查询与目标 0 模式表重建共用的 `RkgDispPort0EdidReadOnce` 统一调用 `RkgDispPort0EdidRead`，在 `CMU_STATUS` 关闭位非 0（开发板实测 `0x0000026a`）时同样先临时锁相打开 `LINKQP` 链路时钟（开发板实测 `0x0000024a`）再经 DDC 读取 EDID 并置回 PHY0 复位，避免直接调用 DDC 触发时钟守卫拒绝。
  3. 时序提交含未点亮目标 0 路径时的输出状态：当 `DxgkDdiSetTimingsFromVidPn` 中目标 0 的路径请求激活输出（`Update` 不为 3、`Active` 非 0）、`FirstPortModeset` 非 0、`PortPowerOff[0]` 为 0 且子设备连接态为已连接，而提交与电源步骤完成后端口 0 仍处于待机或关输出态（`RkgDispCalcSetTimingPort0Unlit` 返回 1）时，将该路径的 `TargetState.ConnectionStatus` 写为 `0xD`（`LinkConfigurationFailed` [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/nc-d3dkmddi-dxgkddi_settimingsfromvidpn.md:67]），不新增连接状态上报路径。
  4. 含未出帧目标时的场同步与翻页完成：复制模式下源同时驱动已点亮的端口 1 与处于待机的端口 0 时，统一就绪掩码将端口 0 的就绪位清 0，源的翻页仅写入端口 1 且仅等待端口 1 的帧起点锁存确认，目标 0 归入不出帧目标集合由端口 1 的 DPC 代为上报完成；当某源下没有任何端口在扫描时，翻页写组发布后（`RkgDispMpoPublish` → `RkgDispQueueNoScanVsync`）立即在中断同步内锁存待生效记录，整张适配器无任何扫描端口且 `Dev->IrqConnected` 为真时同时置 `RKG_DISP_PEND_OFF_SYNTH` 排队一次合成 DPC 上报完成，防止翻页队列超时。

10 秒重写回线程怎样判“有没有出帧”（仅用于 Commit 换模式失败后的快照写回，`RkgDispModePort0RetryThread`，`driver/dispout_mode.c`）：

- `VsyncCount` 由中断服务例程在 VP2 的 `FS_FIELD` 中断里累加。系统经 `ControlInterrupt` 关着 `CRTC_VSYNC` 时，`IrqEnable` 镜像里没有 `FS_FIELD`，VP2 的这一路中断被屏蔽，中断服务例程不运行，计数不涨。这时计数没涨不能说明没有出帧。
- 第一步是纯函数 `RkgDispCalcPort0RetryFirst`，输入 10 秒里的计数增量与镜像：计数涨了判在出帧；计数没涨而镜像里有 `FS_FIELD` 判没有出帧；计数没涨而镜像里没有 `FS_FIELD` 时改看 VP2 的 `INT_RAW`。
- 看 `INT_RAW` 的做法：它是不受 `INT_EN` 影响的锁存位。线程写 VP2 的 `INT_CLR` 清掉 `FS_FIELD` 一位，再等 200 ms（`RKG_DISP_P0RETRY_PROBE_MS`，24 Hz 时至少四帧；等待仍挂在取消事件上），读 `INT_RAW`。第二步是纯函数 `RkgDispCalcPort0RetryProbe`：整段时间的计数涨了判在出帧（当观察期间系统打开 `CRTC_VSYNC` 时，中断服务例程会清 `INT_RAW` 并累加计数，因此先检查计数）；`INT_RAW` 的 `FS_FIELD` 置位判在出帧；否则判没有出帧。
- 清 `INT_RAW` 的这一位只在中断被屏蔽时做：这时中断服务例程不处理它，清掉不会抹掉待处理的事件。
- “屏蔽时 `INT_RAW` 的 `FS_FIELD` 仍然置位”没有在开发板上单独验证过 [推断]。不成立时这一步读到 0，结果是再写回一次，与只看计数时相同。

### 恢复接管留下的待重试

`PortPowerOff[口]` 为 1 有两种来由：显示器关闭时本模块关停了这一口；或[休眠恢复后重新接管](../../boot-bugcheck/resume-takeover/README.md)（`DSP-BOOT-RESM`）重做这一口失败，把它记回关着。第二种由 `PortResumeRetry[口]` 标出：

- 恢复接管入口重做某个口之前把 `PortPowerOff` 记成 1（步骤表按它取唤醒表），调 `RkgDispPortPowerOn`。端口 1 失败，或端口 0 未执行关输出收口即失败（如锁外 10 秒重写回线程未退出，由 `RkgDispCalcResumePort0FailAction` 判为 `RETRY`）时，把 `PortPowerOff` 记回 1 并置 `PortResumeRetry`，让翻页、Commit 与光标在这一口上只记不写，等下一次重做。
- 若休眠恢复重做端口 0 时请求模式与 1080p60 回落两次尝试均失败并已由 `RkgDispModeOffLocked` 关输出、清空 EDID 缓存与模式表并清连接态（`RkgDispCalcResumePort0FailAction` 判为 `DISCONNECT`），不再置矛盾的 `PortPowerOff[0] = 1` 与 `PortResumeRetry[0] = 1`（否则下次唤醒核对见 `!RkgDispPort0Connected` 直接回 `DONE` 使待重试失效，且系统未收到断开通知而陷入黑屏僵死），同时跳过端口 0 图层重放（`Port0LeftOff != 0`），在放掉 `Disp->Lock` 并重设热插拔检测后经 `RkgDispHpdQueuePort0PowerDisc` 与 `PowerDdiInFlight` 守卫在 DDI 外上报子设备 0 断开。
- 重做由下一次“开”的请求触发：子设备 D0，或 `Active` 为 1 的时序提交（口记着关时每次这样的提交都提“开”）。门槛为 1 时就是正常的唤醒。门槛为 0（`Port0PowerOff` 或 `FirstPortModeset` 写 0）时请求只记录；`RkgDispCalcChildPowerAction` 对“开且 `PortResumeRetry` 非 0”返回重做，`RkgDispPortPowerRequest` 先写一行 W，再执行与正常唤醒相同的步骤（收重写回线程、唤醒、失败时关输出并报断开、点亮成功时补写光标、补唤醒第二个口）。没有这条路径时，门槛为 0 的第一个口会一直停在记着关的状态。
- 门槛为 0 的其余请求不变：“关”只记录；没有待重试的“开”只记录。待重试还在而来的是“关”时另写一行，写明下一次“开”的请求重做。
- 唤醒步骤走过一遍之后（不论成败）`RkgDispPortPower` 把 `PortPowerOff` 与 `PortResumeRetry` 都清 0。失败时这一口按“唤醒失败之后的状态”处理：停在关输出态（`Port0LeftOff` = 1）并报告断开，等下一次 Commit 或重新接上。
- 重做统一走端口 0 的恢复步骤表（核对、点亮、扫描地址）；若 `Port0AppliedValid` 为 0，核对直接返回 `DONE` 并置 `Port0LeftOff` = 1，不写回固件快照，等下一次 Commit 重新点亮。
- `FirstPortModeset` 为 0 时恢复接管不重做第一个口，`PortResumeRetry[0]` 不会置上。

### 并发与加锁

- IRQL：PASSIVE。
- 事件表、门槛与子设备电源请求的处置是纯函数，不取锁。`PortResumeRetry` 在持 `Disp->Lock` 时读写。
- 各调用路径按自己的并发规则执行，见上表与 [README.md](README.md) 的排障一节。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 两个来源共用一个入口，口的关开状态只记一份 | 关口与唤醒的门槛、步骤与失败处置改一处即可；两个来源先后到达时按同一份状态取表，不会关两次、开两次 | 时序提交一侧另写一套关开逻辑；或各来源各记一份“这个口关没关” | `driver/dispout_child.c` 的 `RkgDispPortPowerRequest` |
| 时序提交的 `Active` 按口的状态对账，不只按变化判 | 请求重复到达、上一次没做成、另一个来源改过状态时结果仍然确定；状态相符时不提请求，序列不会多执行一遍 | 只在 `Active` 由 1 变 0、由 0 变 1 时动作（上一次关口被拒之后不再重试） | `driver/dispout_calc.c` 的 `RkgDispCalcSetTimingPower` |
| 被移除的路径不当作关显示器 | 停设备与换拓扑送的是更新类型 3、`Active` 0；当成关显示器会在这两条路上多出一遍关口序列 | 只看 `Active` 位 | 开发板实测的时序提交聚合行；`driver/dispout_calc.c` 的 `RkgDispCalcSetTimingPower` |
| 整次请求持一把专用的锁 | 关第一个口之前要在 `Disp->Lock` 之外收重写回线程，这一段不串起来时，另一个来源的唤醒可以插进来 | 只靠 `Disp->Lock`（收线程时必须放开） | `driver/dispout_child.c` 的 `RkgDispPortPowerRequest` |
| 步骤表做成纯函数，执行侧按表执行 | 两个口各自的步骤与顺序、失败后接着做什么能在电脑上逐格核对 | 在两个入口里各写一串调用 | `driver/dispout_calc.c` 的 `RkgDispCalcPowerSteps` |
| 关闭期间的决定也做成纯函数（事件表、门槛） | 六种事件乘四种关闭状态、开关四种组合都能在电脑上逐格核对 | 在每个调用点各写几个 if | `driver/dispout_calc.c` 的 `RkgDispCalcPowerEvent` |
| 关闭期间收到 Commit 同时保存目标模式、行距与完整窗口几何 `Port0Geom`，不调用 `RkgDispPort0DeskWant` 清空 `Port0Win` | 当源与目标尺寸不同（例如复制模式 1920×1080 缩放至 3840×2160）时，清掉 `Port0GeomValid` 与 `Port0Win` 会导致唤醒按目标宽高与源行距反推失败，且会把关停留下的 `Port0WantDone = 0` 误置回 1 | 仅记录目标模式并清空 `Port0Win`；或唤醒后重放关闭期间那次 Commit | `driver/dispout_vidpn.c` 的 `RkgDispCommitPort0Mode`、`driver/dispout_calc.c` 的 `RkgDispCalcPowerPort0Record` |
| 关闭期间插回不点亮，只读 EDID 并记连接态 | 点亮会占住 VP1，唤醒时点亮入口以 `already lit` 被拒，失败处理又把 PHY1 复位，第二台黑屏还被报成断开 | 仍然点亮，唤醒时靠 `RkgDispVpLit(1)` 判断跳过 | `driver/dispout_hpd.c` 的 `RkgDispHpdChange` |
| 关掉的口的翻页由任一还在出帧的口代报完成 | 系统等不到完成会超时恢复；代报的目标与代报方自己的位图无关 | 关掉的口照旧写硬件或拒绝翻页 | `driver/dispout_irq.c` 的代报段 |
| 关闭期间跳过光标寄存器写入 | 每笔 `CFG_DONE` 都等提交位自清，关着的口不自清，等于每笔等满轮询预算 | 仍然写，容忍超时 | `driver/dispout_cursor.c` 的 `RkgDispCursorMayWrite` |
| 端口 1 关停用拔线撤回的六步，不清连接态等记录 | 序列在板上验证过；系统不该看到断开，恢复要按记录重做 | 直接调 `RkgDispPort1Off` | `driver/dispout_mode.c` 的 `RkgDispModeOffLocked` |
| 端口 0 关停先关叠加窗口、光标窗口与桌面窗口，再让 VP2 进待机，最后置 PHY0 复位 | 与换模式、Linux 的停用同一个顺序：先停用全部平面，VP 不取数之后再停像素时钟；桌面窗口由唤醒的第 6 步记描述、翻页重开，光标窗口只关不撤回图层、由唤醒补写，叠加窗口等下一次多平面翻页 | 只置 PHY0 复位（VP2 在没有像素时钟时停在半帧）；窗口不关 | `driver/dispout_mode.c` 的 `RkgDispModeVpOff`、`driver/dispout_flip.c` 的 `RkgDispMpoPortClose`、`driver/dispout_cursor.c` 的 `RkgDispCursorPortOff`、`driver/dispout_hdptx.c` 的 `RkgDispHdptxPhyPowerOff` |
| 新加 `RkgDispHdptxPhyPowerOff`，不用 `PhyAbort`、`StopCleanup` | 那两个只在驱动放开过复位时才写；第一个口没换过模式时复位是固件放开的 | 先换一次模式再关 | `driver/dispout_hdptx.c` |
| 端口 0 关停前核对快照与重走时钟 | 停止设备交还固件时仍需按快照与重走时钟恢复固件输出，没有时关停不动硬件 | 不核对，停止设备无法重锁 PHY0 | `driver/dispout_mode.c` 的 `RkgDispPowerCheck` |
| 从 `RkgDispPort0SetMode` 拆出内部纯尝试函数 `RkgDispPort0TryModeLocked` 供 Commit 与上电共用 | Commit 换模式失败与上电失败的处置不同：Commit 仍按快照写回并排 10 秒重写回，上电改为 1080p60 回落 → 关输出并报断开；拆出纯尝试本体避免双重实现，也彻底消除“持 `Disp->Lock` 重入调 `RkgDispPort0SetMode` 与收重写回线程”的锁序例外 | 上电直接调 `RkgDispPort0SetMode` 并由开关控制是否写回；或在电源模块另抄一份六步序列 | `driver/dispout_mode.c` 的 `RkgDispPort0TryModeLocked`、`RkgDispPowerProgram` |
| 端口 0 上电失败不再写回固件快照，改与端口 1 统一为 1080p60 回落 → 关输出 → 报断开 | 运行中写回开机固件快照会把桌面窗口迁回 ESMART2、把扫描地址切回陈旧固件帧缓冲，并可能在换显示器后输出不兼容时序；改为 1080p60 回落与关输出报断开，与端口 1 及主流 KMS 驱动语义一致 | 失败后按快照写回固件时序并排 10 秒重写回 | `driver/dispout_calc.c` 的 `RkgDispCalcPort0PowerOnNextTry`、`RkgDispCalcPowerFail`；`driver/dispout_mode.c` 的 `RkgDispPowerProgram`、`RkgDispModeOffLocked` |
| 1080p60 回落保持当前桌面窗口并按原源尺寸整屏缩放到 `1920×1080` | 4K 桌面唤醒回落到 1080p60 时，主表面仍是 3840×2160；经 `RkgDispCalcPowerPort0Geom` 在原桌面窗口（`CLUSTER2`/`ESMART2`）上算缩小计划（横向 `0x2002` + 纵向 GT2 隔行抽取）即可完整显示桌面，无需迁回 `ESMART2` 或切回固件帧缓冲；源不可缩放时才退回 1:1 作为最后的处理 | 写死 1920×1080 1:1 导致 4K 桌面翻页被尺寸核对拒掉而黑屏；或迁回 `ESMART2` | `driver/dispout_mode.c` 的 `RkgDispPowerProgram` |
| `Port0LeftOff` 改为原子字段并接入翻页、中断、可见性与光标路径 | 端口 0 上电失败关输出或核对无输出后 VP2 处于待机且无像素时钟，DIRQL 翻页与中断、PASSIVE 可见性与光标必须识别该状态，防止等待 `CFG_DONE` 超时；下一次 Commit 见它非 0 时必重新点亮 | 只靠 `PortPowerOff[0]` 判定（唤醒失败后 `PortPowerOff[0]` 已清 0） | `driver/dispout_state.h`、`dispout_flip.c`、`dispout_irq.c`、`dispout_cursor.c`、`dispout_vidpn.c` |
| 端口 0 恢复的图层几何按 `Port0Geom` → 源提交模式 → `Port0Win` / 生效模式三级次序求解 | 关停前或关闭期间提交保存的 `Port0Geom` 含完整源尺寸、目标矩形与缩放因子；无有效 `Port0Geom` 时按传入本口的源提交模式经缩放计划重算，不再将目标宽高误作源尺寸；两者皆无时保留既有窗口记录回退 | 仅按 `Port0Win` 或生效模式宽高加源行距反推窗口 | `driver/dispout_calc.c` 的 `RkgDispCalcPowerPort0Geom`、`driver/dispout_mode.c` 的 `RkgDispPowerProgram` |
| 恢复时缓冲取最近一次翻页记下的主表面，写法与翻页同一个判定 | 同一块缓冲在翻页与恢复里得出同一个结论；口关着时收到的翻页也记下，唤醒后显示的是最新的一帧 | 取 `PendingPa`/`ScanPa`，缓冲不够长时改为扫描固件帧缓冲 | `driver/dispout_flip.c` 的 `RkgDispDeskRewrite` |
| 失败行同一原因只写第一次 `W` | 显示器每天会关好几次，同一原因反复出现时只计数 | 每次都写 `W` | `driver/dispout_mode.c` 的 `RkgDispPowerLog` |
| 恢复接管失败的“待重试”另用 `PortResumeRetry` 标出，不改 `PortPowerOff` 的含义 | 记着关时翻页、Commit 与光标只记不写的处置对两种来由都对；要区分的只是门槛为 0 时子设备 D0 放不放行 | 失败后直接把这一口记成开着（硬件状态不明时翻页与光标仍然写）；或门槛为 0 时子设备 D0 一律调唤醒（改变没有待重试时的行为） | `driver/dispout_calc.c` 的 `RkgDispCalcChildPowerAction` |
| 重写回线程在垂直同步中断被屏蔽时改看 `INT_RAW` | 计数由中断累加，屏蔽时不涨；按计数判会在写回已经成功之后再写回一次，画面多断一次 | 观察期间临时打开 `FS_FIELD` 中断（要改系统经 `ControlInterrupt` 设下的状态）；读扫描行寄存器（驱动没有用过，偏移与行为没有在开发板上验证） | `driver/dispout_mode.c` 的 `RkgDispModePort0RetryThread` |
| 第一个口关着时系统送来的颜色表只缓存 | 没有像素时钟时 `CFG_DONE` 不自清，装表在持锁时等满预算；唤醒后的重装路径本来就有 | 仍然写，容忍超时 | `driver/dispout_color.c` 的 `RkgDispColorPortState`（Gamma 表与 3D 表的执行层共用）、`driver/dispout_ctm.c` 的 `RkgDispCtmStore`；唤醒步骤进行中这个标志仍是 1，其中的重装也只记待装，由唤醒末尾按装表次数补装 |
| 唤醒末尾 Gamma 表与 3D 表分开补做 | Gamma 表不在用时合在一起判会把 3D 表写两遍 | 只按 Gamma 表的装表次数判 | `driver/dispout_calc.c` 的 `RkgDispCalcPowerOnColor` |
| 蓝屏时不重新点亮关着的第一个口 | 现成的点亮路径都要取锁、映射、分配与睡眠等待，蓝屏入口在 HIGH_LEVEL 不能做 | 为蓝屏另写一套不等待的 PHY0 点亮序列（没有在开发板上验证过的序列可用，PHY0 的寄存器页也没有常驻映射） | `driver/dispout_post.c` 的 `RkgDispPostSystemDisplayEnable` |
| 唤醒换模式时待机前关窗口读回"已关"就一笔不写 | 关停已把窗口关在 VP 待机之前，待机的口提交位不会自清，旧做法每次唤醒换模式必等满轮询预算并写两行 W（开发板实测：cfg_done 不自清 → the desktop window was not closed before standby → already in standby） | 关窗口入口自己判口在不在待机（两个口共用，不知道本口 VP 与调用语境）；照旧等提交位 | `driver/dispout_mode.c` 的 `RkgDispPort0SetMode`、`RkgDispCalcVpStandby`、`RkgDispCalcPort0CloseWait` |
| 端口 0 上电失败收口与热插拔拔掉共用缓存清理与 DDI 外异步上报路径，并在该次时序提交输出中报告 `0xD` | 在 `DxgkDdiSetTimingsFromVidPn` 内同步调用 `DxgkCbIndicateChildStatus`、返回 `0xE` 且保留 EDID 缓存与模式表时，开发板实测目标 0 在系统拓扑查询中仍保持 `available=True`；改为锁内清空 EDID 缓存与模式表（置 `Port0EdidTried` = 1 防止硬件 HPD 为高时重读 DDC）、路径输出填 `0xD`、离开 DDI 后由热插拔线程（或工作项）经统一入口上报音频与子设备断开，无需引入整套连接变化队列 | 在 `DxgkDdiSetTimingsFromVidPn` 内继续同步调用 `DxgkCbIndicateChildStatus`；或实现整套 `DxgkDdiQueryConnectionChange` 连接变化队列 | `driver/dispout_mode.c` 的 `RkgDispPort0ClearCacheAndModesLocked`、`driver/dispout_hpd.c` 的 `RkgDispHpdReportPort0Disconnect` 与 `RkgDispHpdDrainPort0PowerDisc`、`driver/dispout_calc.c` 的 `RkgDispCalcSetTimingPathStatus` 与 `RkgDispCalcPort0DiscDispatch` |
