# 扫描行查询的测试

本文件写主机单测、开发板判据与验证记录。

## 主机单测

纯函数在 `driver/dispout_calc.c`，测试在 `test/disp/test_vop.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

判据：脚本输出 `SELFTEST-DISP: PASS`，`hosttest_disp: N ok, 0 FAIL`。

| 组 | 覆盖什么 |
|---|---|
| `DSP-SCAN-SLINE scanline` | 目标判定：已报告位图 `0x3`（`DpPort` = 0）时目标 0 接管、目标 1 点亮时估算，目标 1 没点亮、目标 0 没接管时不可用，目标 2 与 `0xFFFFFFFF` 越界；位图 `0x7` 时目标 2 在 VP0 有生效模式时估算、没有时不可用，目标 3、`0xFFFFFFFF` 与位图 `0x5` 下的目标 1 越界，两个 HDMI 目标的结论不受 DP 状态影响；目标 1 读 VP1 的 `0xD50`、目标 0 读 VP2 的 `0xE50`；第二个口 1080p60（`0x04650005`）按自己的帧长半帧在第 562 行；总行数取高 16 位；帧首、一行之后、半帧、最后有效行；消隐区；正好一帧与多帧的回绕；查询早于最近一次同步；帧长正好 1 ms 与 100 ms、越界两种；总行数为 0、有效行为 0、有效行大于总行数；三个入参为空；相位：`RkgDispCalcScanActiveStart` 取 `0x00290461` 的 41 与 `0x005208C2` 的 82，按 41 核帧首（计数 0～40 消隐）、第一个有效行、半帧（计数 562 → 第 521 行）、最后一个有效行与场同步前肩（计数 1121 消隐） |
| `DSP-TOP-ILACE scanline` | 隔行按 `dsp_vcnt` 换算：一组 1080i60 读回（整帧 1125、第一场 20～560、第二场 583～1123）下，第一场的有效区、第二场接着第一场编号、两场的场同步与前后肩都算消隐、越过整帧总行数取模、逐行走同一个换算（一场的行数为 0）、行数自相矛盾（一场的行不少于整帧、第二场起点不在第一场之后或越过总行数）与入参为空时不出行 |

- 1080p 的一组用例值：总行数 1125、有效行 1080、帧长 900000（每行 800）。
- DDI 层与寄存器读取在内核侧，进不了主机单测。

## 开发板测试

本节的判据另有一份机器可读的写法：同目录的 `board-checks.psd1`，由 `tools/ci/board-run.ps1` 读取，对取回的程序输出与内核日志逐条判定。修改本节的判据时同时修改那一份。

工具：`kmtprobe scanline`（用法与输出见[内核测试工具](../../../testing/board/kmt-tools/README.md)的 scanline 一节）、内核日志（前缀 `disp.flip:`）与 `gpudiag disp`（Escape 0xE03）。

扫描行查询要有调用方。系统桌面不调这个 DDI：开发板实测，只有桌面运行的一整轮开机里，`disp.flip: scanline:` 与 `scanline not available` 都是 0 行；另一次用 VLC 播放视频时调到了它，日志有一行 `scanline: target 0 vp 2 line 147 of 1080 active (total 1125, vsync period 166666 qpc, vblank 0)`。开发板测试因此由 `kmtprobe scanline` 发起查询。

成功的查询每口每 2 秒最多记一行（`driver/dispout_flip.c` 记下每口上一次记这一行的时刻，`RKG_DISP_SCAN_LOG_GAP_MS` = 2000）。不按调用进程限频：这个 DDI 不在调用方（探针、播放器、桌面）的进程上下文里进来，Pid 换不动，而重启 GPU 设备只重新添加设备、驱动映像不卸载，静态量也不清；按进程记时上板判据在本步的内核日志窗口里读不到那一行（窗口 0 字节，探针本身 `RESULT pass=10 fail=0`），“先重启一次 GPU 设备”也换不出来。改成按时间之后，探针那一步取 12000 次（两次之间自旋 250 µs，每个目标约 3 秒）比 2 秒的间隔长，本步窗口里必有一行；下面第 3 步按这一行读。

目标与 VP 的对应：目标 0（第一个 HDMI 口）读 VP2，目标 1（第二个 HDMI 口）读 VP1。

1. 设 `GpuDisplay` = 1（没有额外的一步：限频按时间，不依赖“加载后第一次查询”，不需要先重启 GPU 设备）。
2. 在交互会话（会话 1，即桌面所在的会话）里运行 `kmtprobe scanline -Samples 12000`，不给 `-Target`：探针测本适配器的全部活动路径，即接着显示器的每个目标。经 ssh 在会话 0 运行时，`QueryDisplayConfig` 可能拒绝或看不到桌面会话的路径，输出写明会话号；这时改在会话 1 运行，或用 `-Target <t> -Source <s>` 指定源号排查。结果：每个目标一组 `TEST scanline.t<t>.<项> PASS`（`calls`、`range`、`vblank`、`monotonic`、`wraps`），一行 `scanline: target <t> source <s> samples 12000 span <约 3000000 µs> (spin 250 µs between calls)`，末行 `RESULT pass=<5 × 目标数> fail=0`。没有接收端的目标不在活动路径里，不测。
   复制拓扑时两个目标接在同一个源上，`D3DKMTGetScanLine` 只带源号，系统把查询转给其中一个目标：探针只取样一次，输出一行 `scanline: source <s> feeds targets <列表> (clone): … the samples are judged as target <t> …`，只有目标 `t` 的一组 `TEST` 行，末行 `RESULT pass=5 fail=0`。要分别测两个口时，先把拓扑切到扩展（每个目标各有一个源），再运行探针。
3. 打开内核日志，找本步这次运行探针写下的那一行（本步窗口里的 `disp.flip: scanline: target …`；驱动每口每 2 秒最多一行，探针这一步取样约 3 秒，本步必有一行；同一份日志里更早的几行是别的时刻写的，不用）。结果：每个测过的目标 `t`（复制拓扑时是探针判定读数所属的那一个）各有一行
   `disp.flip: scanline: target <t> vp <v> line N of M active (total T, vsync period P qpc, vblank <b>, phase <ph> vcnt <c>)`，目标 0 时 `v` = 2，目标 1 时 `v` = 1。
4. 核对同一行里的数。结果：`M` 与 `T` 先取探针自己的 `scanline: target <t> source <s> active <M> total <T> … (QueryDisplayConfig)` 行（系统报告的有效高与总行数），内核那一行的 `of M active (total T` 要与它相等；`M` 是该 VP 的 `DSP_VACT_ST_END` 的结束行减起始行（源 1920×1080 铺到目标 3840×2160 时是 2160，不是 1080），`T` 是 `DSP_VTOTAL_VS_END` 的高 16 位（VP2 为 `0xE50`，VP1 为 `0xD50`），`P` 是该口自己的帧长。
5. 核对相位：同一行里的 `phase` 是 `DSP_VACT_ST_END` 的高半字，`vcnt` 是记这一行时读回的 `dsp_vcnt`。结果：1080p60 的 `phase` 是 41（`0x00290461`），2160p60 是 82（`0x005208C2`）；`(vcnt − phase) mod T` 落在 `line` 上下几行之内（`line` 与 `vcnt` 是先后两次读，中间隔了几百纳秒）。若 `vcnt` 与 `line` 相等，说明帧首落在第一个有效行上（相位 0，改前的口径）；若差到 `T − M` 附近，说明帧首落在消隐起点。

判据（与 `board-checks.psd1` 的 11 条逐条对应：`calls`、`range`、`vblank`、`monotonic`、`wraps`、`dwell`、`klog`、`klog.na`、`result`、`rate`、`clone`）：

- 行号落在 0 到 `M` 减一之间，不出现负数或超过有效高（探针 `range`）。
- 探针取样 12000 次、每个目标约 3 秒，比驱动每口 2 秒的日志限频间隔长；次数写死在判据里（`dwell`），改到 8000 次及以下时先在这一条 FAIL，不必等内核日志那一行。
- `M` 与 `T` 由探针的 `QueryDisplayConfig` 行给出（判据的 `extract path`），`T` 大于 `M`，差值是一帧的消隐行数；1080p60 的已知值是 1125 与 1080，开发板实测。内核那一行里的两个数要与它相等（`klog`）。
- 第 5 步的相位关系成立：`(vcnt − phase) mod T` 与 `line` 相差不超过 3 行。这是探针给不出的一项，只能从本步那一行内核日志判（`klog`；只要一次 `kmtprobe scanline` 与本步那一行日志），`dwell` 保证那一行在窗口里。
- 连续查询时行号随时间增长，到 `M` 减一后停住并置消隐标记，下一次同步后回到 0。探针的 `range`、`vblank`、`monotonic`、`wraps` 四项按这一条判。
- 没有 `disp.flip: scanline not available` 的行（`klog.na`）。

> 注意：系统要的行号在有效区内，消隐时给最后一个有效行并置标记。这是本驱动的约定，探针的 `vblank` 一项按它判。判读时不要把它当作硬件行号。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-03 | 30.0.1203.1745 | 两个口都接显示器：第一个口 Pixio（时序 3840×2160，桌面 1920×1080 放大），第二个口 Linkr。扩展拓扑 `RESULT pass=10 fail=0`，两个目标都有读数：`scanline: target 0 vp 2 line 1270 of 2160 active (total 2250, vsync period 166660 qpc, vblank 0)`、`scanline: target 1 vp 1 line 210 of 1080 active (total 1125, vsync period 166700 qpc, vblank 0)`。复制拓扑 `RESULT pass=5 fail=0`，`scanline: source 0 feeds targets 1,0 (clone)`：系统只给源号，读数按目标 1 判。两次都没有 `scanline not available`，满足 |
| 2026-11-30 | 30.0.1129.2247 | 复制拓扑，源 0 接目标 1（1920×1080）与目标 0（3840×2160）。目标 1 五项通过：`TEST scanline.t1.range PASS min=2 max=1079 active=1080`，行速 `0.06749 lines/us expect 0.06750`。同一个源再取样一遍得到相同的读数（最大 1079，行速 0.06751），是目标 1 的读数；旧探针按目标 0 的时序判它，报 `scanline.t0.vblank FAIL … line=1079 want=2159`，这一项是探针的误判。目标 0（VP2，3840×2160）的扫描行没有取到读数。内核日志本次无效，第 3、4 步未验证 |
