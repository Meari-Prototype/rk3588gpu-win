# 呈现时长与 48 Hz 刷新的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

| 被测 | 组 | 命令 |
|---|---|---|
| 可达时长与源判定 | `DSP-SCAN-PDUR-CALC`、`DSP-SCAN-PDUR-KMD` | `pwsh -NoProfile -File test\run-disp.ps1` |
| 码表与载荷 | `DSP-SCAN-PDUR pdur-query`，以及码表条数与 `0xC42` 的属性、入参大小 | `pwsh -NoProfile -File test\run-core.ps1` |
| 三个用户态入口 | `d3d12_dxgi_test`、`UmdPolicy_test`、`d3d9functable_test` | `meson test -C <构建目录> <目标>` |

判据：

- `test\run-disp.ps1` 输出 `SELFTEST-DISP: PASS` 与 `hosttest_vrr: N ok, 0 FAIL, exit 0`，编译 0 警告。
- `test\run-core.ps1` 输出 `SELFTEST-CORE: PASS`，其中码表共 50 个码。
- mesa 的三个目标各输出 `PASS`；`d3d9functable_test` 的 140 项里 `pfnCheckPresentDurationSupport` 由"未实现桩"改为"实现"。

覆盖内容：

| 组 | 覆盖什么 |
|---|---|
| `DSP-SCAN-PDUR-CALC` | 1080p60 与 2160p60 的 11 个与 3 个请求值：两侧回答、最近一项的 `k` 与总行数、选中的行数等于名义行数时的 `NOMINAL`、`D = 0`、`DURATION_MAX` |
| `DSP-SCAN-PDUR-KMD` | 源判定：复制两口 1080p60 成立、单口成立、一个口不支持、复制时 1080p60 与 2160p60、一个口没有名义时序、位图为空、位图含不存在的目标号、空入参；六种原因的英文名；带时长的翻页：固定、选名义帧长时按不撕裂位进可变、固定模式下选名义帧长又不带不撕裂位时退出、源判定不通过时时长被忽略、`DURATION_MAX` 按 0 处理 |
| `DSP-SCAN-PDUR pdur-query` | 码值 `0xC42`；载荷 24 字节与六个字段的偏移；版本 1；码表属性为渲染级、入参 24 字节、最小出参 24 字节；23 字节与码表不符；开发板实测的三个请求值原样装得下 |

- 真实输入：开发板实测的 `VidPnSourceId` = 0 与 `DesiredPresentDuration` = 416667、417083、333333、200000；1080p60 与 2160p60 的名义时序。其余是构造值。
- 三个用户态入口的真实输入同样是这三个请求值；假后端按"内核回答、0/0 加原因码、Escape 失败"三种回答各走一遍。

## 开发板测试

判据分两组。第一组不改任何口的刷新率，画面只有桌面与探针的深灰底加 48×48 青绿方块，不需要人在场，插拔 0 次。第二组会改 DP 口的帧长，要预约。

重启一律用 `tools/board/reboot-wait.sh`。每次改开关后重启 GPU 设备（整屏黑约 1～2 秒，一次性，不重复）。运行任何可见画面之前按测试画面的防闪烁规则 `docs/testing/display-safety.md` 的"运行规则"一节先查明其绘制内容（`-h`）。

### 第一组：不改任何口的刷新率

