# 周期帧通知的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

| 被测 | 组 | 命令 |
|---|---|---|
| 行号与句柄 | `DSP-SCAN-PFN-LINE`、`DSP-SCAN-PFN-OBJ` | `pwsh -NoProfile -File test\run-disp.ps1` |
| 中断镜像 | `DSP-SCAN-PFN pfn mirror` | `pwsh -NoProfile -File test\run-disp.ps1` |

判据：脚本输出 `SELFTEST-DISP: PASS` 与 `hosttest_vrr: N ok, 0 FAIL, exit 0`、`hosttest_disp: N ok, 0 FAIL`，编译 0 警告。

| 组 | 覆盖什么 |
|---|---|
| `DSP-SCAN-PFN-LINE` | 1080p60 与 2160p60 的行号：`Time` 为 0、1、10000、20000、166666、166667、200000；帧开始行为 0、41（开发板实测的场有效区起点）、437 与 456（开发板实测的当前行读数）、1084；`Time` 长于一帧时的拒绝与原因串 |
| `DSP-SCAN-PFN-OBJ` | 句柄编码：下标 0 与 11 往返、下标 12 越界、魔数错一位、句柄 0 与 `0xFFFFFFFF` 不成立 |
| `DSP-SCAN-PFN pfn mirror` | 每个目标一位（`0x100`、`0x200`、`0x400`）、与其余四位不冲突；六种镜像在没有行标志位时与原来的表逐格相同；行标志位单独出现时打开本目标的 VP；只有行标志位变化时写法为 `KEEP`（由 `INT_EN` 单独改写）；行标志位是唯一打开条件时清掉后屏蔽 |

- 真实输入：开发板实测的 1080p60 时序与当前行读数（437、456）；`Time` = 20000（2 ms）取自 `kmtprobe pfn` 的缺省值。其余是构造值。
- 行标志的写组与 `CFG_DONE` 要真寄存器，没有主机单测；判据在开发板上。

## 开发板测试

判据分两组。第一组不改任何口的刷新率，画面只有桌面与探针的深灰底加 48×48 青绿方块，不需要人在场，插拔 0 次。第二组会改 DP 口的帧长，要预约。

重启一律用 `tools/board/reboot-wait.sh`。每次改开关后重启 GPU 设备（整屏黑约 1～2 秒，一次性，不重复）。运行任何可见画面之前按测试画面的防闪烁规则 `docs/testing/display-safety.md` 的"运行规则"一节先查明其绘制内容（`-h`）。

### 第一组：不改任何口的刷新率

