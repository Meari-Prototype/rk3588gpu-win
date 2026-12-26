---
id: DSP-SCAN-PORT0
title: 第一个口接管
paths:
  - driver/dispout_core.c
  - driver/dispout_vop2.c
  - driver/dispout_port0.c
  - driver/dispout_regs.h
  - driver/dispout_calc.c
  - driver/escape.c
  - driver/dispout_vidpn.c
  - driver/device.c
---
# 第一个口接管

接管第一个口（丝印 HDMI 1）：沿用固件设好的时序，只换扫描地址。停机时换回接管时读到的地址。
开关 `DeskCluster` bit0 = 1 时，接管之后把桌面从 ESMART2 换到 CLUSTER2；停机与交回固件之前换回 ESMART2。

## 职责

- 开机接管：读第一个口正在扫描的地址，记为停机交还的目标。
- 接管之后的换桌面窗口：CLUSTER2 按 Cluster 打开写表整幅打开（地址与几何取 ESMART2 当前的读回），ESMART2 的
  `WIN_EN` 清 0，一笔提交；提交确认并读回一致才改"当前桌面窗口"的记录，读回不符当场按快照原样写回并留在 ESMART2。
  前提四条与写清单见 [design.md](design.md#接管之后换桌面窗口)。
- 读第一个口的时序寄存器，交给 VidPn 填目标模式。
- 停机交还的写回：把扫描地址写回接管时读到的值，并等画面稳定。触发与回给系统的信息归[停机交回](../../boot-bugcheck/stop-handback/README.md)。
- 目标 0 离开拓扑时，把扫描地址换成接管时读到的固件帧缓冲，不改时序。条件与顺序见 [design.md](design.md#目标%200%20离开拓扑)。
- 停机前换回 ESMART2：整组写回与交回固件都按 ESMART2 的寄存器写，桌面在 CLUSTER2 时先换回，再写回与交还。
- 报显示源数与子设备数；接管失败时源数报 0。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 接管与交还 | `DSP-SCAN-PORT0-TAKE` | 读第一个口正在扫描的地址与四个时序寄存器；停机时写回接管地址并等画面稳定 | `driver/dispout_core.c` 的 `RkgDispStart`、`RkgDispStop`、`RkgDispStopHandover`；`driver/dispout_vop2.c` 的 `RkgDispVop2ReadPort0` |
| 唯一写点与换基址 | `DSP-SCAN-PORT0-WRITE` | 本口桌面窗口的写点：窗口由本驱动描述时每帧写整张窗口表（`RkgDispIssueDeskTable`），窗口沿用固件时只写扫描地址（`RkgDispIssueBaseLayout`），两者都与本口 `CFG_DONE` 同一笔；每帧路径只写不等，PASSIVE 慢路径写后轮询 | `driver/dispout_vop2.c` 的寄存器访问层、`RkgDispIssueDeskTable`、`RkgDispIssueBaseLayout`、`RkgDispSwitchScanBase`、`RkgDispSwitchDesk`、`RkgDispVop2Settle`；`driver/dispout_calc.c` 的 `RkgDispCalcBaseWriteTable` |
| 桌面窗口 | `DSP-SCAN-PORT0-DESK` | 接管之后把桌面从 ESMART2 换到 CLUSTER2（VP2 不出帧或桌面窗口已关时只移记录；整组写回之后由换模式第 6 步移回），停机前换回 | `driver/dispout_vop2.c` 的 `RkgDispPort0DeskSwitchTo`、`RkgDispPort0DeskToClusterClosed`、`RkgDispPort0DeskToClusterLive`、`RkgDispPort0DeskRecord`、`RkgDispPort0DeskSnapCtrl`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0DeskFwdPlan`、`RkgDispCalcPort0DeskTakeoverHow`、`RkgDispCalcPort0DeskClosedPlan`、`RkgDispCalcPort0DeskBackWrites`、`RkgDispCalcPort0DeskRollbackWrites` |
| 固件帧缓冲 | `DSP-SCAN-PORT0-FW` | 目标 0 离开拓扑时把扫描地址换成固件帧缓冲，并判窗口放不放得进 | `driver/dispout_vidpn.c` 的 `RkgDispCommitPort0Left`；`driver/dispout_calc.c` 的 `RkgDispCalcPort0ToFw`、`RkgDispCalcPort0FwFit`、`RkgDispCalcPort0ScanPick`；`driver/dispout_core.c` 的 `RkgDispPort0ScanToFw` |

## 边界

- 接管只读第一个口的寄存器，一笔都不写。
- 改写 VP2 时序不属于本模块，归[第一个口的模式切换](../../hdmi/port0-mode-switch/README.md)。
- 每帧换扫描地址归[翻页](../flip/README.md)；中断与垂直同步上报归[垂直同步中断](../vsync/README.md)。
- CLUSTER2 打开与关闭的写清单归[Cluster 窗口与 AFBC](../../mpo/cluster-afbc/README.md)；本模块只定换窗的时机，
  并把地址与几何交给那张写表。
- 扫描行的换算归[扫描行查询](../scanline/README.md)。本模块只负责让时序寄存器可读。
- 预留、段号与地址换算归[光圈段与 `vop_mmu` 映射](../../../kmd/memory/scanout-segment/README.md)。
- 蓝屏画面与开机画面的内容归[开机与蓝屏画面](../../boot-bugcheck/README.md)。

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/dispout_core.c` | 上下文建立与释放；接管 `RkgDispStart`；交还 `RkgDispStop` 与 `RkgDispStopHandover`；换回固件扫描地址 `RkgDispPort0ScanToFw`；报数目 `RkgDispCounts` |
| `driver/dispout_port0.c` | 第一个口输出状态（`Port0LeftOff`、`Port0VpStandby`）的唯一写者 `RkgDispPort0OutSet`；就绪掩码 `RkgDispReadyMask` |
| `driver/dispout_vop2.c` | 寄存器访问层与软件缓存；唯一写点 `RkgDispIssueBaseLayout`；接管用的只读快照 `RkgDispVop2ReadPort0`；慢路径换基址 `RkgDispSwitchScanBase`；换桌面窗口 `RkgDispPort0DeskSwitchTo` |
| `driver/dispout_regs.h` | 端口表：VP 号、MST 偏移、CFG_DONE 提交值 |
| `driver/dispout_calc.c` | 纯函数：写清单、地址可用性、时序换算、换窗计划与换回写清单 |
| `driver/escape.c` | 0xE03 块表里桌面窗口块的一项（换窗的次数与最近一次结果；结构 `RKG_DISP_DESK_STATE` 在 `driver/dispout_diagout.h`，填充 `RkgDispDeskStateFill` 在 `driver/dispout_vop2.c`） |
| `driver/dispout_vidpn.c` | 目标 0 离开拓扑：`RkgDispCommitPort0Left` |
| `driver/device.c` | 挂钩点：`RkgDispCreate` 与 `RkgDispDestroy` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示骨架与拓扑](../../topology/README.md)（`DSP-TOP`）、[显存管理](../../../kmd/memory/README.md)（`KMD-MEM`）
被依赖：[开机与蓝屏画面](../../boot-bugcheck/README.md)（`DSP-BOOT`）、[颜色与 Gamma](../../color/README.md)（`DSP-CLR`）、[内核侧呈现](../../present/README.md)（`DSP-PRES`）
<!-- docs-tree:deps:end -->

依赖的原因写在 [design.md](design.md#依赖) 中。

## 排障

现象一列按日志原文写。日志行的完整含义见 [reference.md](reference.md)。

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `W disp: port 0 takeover skipped: esmart2 mst 0x… is not a usable scan address (need 0 < pa < 4 GiB, page aligned), vp2 standby N: no display source reported` | 读回的地址为 0、4 GiB 以上或非页对齐；或者没有建上下文 | 先看有没有 `disp: context created`；跳过行本身带 MST 值 | 没有上下文就查 `GpuDisplay` 与 `Vop2Irq` 两个开关；有上下文而地址为 0 时，先确认旧 HDMI 显示驱动是否已停用 |
| `E disp.vidpn: enum: path 0->0 target modality failed 0xc01e030a`，且没有 `disp.vidpn: commit` | 驱动实现了 `DxgkDdiControlInterrupt`，系统要求目标模式带完整时序；时序填不出来就返回 `STATUS_GRAPHICS_INVALID_FREQUENCY` | 找 `disp: vp2 timing:` 与 `disp.vidpn: target 0 timing (VP2 readback)` 两行；没有前一行说明接管没有执行 | 时序读回不合理时驱动返回 CEA-861 1080p60 作为最后的处理；仍被拒就按[目标模式的频率校验](../../../external/dxgkrnl/vidpn-modes.md#目标模式的频率校验)复查系统条件 |
| `E disp: port 0 release FAILED: write back 0x… over 0x… (status 0x…), rollback NOT confirmed; the scanout block is kept (leaked on purpose, VOP2 may still scan it): reboot required` | 交还时写回固件扫描地址没读回确认，VOP2 可能仍在扫描光圈里的缓冲 | 同一行里的 `rollback confirmed` / `NOT confirmed`；再看 `disp.vop2: switch port 0 -> … TIMEOUT` 与 `disp.vop2: port 0 rollback -> …` | 重启开发板。页表与内存池故意不释放，重启后由固件重设扫描地址 |
| `W disp.vop2: base write rejected (#1): port 0 pa 0x…` | 交给写点的地址不合格，一笔都没写 | 看同一行的 `pa`：为 0、4 GiB 以上或非页对齐 | 查翻页那边给的光圈地址，见[翻页](../flip/README.md) |
| `W disp.vidpn: commit: port 0 scan address kept at 0x…, not switched to the firmware framebuffer 0x…: target 0 left the topology (source 0 -> none) but the port 0 window is longer than the firmware framebuffer (pitch x height) (window 2560x1440 pitch 10240 = 14745600 bytes; framebuffer 1920x1080 pitch 7680 = 8294400 bytes; …)` | 第一个口的窗口（行距 × 高）比固件帧缓冲长：只换扫描地址时 VOP2 会读到缓冲之外，因此不换。第一个口的四档已验模式都放得进，不会走到这里 | 同一行带窗口与缓冲的几何和长度；窗口是 `0x0 pitch 0`（`not known`）时原因是按已生效的模式判断的（宽或高大于缓冲、行距不等于缓冲），再看取快照那一行有没有读到 ESMART2 的窗口 | 第一个口停在源的旧缓冲上。先把第一个口换回 1920×1080，再切拓扑 |
| `W disp.vidpn: commit: port 0 scan address 0x… -> 0x… (firmware framebuffer) FAILED (status 0x…), rollback …` | 目标 0 离开拓扑时换地址没读回确认 | 找同一时刻的 `disp.vop2: switch port 0 -> 0x… TIMEOUT` 与 `rollback` 行 | `rollback confirmed` 时第一个口停在旧地址；停设备的交还会再写一次。`NOT confirmed` 时地址未知，重启开发板 |

> 注意：第一个口是唯一出图的口。排查时不要直接写显示控制器寄存器，只能经唯一写点换地址。

## 本目录的文件

- [design.md](design.md)：接管的时机与顺序、交还的条件、并发与加锁规则、设计选择。
- [platform.md](platform.md)：本模块读写的寄存器、写路径与开发板实测值。
- [reference.md](reference.md)：注册表开关、日志行的含义、上报给系统的数目。
- [testing.md](testing.md)：主机单测、开发板判据与验证记录。
