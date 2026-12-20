# 休眠恢复后重新接管的测试

本文件写主机单测与开发板判据。

## 主机单测

命令：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`hosttest_disp` 中休眠恢复的三组用例分别 18 条、8 条与 7 条通过，末行 `SELFTEST-DISP: PASS`。

覆盖：

| 组 | 输入 | 核对 |
|---|---|---|
| 回执可用性 | 开发板实测的回执 `status 0x00000000 w 1920 h 1080 pitch 7680` | 可用 |
| 回执可用性 | 开发板实测的回退 `status 0x00000000 width 0`，回退把宽高改成 1920x1080 | 不可用；判定改用读回 |
| 回执可用性 | 状态失败、高度 0、行距 7676 | 不可用 |
| 三类判定 | 扫描主表面、时序相同、第二个口使能 | 未变 |
| 三类判定 | 扫描地址等于 `FwScanPa`（开发板实测 `0xe76e0000`） | 第一个口改写 |
| 三类判定 | 时序与已应用的模式不同 | 第一个口改写 |
| 三类判定 | VP2 在待机 | 第一个口改写 |
| 步骤表 | VP2 在待机，有生效模式 / 没有生效模式 | 有生效模式时端口 0 的表是 check → program → scan，program 清 standby 位；没有生效模式时同一张表只有 restore，本模块一笔不写 |
| 三类判定 | 第二个口应当出图而没有使能 | 第二个口丢失 |
| 三类判定 | 前两类同时成立 | 两位都置 |
| 不动的组合 | 第一个口不由驱动管、没有主表面、第二个口不该出图、扫描的是第三个地址 | 未变 |
| 开发板回执原样 | 两份回执输入判定 | 判定只看扫描地址，两份都判第一个口改写；回执只决定日志 |
| 判定名 | 未变、两位、非法值 | `unchanged`、两位的组合名、`unknown` |
| 固定停留 | `RkgDispCalcResumeHoldMs()` | 1000 ms，不做参数 |
| 开关 | `PowerCycleTest` 取 1、0、2、`0xFFFFFFFF` | 只有 1 受理 |
| 模拟前 | 扫描主表面、时序相同、第二个口使能 | 未变 |
| 模拟后 | 扫描地址 `0xe76e0000`、时序与已应用模式不同、第二个口待机 | 第一个口改写与第二个口丢失（0x3） |
| 模拟后，时序已相同 | 只靠扫描地址 `0xe76e0000` | 仍是 0x3 |
| 开发板回执原样（模拟入口） | 两份开发板回执 | 有效回执可用、宽度为 0 的回执不可用；模拟后的判定都是 0x3 |
| 模拟没有生效 | 与模拟前相同的输入 | 仍未变，调用方记写回那一步失败 |
| 扫描地址的读回 | 读回等于目标（开发板实测 `0xd919d000`） | 已在扫目标 |
| 扫描地址的读回 | 读回是接管时的固件帧缓冲（开发板实测 `0xe74d0000`） | 固件帧缓冲一格 |
| 扫描地址的读回 | 读回是 0 | 0 一格 |
| 扫描地址的读回 | 读回是其它地址（`0xd919e000`，既不是目标也不是固件帧缓冲） | 其它地址一格 |
| 扫描地址的读回 | 目标本身是固件帧缓冲且读回等于它；接管时没记下固件帧缓冲（`FwScanPa` 为 0） | 前者已在扫目标；后者不认固件帧缓冲这一格（`0xe74d0000` 按其它地址、0 按读回是 0） |
| 扫描地址的读回 | 四格状态名与非法值 | 英文名；非法值 `unknown` |
| 三类判定（D50） | 时序未变、读回是其它地址或 0 | 判第一个口重新接管 |
| 三类判定（D50） | 还没有翻页记下的主表面，读回是固件帧缓冲或其它地址 | 未变：没有可写的目标 |

