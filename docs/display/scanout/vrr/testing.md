# 可变刷新率的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

纯函数在 `driver/dispout_vrr_calc.c`，测试在 `test/hosttest_vrr.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

判据：脚本输出 `SELFTEST-DISP: PASS` 与 `hosttest_vrr: N ok, 0 FAIL, exit 0`，编译 0 警告。

| 组 | 覆盖什么 |
|---|---|
| `switch` | 两个开关共用的一格：值不存在、0、1、2、`0xFFFFFFFF` 归一到 0 或 1，不合法的取值置 `Invalid` |
| `DSP-SCAN-VRR-CAP` | 三份真实 EDID（`g_EdidPixio`、`g_EdidBoardLinkr`、`g_EdidLinkr`）的版本、特征字节、范围描述符与判定；Pixio 改成 1.4 且连续频率、只给范围的变体（48～160）；偏移位给最高频率加 255（48～260）；四种 EDID 原因；判定次序的五个条件（开关 0、HDMI、DP 而无 MSA 忽略位、成立、范围过窄）；HF-VSDB 的 VRRmin 与 VRRmax；没有 EDID |
| `DSP-SCAN-VRR-ENG` | 最长帧：1080p60 与 2160p60 在 48、40、30、60、61、1 Hz 下的取值与夹取；连读：开发板实测的当前行 437、456 与第二个口未出图时的 0、计数器回绕；唯一写函数的判定：过期、小于名义值、当前行加保护行数、上限、场同步结束行截取；名义刷新率高于链路范围；DP 目标按同一套式子记名义时序的四种结论；时序没变的退出 |
| `DSP-SCAN-VRR-FLIP` | 不撕裂立即翻页的写入值 11 格（有效区、名义消隐、前肩的三支与边界）；平面标志：开发板实测的桌面 `0x5`、构造值 `0x21`、`0x25`、关着的平面、只带 `FlipImmediate` 的 `0x2`、两层只有一层带位；进入与退出：名义加不撕裂、可变再加一笔、普通翻页退出、不能拉长的口、带呈现时长、源判定不通过；模式与原因的英文名；非名义模式的扫描行（场有效区从第 41 行起、1080 行） |

- 单测的真实输入：三份 EDID 原样；开发板实测的 1080p60 时序（像素时钟 148 500 kHz、htotal 2200、总行数 1125、场同步结束行 5、场有效区 41～1120）；当前行连读的 `0x01B5`、`0x01C8` 与第二个口未出图时的 0；平面标志的 `0x5`。其余是构造值。
- 纯函数一层覆盖不了入口、ISR 与写寄存器，寄存器行为只能在开发板上看日志。

## 开发板测试

判据分两组。第一组不改任何口的刷新率，画面只有桌面与探针的深灰底加 48×48 青绿方块，不需要人在场，插拔 0 次。第二组会改 DP 口的帧长，要预约。

重启一律用 `tools/board/reboot-wait.sh`。每次改开关后重启 GPU 设备（整屏黑约 1～2 秒，一次性，不重复）。运行任何可见画面之前按测试画面的防闪烁规则 `docs/testing/display-safety.md` 的"运行规则"一节先查明其绘制内容（`-h`）。

### 第一组：不改任何口的刷新率

1. 缺省（`Vrr` 与 `PeriodicFrame` 均为缺省 1，不写开关、不重启，对应切片 `DSP-SCAN-VRR:default-on`）：内核日志有 `disp.vrr: switch 1` 与 `ddi: periodic frame notification DDIs hooked (PeriodicFrame=1; …)`；每个接着显示器的目标各有一行 `disp.vrr: target <t> variable refresh <capable|not capable>: <reason> (…)`，HDMI 目标写出 `hdmi vrr not implemented`，接收端不声明 Adaptive-Sync 的 DP 目标（例如 Pixio）如实写出原因（`edid below 1.4` 等），不要求切到可变刷新率；没有 `disp.vrr: port … mode` 行。对有活动路径的目标运行 `kmtprobe pfn -Target <t>`，末行 `RESULT pass=4 fail=0 skip=0 exit=0`，内核日志有 `disp.pfn: create target <t>` 与 `disp.pfn: destroy target <t>`。
2. 缺省配置补充核对：`d3d11probe -vrr -seconds 4` 末行 `fail=0`，平面行的 `InputFlags` 与"带撕裂许可的独立翻转"一档的读数相同；`d3d11probe -pdur -seconds 3` 四次查询都是 0/0，`esc: present duration query` 行写 `target not capable`；`d3d11probe -dflip` 末行 `RESULT pass=3 fail=0`；Linkr 截图桌面完整。停设备时 `disp.vrr: counts` 各口全 0，`disp.pfn: counts` 的 `created` 等于 `destroyed`、`line irqs` 只在探针运行期间增加。
3. 设 `Vrr` = 0 与 `PeriodicFrame` = 0，重启 GPU 设备（回退核对）：内核日志有 `disp.vrr: switch 0` 与 `ddi: switch 0 from Parameters\PeriodicFrame`，没有 `disp.vrr: target`、没有挂表行、`UpdateMonitorLinkInfo` 能力位不含 `VariableRefresh`；`d3d11probe -dflip` 末行 `RESULT pass=3 fail=0`、`d3d11probe -pdur -seconds 3` 四次查询都是 0/0。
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

## 判据汇总

本表列出本模块的源码范围与本机单测（`L2`）：`L2` 可直接在本机运行表中命令。

`源码` 行只列本模块的四个文件：纯函数与它的头、内核一侧的原型、帧长引擎。其中 `dispout_vrr.h`、`dispout_vrr_calc.c` 与 `dispout_vrr.c` 同时含[呈现时长](../present-duration/README.md)与周期帧通知的实现，几个模块的改动互相让对方的读数变旧，这一层无法再细分。`README.md` 代码位置表里的其余文件（`dispout_vidpn.c`、`dispout_dp.c`、`dispout_dp.h`、`dispout_flip.c`、`dispout_irq.c`、`dispout_vop2.c`、`dispout_resume.c`、`dispout_core.c`、`dispout_post.c`、`ddi.c`、`rk3588gpu.vcxproj`）只有本模块的调用点，`dispout.h` 是共用头，`test/hosttest_vrr.c` 是单测，都不写进来。

同目录的 `board-checks.psd1` 登记第一组的缺省态切片 `DSP-SCAN-VRR:default-on`（不写开关、不重启，60 秒预算）：核对 `Vrr` 与 `PeriodicFrame` 在缺省态已开启、所有带 EDID 的目标都已写出能力判定（接收端不声明时如实写出原因，不要求切到可变刷新率），并对活动目标运行 `kmtprobe pfn`。第二组因已知限制（板上没有声明 Adaptive-Sync 的 DP 显示器）不写进切片。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_vrr.h`、`gpu-win:driver/dispout_vrr_calc.c`、`gpu-win:driver/dispout_vrr_k.h`、`gpu-win:driver/dispout_vrr.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `default-on` | 切片 | `DSP-SCAN-VRR:default-on` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-10 | 30.0.1209.2345 | 第二组没有运行，记为已知限制。手上唯一的 DP 显示器 Pixio PX27U Wave（经 USB-C 接目标 2）在三个口上报的 EDID 相同：1.3 版；特征字节 0x2a，连续频率位为 0；范围描述符 48–160 Hz，但标志字节是 0x00，不是 0x01（只给范围）；CTA 扩展里没有 AMD 的厂商块；HF-VSDB 的 VRRmin、VRRmax 都是 0。EDID 这一侧三条都不满足上面的前提。DPCD `0x007` 的 bit6 没有读到：`Vrr` 开关缺省关，驱动不写能力行。随后在显示器菜单里打开 FreeSync，重启 GPU 设备后重读第一个 HDMI 口的 EDID：CTA 扩展多了 AMD 厂商块（版本 2，48–160 Hz），HF-VSDB 的 VRRmin/VRRmax 变成 48/160；基本块不变，仍是 1.3 版、连续频率位 0、范围描述符标志 0x00，所以 DP 这一侧的前提仍不满足。Pixio 随后接 USB-C 读 DP 口的 EDID，与 HDMI 口逐字节相同（含 AMD 厂商块），基本块同样不满足，DP 这一侧的前提仍不成立 |
