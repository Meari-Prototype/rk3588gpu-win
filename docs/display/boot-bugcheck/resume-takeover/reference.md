# 休眠恢复后重新接管的参考

本文件写日志行、开关与计数器的含义。

## 日志

日志前缀是 `disp.resume:`。地址是物理地址，宽度与行距按像素与字节记。`<tag>` 是入口的来由，适配器 D0 时是 `power D0`。

| 日志行 | 含义 |
|---|---|
| `disp.resume: <tag>: no display takeover (GpuDisplay … vop2 …): the firmware display is left as it is, the vsync interrupt is still re-set` | 有显示上下文，但 `GpuDisplay` 为 0 或 VOP2 没有映射。不做接管与热插拔，只重设垂直同步中断，随后是 `disp.irq: re-arm:` 与 `vsync interrupt re-set` 两行。两个开关都为 0 时没有显示上下文，入口直接返回，这一行也不写 |
| `disp.resume: <tag>: scan 0x… main 0x… firmware 0x…, timing …, port 0 wanted … standby …, port 1 wanted … enabled … -> <判定>` | 判定的全部输入与结果。`timing` 是 `matches the applied mode` 或 `DIFFERS from the applied mode` |
| `disp.resume: <tag>: acquire: status 0x… w … h … pitch … fmt … pa 0x… target … acpi …` | 重新接管时取的回执原文。字段顺序与开机接管的 `disp.post: acquire:` 相同 |
| `disp.resume: <tag>: acquire fallback: status 0x… width … height … pitch …: the receipt is not usable, the takeover uses the readback above` | 回执宽度为 0、高度为 0、行距不够或状态失败。判定仍取读回 |
| `disp.resume: <tag>: port 0 re-takeover by the mode switch six steps (timing differs from the applied mode / vp2 in standby) done/FAILED: … (PortPowerOff[0] …, failures …)` | 时序不同或 VP2 在待机，经过端口 0 的恢复表。失败时表自己按快照写回，详情在 `disp.power:` 与 `disp.mode:` 行。`FAILED` 时行末另有 `; port 0 stays recorded off and is retried at the next child D0 of uid 0 (also when Port0PowerOff is 0), flips and commits are only recorded until then`：这一口记回关着并置了 `PortResumeRetry[0]` |
| `disp.resume: <tag>: port 0 timing differs / vp2 is in standby but Port0AppliedValid is 0 (FirstPortModeset …): no target mode to program, no register written, the next commit re-configures port 0` | 没有可重编的目标模式。一笔不写 |
| `disp.vop2: switch port 0 -> 0x… confirmed: polls … … ms, readback 0x… cfg_done 0x…`（`TIMEOUT` 时 `confirmed` 换成 `TIMEOUT`；按 AFBC 写或同一笔带行距时末尾另有 `(afbc layout)` 或 `(window pitch written in the same cfg_done)`） | 重写桌面窗口那一步的写点提交（整张表或只写地址）。`polls` 是读回轮询的次数，紧随的毫秒数是用时（每 5 ms 读一次，预算 100 ms）；`readback` 是轮询结束时该口 MST 的读回；`cfg_done` 是同一次读回的 `CFG_DONE` 值。出现在写回目标地址之后、下一行 `settled` 之前；`TIMEOUT` 时紧跟回写旧值的 `disp.vop2: port 0 rollback -> …`，本入口记 `NOT rewritten`。两种括注的含义见[翻页的参考](../../scanout/flip/reference.md#日志行) |
| `disp.resume: <tag>: port 0 timing unchanged, desktop window rewritten and settled/NOT rewritten: main 0x… -> target 0x… (scan 0x…): <结论或原因>` | 时序没变时按软件状态重写桌面窗口（`RkgDispDeskRewrite`，与翻页同一个判定）。`main` 是判定用的主表面地址，`target` 是这次写的缓冲（最近一次翻页记下的主表面），`scan` 是写完之后再取的扫描寄存器读回。写点那一步自己就等读回（每 5 ms 读一次、100 ms 预算）。结论与原因串：`whole window table written, the readback matches`（整张表写成）、`address written (the window is not described by the driver), the readback matches`（窗口归固件，只写地址）、`the window is not described by the driver and the port already scans the main surface, no write`、`the buffer belongs to an earlier commit than the window description` 等配不上描述的原因（与翻页不写本口的原因同一组，一笔不写）、`the source has no usable main surface recorded by a flip`（没有可写的缓冲）、`the window table is rejected …` / `the table timed out, the desktop window is closed` / `the address was not confirmed, the old address is back`（写点拒绝或超时，紧邻的 `disp.vop2` 行写原因） |
| `disp.resume: <tag>: port 1 re-lit from the applied mode …x… clk … khz done/FAILED: … (PortPowerOff[1] …, failures …)` | 第二个口按已应用的模式重新点亮。`FAILED` 时这一口记回关着并置 `PortResumeRetry[1]`，由它自己的子设备 D0 或第一个口唤醒之后的补唤醒重做 |
| `disp.irq: re-arm: VP0-VP3 INT_EN masked, pending cleared (bits 0x7d); IrqEnable 0x… kept; VP2 INT_EN 0x…, VP1 INT_EN 0x… (passes …): <说明>` | 重设垂直同步中断时两个口写入的 `INT_EN`。`0x00200020` 是打开 `FS_FIELD`，`0x007d0000` 是保持屏蔽。说明有三种：系统关着垂直同步中断，两个口保持屏蔽；两个口都打开；只开第一个口（第二个口没有点亮）。`passes` 大于 1 表示写入期间系统改过开关，已按新值重做。格式见[垂直同步中断的参考](../../scanout/vsync/reference.md)（`DSP-SCAN-VSYNC`） |
| `disp.resume: <tag>: vsync interrupt re-set from the current state: done/FAILED (status 0x…, IrqEnable 0x…)` | `RkgDispIrqRearm` 的结果与当时的镜像。有显示上下文时每次恢复都写，不看 `GpuDisplay` 与 `Vop2Irq` 各自的取值。`FAILED` 只在 VOP2 没有映射时出现，紧邻的 `disp.irq: re-arm: VOP2 not mapped` 一行写原因 |
| `disp.resume: <tag>: hotplug detection re-set (PortMask 0x…): poll thread running/not started, Tgt[1].Connected …, hpd window mapped/not mapped` | 热插拔轮询线程与连接态。已在运行时是空操作 |
| `power D3: adapter went through D3, the display is re-taken over at the next D0` | 适配器进过 D3。只记一笔；此前目标 2（DP）的输出已关、控制器已下电（`disp.dp: target 2 output stopped for adapter D3`），两个 HDMI 口不访问显示寄存器 |

判定名的四种取值：`unchanged`、`port 0 rewritten by the firmware`、`port 1 lost`、`port 0 rewritten by the firmware, port 1 lost`。

`<tag>` 为 `power D0` 的有两个入口：适配器回到 D0（系统唤醒），以及电源循环测试入口（Escape `0x813`，温冷两种模式）。两者的日志格式相同，后者不写置隐藏的那一行 `disp.vidpn: visibility (…)`，见 [design.md](design.md) 的"两条回到 D0 的路径"。

## 模拟入口的日志

Escape `0x814` 的模拟入口（`RkgDispResumeSim`）用同一前缀，入口来由是 `disp resume test`。

| 日志行 | 含义 |
|---|---|
| `escape DISP_RESUME refused: <原因> …` | 六种拒绝原因：`PowerCycleTest` 不是 1、没有显示上下文、接管时没有可用的固件帧缓冲、`Timing.Valid` 为 0、`FirstPortModeset` 为 0、`PortPowerOff[0]` 非 0。都写出字段与取值。最后一种同时写出 `PortResumeRetry[0]`，并说明是子设备关的，还是上一次恢复接管失败后在等子设备 D0 重试 |
| `disp.resume: test: before: class 0x… (…), scan 0x… main 0x… firmware 0x… standby …, port 0 wanted … port 1 wanted … enabled …` | 模拟前的判定输入与结果 |
| `escape DISP_RESUME: writing the first port back to the firmware framebuffer 0x… failed (status 0x…, rollback …)` | 写回没有成功。不停留，仍然调接管入口 |
| `escape DISP_RESUME: port 1 is still enabled after the standby step …` | 第二个口没有进待机。模拟继续，接管照做 |
| `escape DISP_RESUME: port 1 is not wanted (PortMask 0x…, Tgt[1].Connected …, Port1AppliedValid …): no standby step` | 第二个口不该出图，没有待机这一步 |
| `disp.resume: test: after the firmware write: class 0x… (…), scan 0x… main 0x… standby …, prepare … us (status 0x…)` | 模拟后的判定。第一个口改写与第二个口丢失应同时成立 |
| `disp.resume: test: SIMULATE: the scan address is 0x… after the hold, expected the firmware framebuffer 0x…: a per-frame flip …` | 停留结束时扫描地址不是固件帧缓冲：每帧翻页不获取 `Disp->Lock`，把这 1 s 里的地址写回主表面。`Result.Step` 报告 `SIMULATE` |
| `escape DISP_RESUME done/FAILED: classes before 0x… (…), after 0x… (…), up 0x… (…); ports lit 0x… (wanted 0x…); prepare … us, hold … us, power up … us; firmware fb 0x… timing 0x…/0x…/0x…/0x…` | 最后一行：三个判定、两个口是否重新点亮、三段用时与模拟用的固件值 |

## 注册表开关

本模块不新增注册表开关。它读取现有的五个：

| 开关 | 取值 | 生效时机 | 本模块的用法 |
|---|---|---|---|
| `GpuDisplay` | 0 关，非 0 开（缺省 1） | `DriverEntry` 读 | 为 0 时两个口都不在本模块的 `PortMask` 里；`Vop2Irq` 也为 0 时没有显示上下文 |
| `FirstPortModeset` | 0 关，非 0 开 | 第一次取快照时读并缓存 | 为 0 时第一个口不归驱动管，不判定也不写 |
| `Vop2Irq` | 0 关，非 0 开 | `DriverEntry` 读 | 只决定 `GpuDisplay` 为 0 时有没有显示上下文。有上下文就重设垂直同步中断；`GpuDisplay` 为 0 时只重设中断，不做接管 |
| `Hdmi1Port` | 0 关，非 0 开 | 启动设备时读 | 决定 `PortMask` 的 bit1；为 0 时没有第二个口可报告，热插拔是空操作 |
| `PowerCycleTest` | 0 关，1 开（缺省 0） | 启动设备时读 | 只给模拟入口 `0x814` 用：不是 1 时一律拒绝 |

`Port0PowerOff`（缺省 1）不是恢复开关，是显示器电源的第一个口门槛。缺省配置下系统关显示器时子设备把第一个口关停，`PortPowerOff[0]` 记 1；本模块见到它非 0 时不判定第一个口，第一个口由随后的子设备 D0 恢复。`Port0PowerOff` 写 0 时子设备关第一个口不动硬件，`PortPowerOff[0]` 保持 0，本模块仍然判定第一个口。本模块重做第一个口失败时把 `PortPowerOff[0]` 记回 1 并置 `PortResumeRetry[0]`；这时 `Port0PowerOff` 写 0 也不妨碍重试，下一次子设备 D0 凭 `PortResumeRetry[0]` 重做唤醒步骤。

## 计数器

| 计数器 | 含义 |
|---|---|
| `Disp->Mon.PowerFails[0]`、`Disp->Mon.PowerFails[1]` | 端口恢复失败的累计次数。本模块的恢复失败会加一 |
| `Disp->Mon.PowerRequests[0]`、`Disp->Mon.PowerRequests[1]` | 子设备电源请求次数。本模块不改 |
| `Disp->Mon.CursorSkipped` | 第一个口关着时跳过的光标写入次数。恢复后由光标补写行报告 |
| `RkgDispResumeSimRefusals[]` | 模拟入口按六种拒绝原因分别计数；每种原因只在第一次写日志，之后只加这个数，不进 0xE01 |