重设垂直同步中断的两个纯函数由垂直同步中断的两组用例覆盖：`DSP-SCAN-VSYNC setup`（写不写，与设备启动同一个判定）与 `DSP-SCAN-VSYNC rearm`（按镜像开哪几个口），见[垂直同步中断的测试](../../scanout/vsync/testing.md)。

## 开发板判据

1. 安装驱动包后设 `PowerCycleTest` 为 1，重启 GPU 设备，运行 `kmtsmoke -powercycle 3`。每次回到 D0 后内核日志应有一行 `disp.resume: power D0: scan …`。
2. 运行 `kmtprobe -dispresume`：模拟固件接管后应有一行判定不是 `unchanged`，随后有 `port 0 re-takeover` 或 `port 1 re-lit`。第一次模拟是“第一个口改回固件帧缓冲并换了时序、第二个口待机”，两项应都置位。
3. Linkr 在模拟前、停留中、恢复后各截一张。恢复后两个口回到原画面；光标在原位置。
4. 同一次 D0 里应有 `disp.irq: re-arm: …`、`vsync interrupt re-set …: done (status 0x00000000, IrqEnable 0x…)` 与 `hotplug detection re-set …: poll thread running`。缺省配置（`GpuDisplay` 1、`Vop2Irq` 0）下同样要有前两行。只设 `Vop2Irq`（`GpuDisplay` 0）时应有 `no display takeover …` 与前两行，没有 `scan …` 判定行与 `hotplug detection re-set` 行。`re-arm` 一行的 `IrqEnable` 应等于恢复前最近一行 `disp.irq:` 写的镜像；镜像是 `0x20` 时 VP2 的 `INT_EN` 为 `0x00200020`，是 `0x60` 时 VP2 与 VP1 都为 `0x00200020`，是 `0x00` 或 `0x40` 时两者都为 `0x007d0000`。恢复之后翻页仍然得到确认：不出现超时恢复的 `tdr:` 行。
5. 随后到达的子设备 D0 不应再有 `disp.power: port … on step` 行；只允许两种结果：两个口的 `already on`（缺省配置），与 `Port0PowerOff` 写 0 时第一个口的 `recorded, no hardware action`。例外是本次恢复有 `port 0 re-takeover … FAILED` 或 `port 1 re-lit … FAILED` 行：失败的那个口在随后的子设备 D0 重做，有 `disp.power: port … on step` 行；`Port0PowerOff` 写 0 时第一个口的重做之前另有一行 `disp.child: power: uid 0 -> D0: … but an earlier resume takeover failed and left it recorded off …`。
6. 全部日志没有 `disp.resume: … FAILED` 与 `NOT settled`。有失败时按 `Why` 与 `disp.power:` 行查。

模拟用的 Escape 与画面（桌面切到开机画面约 1 秒再回桌面，只切换一次）归模拟固件接管的测试入口，见[诊断类 Escape](../../../kmd/diagnostics/diag-escapes/README.md)（`KMD-DIAG-DESC`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-27 | 0.0.1027.9999 | 主机单测 18 条与 8 条通过；未上板 |
| 2026-11-10 | 30.0.1110.1336 | 通过。判据 1：`kmtsmoke -powercycle 3` `pass=3 fail=0`，`disp.resume: power D0: scan … -> unchanged` 3 行。判据 2：模拟后 `class 0x3 (port 0 rewritten by the firmware, port 1 lost)`；回执不可用（`status 0xc000000d width 0`），改用读回；第一个口 `scan address settled … the target was written back, the readback matches`，第二个口 `re-lit from the applied mode 3840x2160 clk 594000 khz done`。判据 3：三张 Linkr 截图都是桌面（停留约 1 秒的开机画面没有截到）。判据 4：`hotplug detection re-set (PortMask 0x3): poll thread running`；垂直同步中断在现行配置下不开（`Vop2Irq 0`），日志写 `nothing to re-arm`。判据 5：`disp.power: port 1 on step` 9 行都在重新点亮第二个口的过程中，之后没有。判据 6：`FAILED` 与 `NOT settled` 都是 0 |

只换扫描地址的读回判定与温循环的恢复路径由主机单测覆盖（第三组 7 条）。