1. 缺省（`Vrr` 与 `PeriodicFrame` 均为缺省 1，不写开关、不重启，自动切片为 `DSP-SCAN-VRR:default-on`）：内核日志有 `disp.vrr: switch 1` 与挂表行 `ddi: periodic frame notification DDIs hooked (PeriodicFrame=1; …)`；每个接着显示器的目标各有一行 `disp.vrr: target <t> variable refresh <capable|not capable>: <reason> (…)`，HDMI 目标为 `hdmi vrr not implemented`，不声明 Adaptive-Sync 的接收端如实写出原因。对每个有活动路径的目标 `t` 运行 `kmtprobe pfn -Target <t>`：输出有 `pfn: target <t> source <s> active 1080 total 1125 … (QueryDisplayConfig)`，源号以查到的为准、写进记录；`pfn: fence base` 与 `pfn: fence values` 两行写进记录；末行 `RESULT pass=4 fail=0 skip=0 exit=0`，`lead to vblank mean` 与 20000 × 100 ns（2000 µs）的差写进记录；内核日志有 `disp.pfn: create target <t> time 20000 id <n> -> line <l> (frame start line <f>, vtotal 1125)` 与 `disp.pfn: port <t> frame start interrupt at line <f> of 1125`，`<f>` 写进[垂直同步中断的硬件事实](../vsync/platform.md#开发板实测值)；探针退出后有毁的计数，`disp.pfn: counts` 的 `created` 等于 `destroyed`。没有活动路径的目标运行 `kmtprobe pfn -Target <t>` 时输出一行 `SKIP: target <t> has no active path …`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`、退出码 0，记 SKIP，内核日志没有 `disp.pfn: create target <t>` 行。
2. 同一缺省配置运行一次 `d3d11probe -dflip`（方块画面）与 `d3d11probe -vrr -seconds 4`、`d3d11probe -pdur -seconds 3`：均 `fail=0`，`disp.pfn: counts` 的 `line irqs` 只在 `kmtprobe pfn` 运行期间增加，停设备时 `disp.vrr: counts` 各口全 0。
3. 设 `Vrr` = 0 与 `PeriodicFrame` = 0，重启 GPU 设备（回退核对）：内核日志没有挂表行与 `disp.vrr: target` 行、`UpdateMonitorLinkInfo` 不含 `VariableRefresh`，`d3d11probe -dflip` 末行 `RESULT pass=3 fail=0`。
4. 恢复缺省（将两个开关改回 1 或删除），重启 GPU 设备：回到第 1 条。

### 第二组：DP 口的可变刷新率与呈现时长（要预约）

前提：DP 的 Adaptive-Sync 显示器已接上，DPCD `0x007` 的 bit6 与 EDID 的范围都满足，目标 2 判为 `Capable`。

本组改 DP 口的帧长。可变刷新率显示器应无缝跟随；显示器不能跟随时会反复黑屏或闪烁。按[测试画面的防闪烁规则](../../../testing/display-safety.md#运行规则)执行：

- 先单独发一条预约消息，写明要运行的程序、画面内容（深灰底加 48×48 青绿方块）、每步时长与 DP 显示器可能反复黑屏。
- 需要有人在场，事先约定时间。
- 等在场的人回复就位（Linkr 画面移出浏览器或遮挡、关闭第二台显示器）后再运行。
- 只以日志与帧统计作判据，不请人看 DP 显示器。

预约时写明上面四项；插拔 1 次（DP 显示器接上 USB-C 口）。Windows 的可变刷新率开关按本节末的系统设置打开。

1. 设 `Vrr` = 1，接上 DP 显示器（插 1 次）：`disp.vrr: target 2 variable refresh capable: ok (link dp, msa ignore 1, …)`；DPCD `0x107` 的写值行含 bit7；`UpdateMonitorLinkInfo` 目标 2 的能力位含 `0x800`。
2. 在 DP 口上运行 `d3d11probe -vrr -seconds 8`：平面行 `InputFlags` 含 `0x20`；有 `disp.vrr: port 2 mode variable` 行；四档帧率下帧统计的间隔中位数分别接近 20.4、19.2、18.2、17.2 ms。与提交间隔相差不超过 5% 时认为跟随；低于 DP 显示器最低频率的档位不判。探针退出后有 `mode nominal` 行。
3. 停设备时的 `disp.vrr: counts port 2`：`wrote line+guard` 大于 0、`stale skips` 为 0；`no write` 与 `wrote line+guard` 的比例写进记录，作为保护行数的依据。
4. 在 DP 口上运行 `d3d11probe -pdur -seconds 5`：`416667` 的回答与 DP 显示器时序按可达时长的式子计算的值相同（按实际时序重新运行期望值脚本）；设置时长期间有 `disp.vrr: port 2 mode fixed` 行，帧统计的间隔中位数与 `Smaller` 相差不超过 2%；结束后回到 `mode nominal`。
5. 删去 `Vrr`，重启 GPU 设备：目标 2 没有 `capable` 行，`d3d11probe -pdur` 四次查询都是 0/0。

### 预约前要打开的系统设置

`HKCU\Software\Microsoft\DirectX\UserGpuPreferences` 的 `DirectXUserGlobalSettings` 字符串里加 `VRROptimizeEnable=1`，或者经"设置 › 系统 › 显示 › 图形 › 默认图形设置"打开可变刷新率。开发板上这个值当前没有设置，按系统缺省处理。

## 验证记录

尚未上板。
