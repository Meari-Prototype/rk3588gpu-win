# 停机交回的参考

本文件写停机交回 DDI 的入参、出参、返回码与日志行。

## DDI

`DXGKDDI_STOP_DEVICE_AND_RELEASE_POST_DISPLAY_OWNERSHIP`，IRQL = PASSIVE_LEVEL [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_stop_device_and_release_post_display_ownership]。

| 参数 | 方向 | 内容 |
|---|---|---|
| `MiniportDeviceContext` | 入 | `GPU_DEVICE` |
| `TargetId` | 入 | 还留着的目标。可以是任意目标号；驱动按[目标选择](design.md#目标选择)决定保留哪个口，`D3DDDI_ID_UNINITIALIZED` 按目标 0 处理。目标 2（DP）一律不能保留：按“不能保留”处理、改选第一个口 |
| `DisplayInfo` | 出 | 固件帧缓冲的宽、高、行距、格式、物理地址、目标号与 ACPI 号 |

出参的填法：

| 字段 | 值 |
|---|---|
| `Width`、`Height`、`Pitch` | 接管时选定的初始模式 |
| `ColorFormat` | `X8R8G8B8` 或 `A8R8G8B8` |
| `PhysicAddress` | `FwScanPa` |
| `TargetId` | 真正保留的那个口 |
| `AcpiId` | 保留第一个口且回执成功时用回执值，否则 0 |

交回之前驱动把 `PhysicAddress` 上那块缓冲清成黑，宽、高、行距用的就是上表这一组值：整块等于行距 × 高，每行写宽 × 4 字节。

## 清黑范围的判定

`RkgDispCalcPostClean(KeepPort, Width, Height, Pitch, Out)` 是纯函数，放在 `driver/dispout_calc.c` 末尾。回值 `RKG_DISP_POST_CLEAN_*` 与结构体 `RKG_DISP_POST_CLEAN` 在纯头 `driver/dispout_calc.h`，驱动、纯函数文件与主机单测共用这一份。

| 回值 | 值 | 条件 | 调用方的动作 |
|---|---|---|---|
| `RKG_DISP_POST_CLEAN_OK` | 0 | 范围可用 | 映射并清黑 |
| `RKG_DISP_POST_CLEAN_BAD_ARG` | 1 | 出参为空，或保留口不是 0 与 1 | 一笔不写，返回 `STATUS_UNSUCCESSFUL` |
| `RKG_DISP_POST_CLEAN_BAD_GEOM` | 2 | 宽或高为 0 | 同上 |
| `RKG_DISP_POST_CLEAN_BAD_PITCH` | 3 | 行距小于宽 × 4 | 同上 |
| `RKG_DISP_POST_CLEAN_TOO_BIG` | 4 | 整块超过 `RKG_DISP_POST_CLEAN_MAX`（256 MiB） | 同上 |

失败时 `Out` 的五个字段都留在 0，调用方据此一笔内存都不写。范围可用时 `Window` 给出保留口的图层窗口：保留第一个口是 `RKG_DISP_WIN_ESMART2`（8），保留第二个口是 `RKG_DISP_WIN_ESMART0`（2）。

## 第二个口待机回执的处置

第二个口关输出时等 VP1 的 `INT_RAW` bit6（`DSP_HOLD_VALID`）：置上表示“待机在当前帧结束时生效”的回执已经来了。`RkgDispVpStandby` 在等之前先清这一位，之后没有别人清它，因此关输出之后读到的值就是那一次等待的结果（`driver/dispout_vop2.c`、`driver/dispout_core.c`）。

回执只对“这一次关才进待机”有意义。关输出之前先读一次 VP1 的 `DSP_CTRL` 的待机位（bit31），并看复制标志：两者任一为真时，VP1 本来就在待机，这一次关没有帧结束可等（`driver/dispout_core.c`、`driver/dispout_mode.c` 的复制入口）。复制模式下 VP1 从复制入口起就在待机，关输出时再置一次 standby 位不会产生新的帧结束。

判定函数是 `RkgDispCalcPort1HoldAction(Held, StandbyBefore, RetryHeld)`，放在 `driver/dispout_calc.c` 末尾。入参是三个事实：关之后读到的回执、关之前是否已在待机、再关一次之后读到的回执。

| 回值 | 值 | 条件 | 调用方的动作 |
|---|---|---|---|
| `RKG_DISP_CALC_P1HOLD_NONE` | 0 | 关之前不在待机，关之后读到回执 | 不动硬件、不计数 |
| `RKG_DISP_CALC_P1HOLD_RETRIED` | 1 | 关之前不在待机、第一次没有读到，按显示器电源关输出的待机一步再关一次之后读到 | 计数，块与池正常释放 |
| `RKG_DISP_CALC_P1HOLD_LEAK` | 2 | 关之前不在待机，两次都没有读到 | 置 `Dev->Leaked`，光圈段的表与池不释放，计数 |
| `RKG_DISP_CALC_P1HOLD_ALREADY` | 3 | 关之前已在待机（待机位已置上，或复制标志非 0） | 不读回执、不再关一次、不计数，块与池正常释放 |

“已在待机”先判：这一类的回执永远不会来，再关一次也不会来。判成泄漏会让每次停设备都写 `reboot required`。

“再关一次”调的是显示器电源关输出那五步（先关链路，再走撤回的硬件四步）里 VP_OFF 一步用的同一个函数 `RkgDispVpStandby`：重写 `DSP_CTRL` 的 standby 位、发本口 `CFG_DONE`、清并再等回执（`driver/dispout_core.c`、`driver/dispout_mode.c`）。这一次发生在 `RkgDispVpRestore` 已经写回接口位与 `CLKSEL_CON112`、PHY1 已复位之后。这时还能不能等到“待机在当前帧结束时生效”的回执，未验证。

开发板实测：一次停止读到 `int_raw 0x000002af`（bit6 没有置上）、`dsp_ctrl 0x8000000f`（bit31 standby 已置上）、`polls 8 106 ms`。关之前 VP1 已在待机，属于第四种：回执本来就不会来，那一次停止没有留下正在被扫描的已释放内存。

## 返回码

| 返回码 | 条件 |
|---|---|
| `STATUS_SUCCESS` | 扫描地址已写回并确认、光标已关、帧缓冲已清、保留口已可见、信息已填、设备已停 |
| `STATUS_NOT_SUPPORTED` | 入参目标没有接显示器，或目标号不是 0、1 与 2：没有可保留的画面 |
| `STATUS_UNSUCCESSFUL` | 没有显示上下文、没接管、两个口都不能用、写回未确认、第一个口没有关成、模式不可用、清黑范围不合格或映射失败、光标没有确认关掉、保留口没有点亮、停设备失败 |

返回码不参与系统的回退状态机：dxgkrnl 在成功与失败两条支路汇合之后才写它的回退状态，写入值与返回码无关（`DpiFdoStopDeviceAndReleasePostDisplayOwnership`，见[适配器启动](../../../external/dxgkrnl/adapter-startup.md#撤销回退的门)）。返回码只决定 POST 槽留下什么：成功且宽度非 0 时是本驱动报告的几何，宽度 0 时目标号记 `-3`，失败时整槽清零、目标号记 `-1`。

## 日志

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.post: stop+release: target <入参> -> keep port <0\|1> (<规则名>): firmware fb 0x… …x… pitch … fmt … acpi …, port 0 <去向>, port 1 <去向>; the screen stays on the firmware buffer, stopping the device` | I | 交还成功。规则名说明为什么保留这个口。第一个口的去向是 `on the firmware buffer`（保留第一个口）或 `off (phy0 resets asserted after the hand back)`（保留第二个口）；第二个口的去向是 `on the firmware buffer`、`off (closed by the device stop)` 或 `not lit (nothing to close)` |
| `disp.post: stop+release: no display context for target …` | W | 显示上下文不在，无法交回 |
| `disp.post: stop+release: target … -> keep port none (<规则名>); nothing was touched, returning NOT_SUPPORTED so the system calls StopDevice` | W | 入参目标没有接显示器或目标号越界：一笔没有写 |
| `disp.post: stop+release: target … -> keep port none (<规则名>); returning failure so the system calls StopDevice` | E | 两个口都不能用 |
| `disp.post: stop+release: no usable firmware scan address (0x…); the display was not taken over, returning failure so the system calls StopDevice` | W | 没接管过 |
| `disp.dp: target 2 output stopped for stop+release: vp0 in standby, dsp_if_en 0x… (dp0 enable cleared), video stream off, controller powered off` | I | 目标 2 已点亮时按停止设备的顺序关掉它（`RkgDispDpOutputStop`，`driver/dispout_dptgt.c`）；没点亮时没有这一行 |
| `disp.post: stop+release: port 0 is still at 0x…, the firmware address 0x… was not confirmed; returning failure (the system calls StopDevice)` | E | 写回没有确认 |
| `disp.post: stop+release: port 1 is still at 0x… (status 0x…, rollback …), the firmware address 0x… was not confirmed; returning failure (the system calls StopDevice)` | E | 保留第二个口时它的视频端口没有换过去 |
| `disp.post: stop+release: port 1 is afbc and the linear desktop table for the firmware framebuffer (…x… pitch …) was not confirmed (status 0x…, rollback …); returning failure (the system calls StopDevice)` | E | 保留第二个口、桌面是 AFBC 时，退回线性的整张表没有确认；括号里是固件帧缓冲的几何、状态与回写结果 |
| `disp.post: stop+release: port 0 was not closed (<原因>), so both ports would show the firmware buffer; returning failure (the system calls StopDevice)` | E | 保留第二个口时第一个口没有关成：原因取 `RkgDispPortPowerOff` 给的那一步（例如 `FirstPortModeset is 0`、`phy0 resets not asserted`、`no port 0 snapshot`） |
| `disp.post: stop+release: the takeover mode is unusable (…x… pitch …), cannot hand back` | E | 几何不可用 |
| `disp.post: stop+release: format … is not one of the two 32-bit formats the system allows, reporting A8R8G8B8` | W | 回执格式不是两种 32 位格式之一，按 `A8R8G8B8` 报告 |
| `disp.post: stop+release: the device stop failed (status 0x…)` | E | 停设备失败 |
| `disp: stop: PD_ESMART is off after the power-on timeout: the cursor, overlay, restore and handover steps are skipped; port 0 is not handed back to the firmware framebuffer` | E | 停设备开域超时、`SYS_STATUS0` bit15 说 `PD_ESMART` 关着：四步整步跳过，ESMART1～3 的块一个都不读不写，第一个口没有交回（`RkgDispStop` 写一次） |
| `disp.post: stop+release: PD_ESMART is off, ESMART2 cannot scan the firmware framebuffer; returning failure (the system calls StopDevice)` | E | POST 交还在 `RkgDispStop` 之后判到同一个状态：ESMART2 不能扫固件帧缓冲，回 `STATUS_UNSUCCESSFUL`，不读 ESMART2 与两个口的光标窗口 |

### 交回前的清理

交回行之前按下面的顺序出现；每步成功一行 `I`，失败一行 `E` 并写原因（`driver/dispout_post.c`）。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.post: stop+release: the hardware cursor layer (esmart3) is off (region0_ctrl 0x…), nothing written` | I | 光标图层本来就没有开（`RkgDispStop` 的光标一步已解绑），一笔没有写。本行与下面三行对两个口的光标窗口各写一次，第二个口的行里窗口名是 `esmart1` |
| `disp.post: stop+release: the hardware cursor layer (esmart3) was still on, now closed: region0_ctrl 0x… -> 0x…, commit confirmed (polls … … ms), readback win_en 0` | I | 光标还开着，这里关掉并读回确认 |
| `disp.post: stop+release: the cursor window (esmart3) has no offset in the window table; the hardware cursor cannot be confirmed off` | E | 窗口表里没有 ESMART3：无法确认 |
| `disp.post: stop+release: the hardware cursor layer (esmart3) is still on: region0_ctrl 0x… -> wrote 0x…, commit TIMEOUT\|confirmed (polls … … ms), readback 0x… (win_en …)` | E | 关不掉：读回里 `WIN_EN` 还是 1，或提交超时 |
| `disp.post: stop+release: the hardware cursor layer could not be confirmed off; returning failure (the system calls StopDevice)` | E | 光标没有确认关掉，交回返回失败 |
| `disp.post: stop+release: cannot clear the firmware framebuffer (…x… pitch …, keep port …): plan rejected (…); returning failure (the system calls StopDevice)` | E | 清黑范围不合格。括号里是原因：`width or height is 0`、`pitch is shorter than one row of 32-bit pixels`、`the block is larger than 256 MiB`、`bad argument` |
| `disp.post: stop+release: nothing to clear (framebuffer 0x…, … bytes)` | E | 没有固件帧缓冲或范围是 0 字节 |
| `disp.post: stop+release: mapping the firmware framebuffer 0x… (… bytes, PAGE_READWRITE \| PAGE_WRITECOMBINE) failed; the buffer stays as it is` | E | 映射失败，缓冲没有动 |
| `disp.post: stop+release: firmware framebuffer 0x… cleared to black (…x… pitch …, … bytes through a write-combined mapping, unmapped)` | I | 已清黑并解映射。宽取每行字节数除以 4，与交回行报告出去的宽一致 |
| `disp.post: stop+release: the firmware framebuffer was not cleared; returning failure (the system calls StopDevice)` | E | 清黑没有做成，交回返回失败 |
| `disp.post: stop+release: port <n> window <w> is already visible (region0_ctrl 0x…), nothing written` | I | 保留口的桌面窗口本来就开着，一笔没有写 |
| `disp.post: stop+release: port <n> window <w> visible: region0_ctrl 0x… -> 0x…, commit confirmed (polls … … ms), readback win_en 1` | I | 已打开保留口的可见性并读回确认 |
| `disp.post: stop+release: no layer window for the kept port <n> (window <w>); the visibility cannot be set` | E | 窗口表里没有这个窗口，或保留口号越界 |
| `disp.post: stop+release: port <n> window <w> visibility not confirmed: region0_ctrl 0x… -> wrote 0x…, commit TIMEOUT\|confirmed (polls … … ms), readback 0x… (win_en …)` | E | 打开可见性没有确认 |
| `disp.post: stop+release: the kept port <n> is not visible; returning failure (the system calls StopDevice)` | E | 可见性没有做成，交回返回失败 |

三步都成功之后，交回行的行尾是 `the buffer is cleared to black, the cursor layer is off and the kept port is visible; the screen stays on the firmware buffer, stopping the device`（`RkgDispPostStopAndRelease`，`driver/dispout_post.c`）。

## 目标选择的规则名

规则名是 `RkgDispCalcPostKeep` 返回的英文短语，原样写进日志，与出参无关，只用于判读（`driver/dispout_calc.c`）。规则名只说为什么保留这个口，不说其余口的去向：保留第二个口时，第一个口在同一次调用里按显示器电源的关输出步骤关掉，两个口的去向写在同一行的 `port 0`、`port 1` 两段里。

| 规则名 | 保留的口 | 情形 |
|---|---|---|
| `target 0 keeps the firmware framebuffer` | 0 | 入参目标 0 在活动拓扑、模式宽高等于固件帧缓冲 |
| `target 0 is not in the active topology, the firmware framebuffer and timing go back` | 0 | 入参目标 0 没有源为它提供画面 |
| `the port 0 mode differs from the firmware framebuffer, the firmware timing goes back` | 0 | 入参目标 0 换过模式 |
| `target 1 keeps its own port on the firmware framebuffer` | 1 | 入参目标 1 在活动拓扑、模式宽高等于固件帧缓冲 |
| `target 1 is not in the active topology, port 0 keeps the firmware framebuffer` | 0 | 入参目标 1 没有源为它提供画面 |
| `the port 1 mode differs from the firmware framebuffer, port 0 keeps the firmware framebuffer` | 0 | 入参目标 1 的模式宽高与固件帧缓冲不同 |
| `target 2 cannot be kept (its dp output runs on vp0 at its own mode and link rate), port 0 keeps the firmware framebuffer` | 0 | 入参目标 2 且它已点亮：改选第一个口 |
| `target 2 cannot be kept (its dp output is not lit), port 0 keeps the firmware framebuffer` | 0 | 入参目标 2 且它没点亮：结论相同，名字写出 DP 输出没点亮 |
| `the target has no monitor connected` | 无 | 入参目标（0 或 1）没有接显示器：返回 `STATUS_NOT_SUPPORTED` |
| `both ports are lit; accepting the hand back would leave the other port without cleanup` | 无 | 两个 HDMI 口都在活动拓扑里（`Active` 非 0，都有源喂它）：返回 `STATUS_NOT_SUPPORTED`，让系统走普通停设备 |
| `no such target (this driver owns targets 0, 1 and 2)` | 无 | 目标号不是 0、1 或 2：返回 `STATUS_NOT_SUPPORTED` |
| `neither port can be kept: target 1 cannot stay and port 0 has no monitor` | 无 | 目标 1 留不住、第一个口也没接：返回 `STATUS_UNSUCCESSFUL` |
| `neither port can be kept: target 2 cannot stay and port 0 has no monitor` | 无 | 目标 2 不能保留、第一个口也没接：返回 `STATUS_UNSUCCESSFUL` |

## 第二个口的停机日志

停止与移除时按下面的顺序出现；第二个口没有点亮过、`PortMask` 不含端口 1 时不出现。

| 日志行 | 级别 | 含义 |
|---|---|---|
| `disp.hpd: hdmi1 status change: …` | I | 只在停止前正好有一次稳定态变化时出现；线程随后退出 |
| `disp.mode: port 1 off: layer closed, vp restored (wait hold 1), phy1 reset, tx_on restored` | I | 第二个口已按逆序关掉 |
| `disp.vop2: layer unbind (window 0 port 1): … win_en 0` | I | 图层已解绑 |
| `disp.vop2: port 1 restore (stage 0x…, wait hold 1): vp -> interface -> cru` | I | VP1 撤回：背景、待机、接口位、CRU |
| `disp.phy: port 1 stop cleanup: back to entry state` | I | PHY1 三个复位已重新置位 |
| `disp.vop2: port 1 standby confirmed: int_raw 0x… after the clear -> 0x…, … polls … ms, dsp_ctrl now 0x…` | I | 待机回执在关输出那一次就来了。这一行由 `RkgDispVpStandby` 写（`driver/dispout_vop2.c`） |
| `disp.vop2: port 1 standby not confirmed: int_raw 0x… after the clear -> 0x…, … polls … ms, dsp_ctrl now 0x…` | W | 回执没有来 |
| `disp.vop2: port 1 standby was not confirmed by the close: int_raw 0x…, dsp_ctrl 0x… (standby 0\|1), so the output is closed once more` | W | 关之前不在待机、关之后读回没有见到回执，按待机一步再关一次 |
| `disp.vop2: port 1 was already in standby before the close (dsp_ctrl 0x…, clone 0\|1): no frame end to wait for, so there is no standby receipt and nothing is leaked` | I | 关之前已在待机：不读回执、不再关一次、不置 `Dev->Leaked`，块与池正常释放。开发板实测的那次停止属于这一种 |
| `disp.vop2: port 1 standby confirmed on the second close: int_raw 0x…, dsp_ctrl 0x…` | I | 再关一次确认了，块与池正常释放。判定与这一行用同一次读回。这一次读回发生在接口位、`CLKSEL_CON112` 与 PHY1 复位之后，能否等到回执未验证 |
| `disp.vop2: port 1 standby still NOT confirmed after the second close: int_raw 0x… was 0x… before it, dsp_ctrl 0x…, and the port was not in standby before the close (dsp_ctrl 0x…); … vp1 may still scan the scanout segment, so it is kept (leaked on purpose, scanout block leaks n): reboot required` | E | 关之前不在待机、两次都没有确认：块与池不释放，`Dev->Leaked` 置上 |
| `disp.mode: port 0 retry thread stopped (destroy)` | I | 解映射之前那次带上限的等待等到了线程退出 |
| `disp.mode: port 0 retry thread did not exit within 5000 ms after cancel (destroy): …` | E | 那次等待仍没有等到，随后保留上下文 |
| `stop device: disp leaks: scanout block n, display context n, vop_mmu paging n, port 1 standby unconfirmed n (n confirmed on the second close), reset n (refused n)` | I | 停设备进入销毁路径时的一行，写四处故意泄漏的累计次数、再关一次确认的次数与复位次数（含被拒次数）；当 `Dev->Disp` 为空时，销毁直接返回，没有这一行（`driver/dispout_core.c`） |
| `disp: context destroyed` | I | 上下文已放；光圈段的表与池随后由 `device.c` 释放（当 `Dev->Leaked` 为真时不释放） |

复制模式下先出现 `disp.mode: port 1 off: …`，其中 `DSP_IF_EN` 的 `[19:18]` 已随撤回写回 0；没有单独的“复制退出”日志行。