1. 缺省（两个开关都不设）：内核日志没有 `disp.vrr:`、`disp.pfn:` 行与挂表行；`UpdateMonitorLinkInfo` 的能力位日志不含 `VariableRefresh`；`d3d11probe -dflip` 末行 `RESULT pass=3 fail=0`；`d3d11probe -pdur -seconds 3` 四次查询都是 0/0、`RESULT pass=<n> fail=0`，D3D 用户态驱动日志有 `reason` 行。
2. 设 `Vrr` = 1，重启 GPU 设备：目标 0、1 各一行 `disp.vrr: target <t> variable refresh not capable: hdmi vrr not implemented (…, edid 1.3 continuous 0, range 30-75 Hz flags 0x00 …)` 与 `(… range 48-160 Hz …, hf-vsdb vrr 0-0)`；没有 `disp.vrr: port … mode` 行；`d3d11probe -vrr -seconds 4` 末行 `fail=0`，平面行的 `InputFlags` 与"带撕裂许可的独立翻转"一档的读数相同；`d3d11probe -pdur -seconds 3` 四次查询都是 0/0，`esc: present duration query` 行写 `target not capable`；Linkr 截图桌面完整。停设备时 `disp.vrr: counts` 各口全 0。
3. 设 `PeriodicFrame` = 1（`Vrr` 删去），重启 GPU 设备：有挂表行；`kmtprobe pfn` 末行 `RESULT pass=<n> fail=0 skip=0 exit=0`，`lead to vblank mean` 与 20000 × 100 ns（2000 µs）的差写进记录；内核日志有 `disp.pfn: create target 0 time 20000 id <n> -> line <l> (frame start line <f>, vtotal 1125)` 与 `disp.pfn: port 0 frame start interrupt at line <f> of 1125`，`<f>` 写进[垂直同步中断的硬件事实](../vsync/platform.md#开发板实测值)；`kmtprobe pfn -Target 1`（第二个口点亮时）同样通过；探针退出后有毁的计数，`disp.pfn: counts` 的 `created` 等于 `destroyed`。系统没有调建入口（只有挂表行、没有 `create` 行）时记下探针的返回码，停止本条并提交问题。
4. 同一配置运行一次 `d3d11probe -dflip`（方块画面）：末行与第 1 条相同；`disp.pfn: counts` 的 `line irqs` 只在探针运行期间增加。
5. 删去两个开关，重启 GPU 设备：与第 1 条相同。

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

## 已知限制

第二组没有运行：开发板现有的显示器都不声明 Adaptive-Sync，没有能满足第二组前提的 DP 显示器。

- Pixio PX27U Wave 经 USB-C 接 DP 口时出图（4 × 540 000 kHz，1920×1080），读到的 EDID 是 384 字节、3 块，带 HDMI 论坛块，模式表与 HDMI 一侧相同的 12 条；内核日志 `disp.vrr: port 2 … the link is not variable refresh capable`（开发板实测）。HDMI 一侧读回的 EDID 是 1.3、特征字节的连续频率位为 0、范围描述符为 GTF（48～160 Hz）、HF-VSDB 的 VRRmin 与 VRRmax 为 0，判读见可变刷新率的[两台 HDMI 显示器的判读](../vrr/platform.md#两台%20HDMI%20显示器的判读)。DP 一侧读到的长度、块数、论坛块与模式表都与它相同，同为这份 EDID [推断]，按[可变刷新率的判定](../vrr/design.md)停在 `edid below 1.4`。
- Linkr 采集器只接 HDMI，范围 30～75 Hz，同样不声明。
- 因此 DP 口的帧长改写、`mode variable` 与 `mode fixed` 两种写法、呈现时长按 DP 时序算出的非零回答，只由主机单测核对，没有开发板读数。换上一台声明 Adaptive-Sync（EDID 1.4、"只给范围"的范围描述符、DPCD `0x007` 的 bit6 为 1）的 DP 显示器后按第二组运行。

## 判据汇总

本表列出本模块的源码范围与本机单测（`L2`）：`L2` 可直接在本机运行表中命令。

`源码` 行只列内核一侧可达时长、本源判定与固定帧长所在的三个文件，它们同时含[可变刷新率](../vrr/README.md)与周期帧通知的实现，几个模块的改动互相让对方的读数变旧。三版入口所在的 `driver/dispout_flip.c` 与 `0xC42` 分发所在的 `driver/escape.c` 只有本模块的调用点；码表与载荷所在的 `driver/rk3588gpu_wddm.h`、`driver/rk3588gpu_uapi.h` 与工具侧镜像 `tools/kmtprobe_abi.h` 是共用头；三个用户态入口在 mesa 的共用文件里（`pan_wddm_kmod.c`、`DxgiFns.cpp`、`UmdPolicy.h` 与 D3D12 的入口），各只有一个函数属于本模块；`test/` 下的单测，都不写进来。

`unit` 跑 `DSP-SCAN-PDUR-CALC` 与 `DSP-SCAN-PDUR-KMD` 两组，`unit-core` 跑 `DSP-SCAN-PDUR pdur-query`（码表与载荷）。三个用户态入口的 mesa 单测要槽位的 mesa 构建目录，代码也不在 `源码` 行里，不写进本表。同目录没有 `board-checks.psd1`："开发板测试"一节还没有写成切片（第二组要 DP 口上的 Adaptive-Sync 显示器）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_vrr.h`、`gpu-win:driver/dispout_vrr_calc.c`、`gpu-win:driver/dispout_vrr.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `unit-core` | L2 | `pwsh -NoProfile -File test/run-core.ps1` | `^SELFTEST-CORE: PASS$` |

## 验证记录

尚未上板。
